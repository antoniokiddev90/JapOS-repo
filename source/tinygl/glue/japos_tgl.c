#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/fb.h>
#include <sys/gpu.h>
#include <sys/ioctl.h>
#include <tgl_japos.h>
#include <time.h>
#include <unistd.h>
#include <GL/gl.h>
#include "zbuffer.h"
#include "zgl.h"

struct rect {
    int x;
    int y;
    int width;
    int height;
    int valid;
};

struct tgl_surface {
    int width;
    int height;
    int flags;
    int backend;
    ZBuffer *zb;
    uint32_t *pixels;
    uint32_t *previous;
    uint32_t *xrgb;
    int have_previous;
    struct rect damage;
    struct tgl_stats stats;
    int gpu_fd;
    int gpu_master;
    uint32_t gpu_buffers[2];
    struct rect gpu_pending[2];
    int gpu_front;
    int screen_width;
    int screen_height;
    int offset_x;
    int offset_y;
    int fb_fd;
    int fb_graphics;
};

static tgl_surface_t *current_surface;
static int gl_initialized;

static uint64_t now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void rect_union(struct rect *dst, const struct rect *src) {
    if (!src->valid) return;
    if (!dst->valid) {
        *dst = *src;
        return;
    }
    int x1 = dst->x < src->x ? dst->x : src->x;
    int y1 = dst->y < src->y ? dst->y : src->y;
    int x2 = dst->x + dst->width > src->x + src->width ?
        dst->x + dst->width : src->x + src->width;
    int y2 = dst->y + dst->height > src->y + src->height ?
        dst->y + dst->height : src->y + src->height;
    dst->x = x1;
    dst->y = y1;
    dst->width = x2 - x1;
    dst->height = y2 - y1;
    dst->valid = 1;
}

static struct rect full_rect(const tgl_surface_t *surface) {
    struct rect rect;
    rect.x = 0;
    rect.y = 0;
    rect.width = surface->width;
    rect.height = surface->height;
    rect.valid = 1;
    return rect;
}

static int alloc_pixels(tgl_surface_t *surface) {
    size_t count = (size_t)surface->width * (size_t)surface->height;
    surface->pixels = calloc(count, sizeof(uint32_t));
    surface->previous = calloc(count, sizeof(uint32_t));
    surface->xrgb = malloc(count * sizeof(uint32_t));
    if (!surface->pixels || !surface->previous || !surface->xrgb) return -1;
    return 0;
}

static void free_pixels(tgl_surface_t *surface) {
    free(surface->pixels);
    free(surface->previous);
    free(surface->xrgb);
    surface->pixels = NULL;
    surface->previous = NULL;
    surface->xrgb = NULL;
}

static int create_zb(tgl_surface_t *surface) {
    surface->zb = ZB_open(surface->width, surface->height, ZB_MODE_RGBA,
                          0, NULL, NULL, NULL);
    if (!surface->zb) return -1;
    if (!gl_initialized) {
        glInit(surface->zb);
        gl_initialized = 1;
    } else {
        gl_get_context()->zb = surface->zb;
    }
    current_surface = surface;
    return 0;
}

static void close_gpu(tgl_surface_t *surface) {
    if (surface->gpu_fd >= 0) {
        if (surface->gpu_master) {
            struct gpu_set_scanout scanout;
            memset(&scanout, 0, sizeof(scanout));
            ioctl(surface->gpu_fd, GPU_IOC_SET_SCANOUT, &scanout);
        }
        for (int i = 0; i < 2; i++) {
            if (surface->gpu_buffers[i]) {
                struct gpu_destroy_buffer destroy;
                destroy.handle = surface->gpu_buffers[i];
                destroy.reserved = 0;
                ioctl(surface->gpu_fd, GPU_IOC_DESTROY_BUFFER, &destroy);
                surface->gpu_buffers[i] = 0;
            }
        }
        if (surface->gpu_master)
            ioctl(surface->gpu_fd, GPU_IOC_DROP_MASTER, NULL);
        close(surface->gpu_fd);
        surface->gpu_fd = -1;
        surface->gpu_master = 0;
    }
}

static void close_fb(tgl_surface_t *surface) {
    if (surface->fb_fd >= 0) {
        if (surface->fb_graphics) {
            int graphics = 0;
            ioctl(surface->fb_fd, FBIO_SET_GRAPHICS, &graphics);
            surface->fb_graphics = 0;
        }
        close(surface->fb_fd);
        surface->fb_fd = -1;
    }
}

static int setup_gpu(tgl_surface_t *surface) {
    int fd = open("/dev/gpu0", O_RDWR);
    if (fd < 0) return -1;
    struct gpu_info info;
    memset(&info, 0, sizeof(info));
    if (ioctl(fd, GPU_IOC_GET_INFO, &info) < 0 || !info.present) {
        close(fd);
        errno = ENODEV;
        return -1;
    }
    if (ioctl(fd, GPU_IOC_SET_MASTER, NULL) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    surface->gpu_fd = fd;
    surface->gpu_master = 1;
    surface->screen_width = (int)info.preferred_width;
    surface->screen_height = (int)info.preferred_height;
    if (surface->width > surface->screen_width ||
        surface->height > surface->screen_height) {
        close_gpu(surface);
        errno = EINVAL;
        return -1;
    }
    surface->offset_x = (surface->screen_width - surface->width) / 2;
    surface->offset_y = (surface->screen_height - surface->height) / 2;
    for (int i = 0; i < 2; i++) {
        struct gpu_create_buffer create;
        memset(&create, 0, sizeof(create));
        create.width = (uint32_t)surface->screen_width;
        create.height = (uint32_t)surface->screen_height;
        create.format = GPU_FORMAT_XRGB8888;
        create.flags = GPU_BUFFER_SCANOUT;
        if (ioctl(fd, GPU_IOC_CREATE_BUFFER, &create) < 0) {
            int saved = errno;
            close_gpu(surface);
            errno = saved;
            return -1;
        }
        surface->gpu_buffers[i] = create.handle;
        surface->gpu_pending[i] = full_rect(surface);
    }
    surface->gpu_front = 1;
    surface->backend = TGL_BACKEND_GPU;
    return 0;
}

static int setup_fb(tgl_surface_t *surface) {
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) return -1;
    struct fb_info info;
    memset(&info, 0, sizeof(info));
    if (ioctl(fd, FBIOGET_INFO, &info) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    if (surface->width > (int)info.width ||
        surface->height > (int)info.height) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    surface->fb_fd = fd;
    surface->screen_width = (int)info.width;
    surface->screen_height = (int)info.height;
    surface->offset_x = (surface->screen_width - surface->width) / 2;
    surface->offset_y = (surface->screen_height - surface->height) / 2;
    int graphics = 1;
    if (ioctl(fd, FBIO_SET_GRAPHICS, &graphics) == 0)
        surface->fb_graphics = 1;
    static const uint32_t black_row[4096];
    for (int y = 0; y < surface->screen_height; y++) {
        struct fb_blit clear;
        clear.x = 0;
        clear.y = y;
        clear.width = (uint32_t)surface->screen_width;
        clear.height = 1;
        clear.src_pitch = (uint32_t)surface->screen_width * 4;
        clear.pixels = black_row;
        if (ioctl(fd, FBIO_BLIT, &clear) < 0) break;
    }
    surface->backend = TGL_BACKEND_FRAMEBUFFER;
    return 0;
}

tgl_surface_t *tgl_surface_create(int width, int height, int flags) {
    if (width < 16 || height < 16 || width > 4096 || height > 4096) {
        errno = EINVAL;
        return NULL;
    }
    if (current_surface) {
        errno = EBUSY;
        return NULL;
    }
    tgl_surface_t *surface = calloc(1, sizeof(*surface));
    if (!surface) return NULL;
    surface->width = width;
    surface->height = height;
    surface->flags = flags;
    surface->backend = TGL_BACKEND_CPU;
    surface->gpu_fd = -1;
    surface->fb_fd = -1;
    if (alloc_pixels(surface) < 0 || create_zb(surface) < 0) {
        int saved = errno ? errno : ENOMEM;
        free_pixels(surface);
        free(surface);
        errno = saved;
        return NULL;
    }
    if (flags & TGL_SURFACE_FULLSCREEN) {
        if (setup_gpu(surface) < 0) {
            int gpu_errno = errno;
            if (gpu_errno == EBUSY) {
                tgl_surface_destroy(surface);
                errno = EBUSY;
                return NULL;
            }
            if (setup_fb(surface) < 0) {
                int saved = errno;
                tgl_surface_destroy(surface);
                errno = saved;
                return NULL;
            }
        }
    }
    surface->stats.backend = surface->backend;
    return surface;
}

void tgl_surface_destroy(tgl_surface_t *surface) {
    if (!surface) return;
    close_gpu(surface);
    close_fb(surface);
    if (current_surface == surface) current_surface = NULL;
    if (gl_initialized) {
        glClose();
        gl_initialized = 0;
    }
    if (surface->zb) ZB_close(surface->zb);
    free_pixels(surface);
    free(surface);
}

int tgl_surface_make_current(tgl_surface_t *surface) {
    if (!surface) {
        errno = EINVAL;
        return -1;
    }
    if (current_surface && current_surface != surface) {
        errno = EBUSY;
        return -1;
    }
    current_surface = surface;
    return 0;
}

int tgl_surface_resize(tgl_surface_t *surface, int width, int height) {
    if (!surface || width < 16 || height < 16 || width > 4096 ||
        height > 4096) {
        errno = EINVAL;
        return -1;
    }
    if (surface->flags & TGL_SURFACE_FULLSCREEN) {
        errno = EINVAL;
        return -1;
    }
    ZBuffer *zb = ZB_open(width, height, ZB_MODE_RGBA, 0, NULL, NULL, NULL);
    if (!zb) {
        errno = ENOMEM;
        return -1;
    }
    int old_width = surface->width;
    int old_height = surface->height;
    surface->width = width;
    surface->height = height;
    uint32_t *pixels = calloc((size_t)width * (size_t)height, 4);
    uint32_t *previous = calloc((size_t)width * (size_t)height, 4);
    uint32_t *xrgb = malloc((size_t)width * (size_t)height * 4);
    if (!pixels || !previous || !xrgb) {
        free(pixels);
        free(previous);
        free(xrgb);
        ZB_close(zb);
        surface->width = old_width;
        surface->height = old_height;
        errno = ENOMEM;
        return -1;
    }
    ZB_close(surface->zb);
    surface->zb = zb;
    gl_get_context()->zb = zb;
    free_pixels(surface);
    surface->pixels = pixels;
    surface->previous = previous;
    surface->xrgb = xrgb;
    surface->have_previous = 0;
    memset(&surface->damage, 0, sizeof(surface->damage));
    glViewport(0, 0, width, height);
    return 0;
}

static void convert_and_diff(tgl_surface_t *surface) {
    uint64_t start = now_ns();
    struct rect damage;
    memset(&damage, 0, sizeof(damage));
    int x1 = surface->width;
    int y1 = surface->height;
    int x2 = -1;
    int y2 = -1;
    for (int y = 0; y < surface->height; y++) {
        const uint16_t *src = (const uint16_t *)
            ((const char *)surface->zb->pbuf + y * surface->zb->linesize);
        uint32_t *dst = surface->pixels + (size_t)y * surface->width;
        uint32_t *prev = surface->previous + (size_t)y * surface->width;
        for (int x = 0; x < surface->width; x++) {
            uint32_t value = src[x];
            uint32_t r = (value >> 8) & 0xf8;
            uint32_t g = (value >> 3) & 0xfc;
            uint32_t b = (value << 3) & 0xf8;
            r |= r >> 5;
            g |= g >> 6;
            b |= b >> 5;
            uint32_t pixel = 0xff000000u | (b << 16) | (g << 8) | r;
            dst[x] = pixel;
            if (!surface->have_previous || prev[x] != pixel) {
                if (x < x1) x1 = x;
                if (x > x2) x2 = x;
                if (y < y1) y1 = y;
                if (y > y2) y2 = y;
            }
        }
    }
    if (x2 >= 0) {
        damage.x = x1;
        damage.y = y1;
        damage.width = x2 - x1 + 1;
        damage.height = y2 - y1 + 1;
        damage.valid = 1;
    }
    surface->damage = damage;
    memcpy(surface->previous, surface->pixels,
           (size_t)surface->width * surface->height * 4);
    surface->have_previous = 1;
    surface->stats.convert_ns += now_ns() - start;
}

static void build_xrgb(tgl_surface_t *surface, const struct rect *rect) {
    for (int y = rect->y; y < rect->y + rect->height; y++) {
        const uint32_t *src = surface->pixels + (size_t)y * surface->width;
        uint32_t *dst = surface->xrgb + (size_t)y * surface->width;
        for (int x = rect->x; x < rect->x + rect->width; x++) {
            uint32_t pixel = src[x];
            dst[x] = ((pixel & 0xffu) << 16) | (pixel & 0xff00u) |
                     ((pixel >> 16) & 0xffu);
        }
    }
}

static int present_gpu(tgl_surface_t *surface) {
    int back = 1 - surface->gpu_front;
    struct rect rect = surface->gpu_pending[back];
    rect_union(&rect, &surface->damage);
    if (!rect.valid) rect = full_rect(surface);
    build_xrgb(surface, &rect);
    struct gpu_buffer_io write_io;
    memset(&write_io, 0, sizeof(write_io));
    write_io.handle = surface->gpu_buffers[back];
    write_io.x = (uint32_t)(surface->offset_x + rect.x);
    write_io.y = (uint32_t)(surface->offset_y + rect.y);
    write_io.width = (uint32_t)rect.width;
    write_io.height = (uint32_t)rect.height;
    write_io.pitch = (uint32_t)surface->width * 4;
    write_io.pixels = surface->xrgb + (size_t)rect.y * surface->width + rect.x;
    if (ioctl(surface->gpu_fd, GPU_IOC_WRITE_BUFFER, &write_io) < 0)
        return -1;
    struct gpu_page_flip flip;
    memset(&flip, 0, sizeof(flip));
    flip.scanout_id = 0;
    flip.handle = surface->gpu_buffers[back];
    flip.x = (uint32_t)(surface->offset_x + rect.x);
    flip.y = (uint32_t)(surface->offset_y + rect.y);
    flip.width = (uint32_t)rect.width;
    flip.height = (uint32_t)rect.height;
    flip.flags = GPU_PAGE_FLIP_WAIT;
    if (ioctl(surface->gpu_fd, GPU_IOC_PAGE_FLIP, &flip) < 0) return -1;
    struct gpu_wait_fence wait;
    wait.fence = flip.fence;
    wait.timeout_ms = 10000;
    wait.reserved = 0;
    if (ioctl(surface->gpu_fd, GPU_IOC_WAIT_FENCE, &wait) < 0) return -1;
    rect_union(&surface->gpu_pending[surface->gpu_front],
               &surface->damage);
    memset(&surface->gpu_pending[back], 0, sizeof(struct rect));
    surface->gpu_front = back;
    surface->stats.last_damage_x = rect.x;
    surface->stats.last_damage_y = rect.y;
    surface->stats.last_damage_width = rect.width;
    surface->stats.last_damage_height = rect.height;
    return 0;
}

static int present_fb(tgl_surface_t *surface) {
    struct rect rect = surface->damage;
    if (!rect.valid) {
        surface->stats.last_damage_width = 0;
        surface->stats.last_damage_height = 0;
        return 0;
    }
    build_xrgb(surface, &rect);
    struct fb_blit blit;
    blit.x = surface->offset_x + rect.x;
    blit.y = surface->offset_y + rect.y;
    blit.width = (uint32_t)rect.width;
    blit.height = (uint32_t)rect.height;
    blit.src_pitch = (uint32_t)surface->width * 4;
    blit.pixels = surface->xrgb + (size_t)rect.y * surface->width + rect.x;
    if (ioctl(surface->fb_fd, FBIO_BLIT, &blit) < 0) return -1;
    surface->stats.last_damage_x = rect.x;
    surface->stats.last_damage_y = rect.y;
    surface->stats.last_damage_width = rect.width;
    surface->stats.last_damage_height = rect.height;
    return 0;
}

int tgl_surface_swap_buffers(tgl_surface_t *surface) {
    if (!surface) {
        errno = EINVAL;
        return -1;
    }
    glFlush();
    convert_and_diff(surface);
    uint64_t start = now_ns();
    int result = 0;
    if (surface->backend == TGL_BACKEND_GPU) {
        result = present_gpu(surface);
        if (result < 0) {
            int saved = errno;
            close_gpu(surface);
            if (setup_fb(surface) == 0) {
                surface->have_previous = 0;
                convert_and_diff(surface);
                result = present_fb(surface);
            } else {
                errno = saved;
            }
        }
    } else if (surface->backend == TGL_BACKEND_FRAMEBUFFER) {
        result = present_fb(surface);
    } else {
        surface->stats.last_damage_x = surface->damage.x;
        surface->stats.last_damage_y = surface->damage.y;
        surface->stats.last_damage_width = surface->damage.width;
        surface->stats.last_damage_height = surface->damage.height;
    }
    surface->stats.present_ns += now_ns() - start;
    surface->stats.frames++;
    surface->stats.full_pixels +=
        (uint64_t)surface->width * (uint64_t)surface->height;
    if (surface->damage.valid)
        surface->stats.damage_pixels +=
            (uint64_t)surface->damage.width *
            (uint64_t)surface->damage.height;
    surface->stats.backend = surface->backend;
    return result;
}

int tgl_surface_size(tgl_surface_t *surface, int *width, int *height) {
    if (!surface) {
        errno = EINVAL;
        return -1;
    }
    if (width) *width = surface->width;
    if (height) *height = surface->height;
    return 0;
}

int tgl_surface_backend(tgl_surface_t *surface) {
    if (!surface) {
        errno = EINVAL;
        return -1;
    }
    return surface->backend;
}

const char *tgl_backend_name(int backend) {
    if (backend == TGL_BACKEND_GPU) return "virtio-gpu";
    if (backend == TGL_BACKEND_FRAMEBUFFER) return "framebuffer";
    if (backend == TGL_BACKEND_WINDOW) return "libgui-window";
    return "cpu";
}

int tgl_surface_stats(tgl_surface_t *surface, struct tgl_stats *stats) {
    if (!surface || !stats) {
        errno = EINVAL;
        return -1;
    }
    *stats = surface->stats;
    stats->backend = surface->backend;
    return 0;
}

const uint8_t *tgl_surface_pixels(tgl_surface_t *surface, int *pitch) {
    if (!surface) {
        errno = EINVAL;
        return NULL;
    }
    if (pitch) *pitch = surface->width * 4;
    return (const uint8_t *)surface->pixels;
}
