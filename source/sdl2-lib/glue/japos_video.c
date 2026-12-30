#include <gui.h>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/fb.h>
#include <sys/gpu.h>
#include <sys/mouse.h>
#include "SDL_internal.h"
#include "SDL_video.h"
#include "SDL_mouse.h"
#include "SDL_hints.h"
#include "SDL_timer.h"
#include "video/SDL_sysvideo.h"
#include "video/SDL_pixels_c.h"
#include "events/SDL_events_c.h"
#include "events/SDL_keyboard_c.h"
#include "events/SDL_mouse_c.h"
#include "events/SDL_windowevents_c.h"

#define JAPOS_DRIVER_NAME "japos"
#define JAPOS_MAX_GUI_WIDTH 960
#define JAPOS_MAX_GUI_HEIGHT 660
#define JAPOS_MIN_GUI_WIDTH 120
#define JAPOS_MIN_GUI_HEIGHT 80

typedef struct JapOS_WindowData {
    int direct;
    int gui_window;
    SDL_Surface *surface;
    int offset_x;
    int offset_y;
    int mouse_x;
    int mouse_y;
    int mouse_buttons;
} JapOS_WindowData;

typedef struct JapOS_VideoData {
    gui_t *gui;
    int display_width;
    int display_height;
    int direct_active;
    SDL_Window *direct_window;
    int gpu_fd;
    int fb_fd;
    int mouse_fd;
    uint32_t gpu_buffers[2];
    int gpu_front;
    SDL_Rect gpu_pending[2];
    int gpu_pending_valid[2];
    int gpu_width;
    int gpu_height;
    struct termios saved_termios;
    int termios_saved;
    int stdin_flags;
    int stdin_flags_saved;
    char *clipboard;
    char *primary_selection;
} JapOS_VideoData;

static int clamp_int(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static int wm_available(void) {
    int fd = open("/proc/ipc", O_RDONLY);
    if (fd < 0) return 0;
    char buffer[4096];
    ssize_t count = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    if (count <= 0) return 0;
    buffer[count] = '\0';
    return strstr(buffer, "ui ") != NULL || strstr(buffer, "ui\t") != NULL ||
           strstr(buffer, "\nui ") != NULL;
}

static void probe_display(JapOS_VideoData *data) {
    data->display_width = 1024;
    data->display_height = 768;
    int gpu_fd = open("/dev/gpu0", O_RDWR);
    if (gpu_fd >= 0) {
        struct gpu_info info;
        memset(&info, 0, sizeof(info));
        if (ioctl(gpu_fd, GPU_IOC_GET_INFO, &info) == 0 && info.present &&
            info.preferred_width > 0 && info.preferred_height > 0) {
            data->display_width = (int)info.preferred_width;
            data->display_height = (int)info.preferred_height;
            close(gpu_fd);
            return;
        }
        close(gpu_fd);
    }
    int fb_fd = open("/dev/fb0", O_RDWR);
    if (fb_fd >= 0) {
        struct fb_info info;
        memset(&info, 0, sizeof(info));
        if (ioctl(fb_fd, FBIOGET_INFO, &info) == 0 && info.width > 0 &&
            info.height > 0) {
            data->display_width = (int)info.width;
            data->display_height = (int)info.height;
        }
        close(fb_fd);
    }
}

static SDL_Scancode scancode_for_key(int key) {
    if (key >= 'a' && key <= 'z') return (SDL_Scancode)(SDL_SCANCODE_A + key - 'a');
    if (key >= 'A' && key <= 'Z') return (SDL_Scancode)(SDL_SCANCODE_A + key - 'A');
    if (key >= '1' && key <= '9') return (SDL_Scancode)(SDL_SCANCODE_1 + key - '1');
    switch (key) {
    case '0': return SDL_SCANCODE_0;
    case ' ': return SDL_SCANCODE_SPACE;
    case '\n': case '\r': return SDL_SCANCODE_RETURN;
    case '\t': return SDL_SCANCODE_TAB;
    case 8: case 127: return SDL_SCANCODE_BACKSPACE;
    case 27: return SDL_SCANCODE_ESCAPE;
    case '-': case '_': return SDL_SCANCODE_MINUS;
    case '=': case '+': return SDL_SCANCODE_EQUALS;
    case '[': case '{': return SDL_SCANCODE_LEFTBRACKET;
    case ']': case '}': return SDL_SCANCODE_RIGHTBRACKET;
    case '\\': case '|': return SDL_SCANCODE_BACKSLASH;
    case ';': case ':': return SDL_SCANCODE_SEMICOLON;
    case '\'': case '"': return SDL_SCANCODE_APOSTROPHE;
    case '`': case '~': return SDL_SCANCODE_GRAVE;
    case ',': case '<': return SDL_SCANCODE_COMMA;
    case '.': case '>': return SDL_SCANCODE_PERIOD;
    case '/': case '?': return SDL_SCANCODE_SLASH;
    case GUI_KEY_UP: return SDL_SCANCODE_UP;
    case GUI_KEY_DOWN: return SDL_SCANCODE_DOWN;
    case GUI_KEY_LEFT: return SDL_SCANCODE_LEFT;
    case GUI_KEY_RIGHT: return SDL_SCANCODE_RIGHT;
    case GUI_KEY_DELETE: return SDL_SCANCODE_DELETE;
    case GUI_KEY_HOME: return SDL_SCANCODE_HOME;
    case GUI_KEY_END: return SDL_SCANCODE_END;
    case GUI_KEY_PAGE_UP: return SDL_SCANCODE_PAGEUP;
    case GUI_KEY_PAGE_DOWN: return SDL_SCANCODE_PAGEDOWN;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}

static void send_key_press(int key) {
    SDL_Scancode scancode = scancode_for_key(key);
    if (scancode != SDL_SCANCODE_UNKNOWN)
        SDL_SendKeyboardKeyAutoRelease(scancode);
    if (key >= 32 && key < 127) {
        char text[2];
        text[0] = (char)key;
        text[1] = '\0';
        SDL_SendKeyboardText(text);
    }
}

static SDL_Window *window_for_gui_id(SDL_VideoDevice *device, int gui_id) {
    SDL_Window *window;
    for (window = device->windows; window; window = window->next) {
        JapOS_WindowData *data = (JapOS_WindowData *)window->driverdata;
        if (data && !data->direct && data->gui_window == gui_id) return window;
    }
    return NULL;
}

static void translate_gui_event(SDL_VideoDevice *device, struct gui_event *event) {
    SDL_Window *window = window_for_gui_id(device, event->window);
    if (!window && event->type != GUI_EV_DISCONNECTED) return;
    JapOS_WindowData *data = window ? (JapOS_WindowData *)window->driverdata : NULL;
    switch (event->type) {
    case GUI_EV_MOUSE: {
        SDL_SetMouseFocus(window);
        if (event->wheel != 0)
            SDL_SendMouseWheel(window, 0, 0.0f, (float)event->wheel,
                               SDL_MOUSEWHEEL_NORMAL);
        SDL_SendMouseMotion(window, 0, 0, event->x, event->y);
        int old_buttons = data ? data->mouse_buttons : 0;
        int buttons = event->buttons;
        if (event->kind == GUI_MOUSE_DOWN || event->kind == GUI_MOUSE_UP) {
            int changed = old_buttons ^ buttons;
            int map[3] = {SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE};
            int bits[3] = {GUI_MOUSE_LEFT, GUI_MOUSE_RIGHT, GUI_MOUSE_MIDDLE};
            for (int i = 0; i < 3; i++) {
                if (changed & bits[i]) {
                    SDL_SendMouseButton(window, 0,
                                        (buttons & bits[i]) ? SDL_PRESSED : SDL_RELEASED,
                                        (Uint8)map[i]);
                }
            }
        }
        if (data) {
            data->mouse_buttons = buttons;
            data->mouse_x = event->x;
            data->mouse_y = event->y;
        }
        break;
    }
    case GUI_EV_KEY:
        SDL_SetKeyboardFocus(window);
        send_key_press(event->key);
        break;
    case GUI_EV_CLOSE:
        SDL_SendWindowEvent(window, SDL_WINDOWEVENT_CLOSE, 0, 0);
        break;
    case GUI_EV_FOCUS:
        if (event->kind) {
            SDL_SetKeyboardFocus(window);
            SDL_SetMouseFocus(window);
            SDL_SendWindowEvent(window, SDL_WINDOWEVENT_FOCUS_GAINED, 0, 0);
        } else {
            SDL_SendWindowEvent(window, SDL_WINDOWEVENT_FOCUS_LOST, 0, 0);
        }
        break;
    case GUI_EV_DISCONNECTED:
        SDL_SendQuit();
        break;
    default:
        break;
    }
}

static void direct_teardown(JapOS_VideoData *data) {
    if (data->gpu_fd >= 0) {
        struct gpu_set_scanout scanout;
        memset(&scanout, 0, sizeof(scanout));
        ioctl(data->gpu_fd, GPU_IOC_SET_SCANOUT, &scanout);
        for (int i = 0; i < 2; i++) {
            if (data->gpu_buffers[i]) {
                struct gpu_destroy_buffer destroy;
                memset(&destroy, 0, sizeof(destroy));
                destroy.handle = data->gpu_buffers[i];
                ioctl(data->gpu_fd, GPU_IOC_DESTROY_BUFFER, &destroy);
                data->gpu_buffers[i] = 0;
            }
        }
        ioctl(data->gpu_fd, GPU_IOC_DROP_MASTER, NULL);
        close(data->gpu_fd);
        data->gpu_fd = -1;
    }
    if (data->fb_fd >= 0) {
        int graphics = 0;
        ioctl(data->fb_fd, FBIO_SET_GRAPHICS, &graphics);
        close(data->fb_fd);
        data->fb_fd = -1;
    }
    if (data->mouse_fd >= 0) {
        close(data->mouse_fd);
        data->mouse_fd = -1;
    }
    if (data->termios_saved) {
        tcsetattr(0, TCSANOW, &data->saved_termios);
        data->termios_saved = 0;
    }
    if (data->stdin_flags_saved) {
        fcntl(0, F_SETFL, data->stdin_flags);
        data->stdin_flags_saved = 0;
    }
    data->direct_active = 0;
    data->direct_window = NULL;
}

static int direct_setup(JapOS_VideoData *data, SDL_Window *window) {
    data->gpu_fd = -1;
    data->fb_fd = -1;
    data->mouse_fd = -1;
    data->gpu_buffers[0] = 0;
    data->gpu_buffers[1] = 0;
    data->gpu_front = 0;
    data->gpu_pending_valid[0] = 0;
    data->gpu_pending_valid[1] = 0;
    int gpu_fd = open("/dev/gpu0", O_RDWR);
    if (gpu_fd >= 0) {
        struct gpu_info info;
        memset(&info, 0, sizeof(info));
        if (ioctl(gpu_fd, GPU_IOC_GET_INFO, &info) == 0 && info.present &&
            ioctl(gpu_fd, GPU_IOC_SET_MASTER, NULL) == 0) {
            data->gpu_fd = gpu_fd;
            data->gpu_width = (int)info.preferred_width;
            data->gpu_height = (int)info.preferred_height;
            for (int i = 0; i < 2; i++) {
                struct gpu_create_buffer create;
                memset(&create, 0, sizeof(create));
                create.width = info.preferred_width;
                create.height = info.preferred_height;
                create.format = GPU_FORMAT_XRGB8888;
                create.flags = GPU_BUFFER_SCANOUT;
                if (ioctl(gpu_fd, GPU_IOC_CREATE_BUFFER, &create) != 0) {
                    direct_teardown(data);
                    break;
                }
                data->gpu_buffers[i] = create.handle;
            }
            if (data->gpu_fd >= 0 && data->gpu_buffers[0] && data->gpu_buffers[1]) {
                struct gpu_set_scanout scanout;
                memset(&scanout, 0, sizeof(scanout));
                scanout.handle = data->gpu_buffers[0];
                scanout.width = info.preferred_width;
                scanout.height = info.preferred_height;
                if (ioctl(gpu_fd, GPU_IOC_SET_SCANOUT, &scanout) != 0)
                    direct_teardown(data);
            }
        } else {
            close(gpu_fd);
        }
    }
    if (data->gpu_fd < 0) {
        int fb_fd = open("/dev/fb0", O_RDWR);
        if (fb_fd < 0)
            return SDL_SetError("JapOS SDL: no GPU master and no framebuffer access");
        struct fb_info info;
        memset(&info, 0, sizeof(info));
        if (ioctl(fb_fd, FBIOGET_INFO, &info) != 0) {
            close(fb_fd);
            return SDL_SetError("JapOS SDL: cannot query framebuffer");
        }
        data->fb_fd = fb_fd;
        data->gpu_width = (int)info.width;
        data->gpu_height = (int)info.height;
        int graphics = 1;
        ioctl(fb_fd, FBIO_SET_GRAPHICS, &graphics);
    }
    data->display_width = data->gpu_width;
    data->display_height = data->gpu_height;
    window->w = clamp_int(window->w, 1, data->display_width);
    window->h = clamp_int(window->h, 1, data->display_height);
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    window_data->offset_x = (data->display_width - window->w) / 2;
    window_data->offset_y = (data->display_height - window->h) / 2;
    data->mouse_fd = open("/dev/mouse", O_RDONLY | O_NONBLOCK);
    if (tcgetattr(0, &data->saved_termios) == 0) {
        struct termios raw = data->saved_termios;
        raw.c_lflag &= ~(ICANON | ECHO);
        if (tcsetattr(0, TCSANOW, &raw) == 0) data->termios_saved = 1;
    }
    data->stdin_flags = fcntl(0, F_GETFL, 0);
    if (data->stdin_flags >= 0 &&
        fcntl(0, F_SETFL, data->stdin_flags | O_NONBLOCK) == 0)
        data->stdin_flags_saved = 1;
    data->direct_active = 1;
    data->direct_window = window;
    SDL_SetKeyboardFocus(window);
    SDL_SetMouseFocus(window);
    return 0;
}

static int JAPOS_VideoInit(_THIS) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    probe_display(data);
    const char *hint = SDL_GetHint(SDL_HINT_VIDEODRIVER);
    int force_direct = hint && SDL_strcmp(hint, "japos-direct") == 0;
    if (!force_direct && wm_available()) {
        data->gui = gui_connect("sdl2");
        if (data->gui) {
            int width = 0;
            int height = 0;
            if (gui_screen_size(data->gui, &width, &height) == 0 && width > 0 &&
                height > 0) {
                data->display_width = width;
                data->display_height = height;
            }
        }
    }
    SDL_DisplayMode mode;
    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_ARGB8888;
    mode.w = data->display_width;
    mode.h = data->display_height;
    mode.refresh_rate = 60;
    if (SDL_AddBasicVideoDisplay(&mode) < 0) return -1;
    SDL_AddDisplayMode(&_this->displays[0], &mode);
    return 0;
}

static void JAPOS_VideoQuit(_THIS) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    if (data->direct_active) direct_teardown(data);
    if (data->gui) {
        gui_disconnect(data->gui);
        data->gui = NULL;
    }
}

static int JAPOS_CreateWindow(_THIS, SDL_Window *window) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    if (window->flags & (SDL_WINDOW_OPENGL | SDL_WINDOW_VULKAN | SDL_WINDOW_METAL))
        return SDL_SetError("JapOS SDL: OpenGL, Vulkan and Metal windows are not supported");
    JapOS_WindowData *window_data = (JapOS_WindowData *)SDL_calloc(1, sizeof(*window_data));
    if (!window_data) return SDL_OutOfMemory();
    window_data->gui_window = -1;
    window->driverdata = window_data;
    int fullscreen = (window->flags & SDL_WINDOW_FULLSCREEN) != 0;
    if (fullscreen) {
        window->w = data->display_width;
        window->h = data->display_height;
    }
    if (!fullscreen && data->gui) {
        window->w = clamp_int(window->w, JAPOS_MIN_GUI_WIDTH, JAPOS_MAX_GUI_WIDTH);
        window->h = clamp_int(window->h, JAPOS_MIN_GUI_HEIGHT, JAPOS_MAX_GUI_HEIGHT);
        const char *title = window->title ? window->title : "SDL2";
        int gui_window = gui_create_window(data->gui, title, window->w, window->h,
                                           "settings");
        if (gui_window < 0) {
            SDL_free(window_data);
            window->driverdata = NULL;
            return SDL_SetError("JapOS SDL: window manager refused the window");
        }
        window_data->gui_window = gui_window;
        window_data->direct = 0;
        SDL_SetKeyboardFocus(window);
        SDL_SetMouseFocus(window);
        return 0;
    }
    if (data->direct_active) {
        SDL_free(window_data);
        window->driverdata = NULL;
        return SDL_SetError("JapOS SDL: only one direct fullscreen window is supported");
    }
    window_data->direct = 1;
    if (direct_setup(data, window) != 0) {
        SDL_free(window_data);
        window->driverdata = NULL;
        return -1;
    }
    return 0;
}

static void JAPOS_DestroyWindow(_THIS, SDL_Window *window) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    if (!window_data) return;
    if (window_data->surface) {
        SDL_FreeSurface(window_data->surface);
        window_data->surface = NULL;
    }
    if (window_data->direct) {
        if (data->direct_window == window) direct_teardown(data);
    } else if (data->gui && window_data->gui_window >= 0) {
        gui_destroy_window(data->gui, window_data->gui_window);
    }
    SDL_free(window_data);
    window->driverdata = NULL;
}

static void JAPOS_SetWindowTitle(_THIS, SDL_Window *window) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    if (data->gui && window_data && !window_data->direct &&
        window_data->gui_window >= 0 && window->title)
        gui_set_title(data->gui, window_data->gui_window, window->title);
}

static int JAPOS_CreateWindowFramebuffer(_THIS, SDL_Window *window, Uint32 *format,
                                         void **pixels, int *pitch) {
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    if (!window_data) return SDL_SetError("JapOS SDL: window has no driver data");
    if (window_data->surface) {
        SDL_FreeSurface(window_data->surface);
        window_data->surface = NULL;
    }
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    Uint32 surface_format = window_data->direct ? SDL_PIXELFORMAT_ARGB8888
                                                : SDL_PIXELFORMAT_ABGR8888;
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(
        0, width, height, 0, surface_format);
    if (!surface) return -1;
    window_data->surface = surface;
    *format = surface_format;
    *pixels = surface->pixels;
    *pitch = surface->pitch;
    return 0;
}

static int present_gui_rect(JapOS_VideoData *data, SDL_Window *window,
                            SDL_Surface *surface, const SDL_Rect *rect) {
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    Uint8 *copy = (Uint8 *)SDL_malloc((size_t)rect->w * (size_t)rect->h * 4);
    if (!copy) return SDL_OutOfMemory();
    const Uint8 *source = (const Uint8 *)surface->pixels +
                          (size_t)rect->y * (size_t)surface->pitch +
                          (size_t)rect->x * 4;
    for (int y = 0; y < rect->h; y++)
        memcpy(copy + (size_t)y * (size_t)rect->w * 4,
               source + (size_t)y * (size_t)surface->pitch, (size_t)rect->w * 4);
    int result = gui_draw_image_rgba(data->gui, window_data->gui_window, rect->x,
                                     rect->y, rect->w, rect->h, copy);
    SDL_free(copy);
    if (result != 0)
        return SDL_SetError("JapOS SDL: window manager image update failed");
    return 0;
}

static int JAPOS_UpdateWindowFramebuffer(_THIS, SDL_Window *window,
                                         const SDL_Rect *rects, int numrects) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    if (!window_data || !window_data->surface)
        return SDL_SetError("JapOS SDL: window framebuffer was not created");
    SDL_Surface *surface = window_data->surface;
    SDL_Rect full;
    full.x = 0;
    full.y = 0;
    full.w = surface->w;
    full.h = surface->h;
    if (!rects || numrects <= 0) {
        rects = &full;
        numrects = 1;
    }
    SDL_Rect union_rect;
    int have_union = 0;
    for (int i = 0; i < numrects; i++) {
        SDL_Rect rect = rects[i];
        if (rect.x < 0) {
            rect.w += rect.x;
            rect.x = 0;
        }
        if (rect.y < 0) {
            rect.h += rect.y;
            rect.y = 0;
        }
        if (rect.x + rect.w > surface->w) rect.w = surface->w - rect.x;
        if (rect.y + rect.h > surface->h) rect.h = surface->h - rect.y;
        if (rect.w <= 0 || rect.h <= 0) continue;
        if (!window_data->direct) {
            if (present_gui_rect(data, window, surface, &rect) != 0) return -1;
        } else if (data->fb_fd >= 0) {
            struct fb_blit blit;
            memset(&blit, 0, sizeof(blit));
            blit.x = window_data->offset_x + rect.x;
            blit.y = window_data->offset_y + rect.y;
            blit.width = (uint32_t)rect.w;
            blit.height = (uint32_t)rect.h;
            blit.src_pitch = (uint32_t)surface->pitch;
            blit.pixels = (const Uint8 *)surface->pixels +
                          (size_t)rect.y * (size_t)surface->pitch +
                          (size_t)rect.x * 4;
            if (ioctl(data->fb_fd, FBIO_BLIT, &blit) != 0)
                return SDL_SetError("JapOS SDL: framebuffer blit failed");
        }
        if (!have_union) {
            union_rect = rect;
            have_union = 1;
        } else {
            int x1 = union_rect.x < rect.x ? union_rect.x : rect.x;
            int y1 = union_rect.y < rect.y ? union_rect.y : rect.y;
            int x2 = union_rect.x + union_rect.w > rect.x + rect.w
                         ? union_rect.x + union_rect.w
                         : rect.x + rect.w;
            int y2 = union_rect.y + union_rect.h > rect.y + rect.h
                         ? union_rect.y + union_rect.h
                         : rect.y + rect.h;
            union_rect.x = x1;
            union_rect.y = y1;
            union_rect.w = x2 - x1;
            union_rect.h = y2 - y1;
        }
    }
    if (!have_union) return 0;
    if (!window_data->direct) {
        if (gui_present(data->gui, window_data->gui_window) != 0)
            return SDL_SetError("JapOS SDL: window manager present failed");
        if (gui_sync(data->gui) != 0)
            return SDL_SetError("JapOS SDL: window manager sync failed");
        return 0;
    }
    if (data->gpu_fd >= 0) {
        int back = 1 - data->gpu_front;
        SDL_Rect write_rect = union_rect;
        if (!data->gpu_pending_valid[back]) {
            write_rect.x = 0;
            write_rect.y = 0;
            write_rect.w = surface->w;
            write_rect.h = surface->h;
        } else {
            SDL_Rect pending = data->gpu_pending[back];
            int x1 = pending.x < write_rect.x ? pending.x : write_rect.x;
            int y1 = pending.y < write_rect.y ? pending.y : write_rect.y;
            int x2 = pending.x + pending.w > write_rect.x + write_rect.w
                         ? pending.x + pending.w
                         : write_rect.x + write_rect.w;
            int y2 = pending.y + pending.h > write_rect.y + write_rect.h
                         ? pending.y + pending.h
                         : write_rect.y + write_rect.h;
            write_rect.x = x1;
            write_rect.y = y1;
            write_rect.w = x2 - x1;
            write_rect.h = y2 - y1;
        }
        struct gpu_buffer_io write_io;
        memset(&write_io, 0, sizeof(write_io));
        write_io.handle = data->gpu_buffers[back];
        write_io.x = (uint32_t)(window_data->offset_x + write_rect.x);
        write_io.y = (uint32_t)(window_data->offset_y + write_rect.y);
        write_io.width = (uint32_t)write_rect.w;
        write_io.height = (uint32_t)write_rect.h;
        write_io.pitch = (uint32_t)surface->pitch;
        write_io.pixels = (Uint8 *)surface->pixels +
                          (size_t)write_rect.y * (size_t)surface->pitch +
                          (size_t)write_rect.x * 4;
        if (ioctl(data->gpu_fd, GPU_IOC_WRITE_BUFFER, &write_io) != 0)
            return SDL_SetError("JapOS SDL: GPU buffer write failed");
        struct gpu_page_flip flip;
        memset(&flip, 0, sizeof(flip));
        flip.handle = data->gpu_buffers[back];
        flip.x = write_io.x;
        flip.y = write_io.y;
        flip.width = write_io.width;
        flip.height = write_io.height;
        flip.flags = GPU_PAGE_FLIP_WAIT;
        if (ioctl(data->gpu_fd, GPU_IOC_PAGE_FLIP, &flip) != 0)
            return SDL_SetError("JapOS SDL: GPU page flip failed");
        struct gpu_wait_fence wait;
        memset(&wait, 0, sizeof(wait));
        wait.fence = flip.fence;
        wait.timeout_ms = 1000;
        ioctl(data->gpu_fd, GPU_IOC_WAIT_FENCE, &wait);
        if (data->gpu_pending_valid[data->gpu_front] &&
            data->gpu_pending[data->gpu_front].w == 0) {
            data->gpu_pending[data->gpu_front] = union_rect;
        } else if (data->gpu_pending_valid[data->gpu_front]) {
            SDL_Rect pending = data->gpu_pending[data->gpu_front];
            int x1 = pending.x < union_rect.x ? pending.x : union_rect.x;
            int y1 = pending.y < union_rect.y ? pending.y : union_rect.y;
            int x2 = pending.x + pending.w > union_rect.x + union_rect.w
                         ? pending.x + pending.w
                         : union_rect.x + union_rect.w;
            int y2 = pending.y + pending.h > union_rect.y + union_rect.h
                         ? pending.y + pending.h
                         : union_rect.y + union_rect.h;
            data->gpu_pending[data->gpu_front].x = x1;
            data->gpu_pending[data->gpu_front].y = y1;
            data->gpu_pending[data->gpu_front].w = x2 - x1;
            data->gpu_pending[data->gpu_front].h = y2 - y1;
        }
        data->gpu_pending[back].x = 0;
        data->gpu_pending[back].y = 0;
        data->gpu_pending[back].w = 0;
        data->gpu_pending[back].h = 0;
        data->gpu_pending_valid[back] = 1;
        data->gpu_front = back;
    }
    return 0;
}

static void JAPOS_DestroyWindowFramebuffer(_THIS, SDL_Window *window) {
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    if (window_data && window_data->surface) {
        SDL_FreeSurface(window_data->surface);
        window_data->surface = NULL;
    }
}

static void pump_direct_keyboard(JapOS_VideoData *data) {
    unsigned char buffer[128];
    ssize_t count = read(0, buffer, sizeof(buffer));
    if (count <= 0) return;
    for (ssize_t i = 0; i < count; i++) {
        unsigned char byte = buffer[i];
        if (byte == 3) {
            SDL_SendQuit();
            continue;
        }
        if (byte == 27 && i + 2 < count && buffer[i + 1] == '[') {
            int key = 0;
            unsigned char code = buffer[i + 2];
            if (code == 'A') key = GUI_KEY_UP;
            else if (code == 'B') key = GUI_KEY_DOWN;
            else if (code == 'C') key = GUI_KEY_RIGHT;
            else if (code == 'D') key = GUI_KEY_LEFT;
            else if (code == 'H') key = GUI_KEY_HOME;
            else if (code == 'F') key = GUI_KEY_END;
            else if (code >= '1' && code <= '6' && i + 3 < count &&
                     buffer[i + 3] == '~') {
                if (code == '5') key = GUI_KEY_PAGE_UP;
                else if (code == '6') key = GUI_KEY_PAGE_DOWN;
                else if (code == '3') key = GUI_KEY_DELETE;
                else if (code == '1') key = GUI_KEY_HOME;
                else if (code == '4') key = GUI_KEY_END;
                i++;
            }
            if (key) {
                send_key_press(key);
                i += 2;
                continue;
            }
        }
        if (byte == '\r') byte = '\n';
        send_key_press(byte);
    }
    (void)data;
}

static void pump_direct_mouse(JapOS_VideoData *data) {
    if (data->mouse_fd < 0 || !data->direct_window) return;
    SDL_Window *window = data->direct_window;
    JapOS_WindowData *window_data = (JapOS_WindowData *)window->driverdata;
    struct mouse_event event;
    ssize_t count;
    while ((count = read(data->mouse_fd, &event, sizeof(event))) ==
           (ssize_t)sizeof(event)) {
        int x = event.x - window_data->offset_x;
        int y = event.y - window_data->offset_y;
        if (event.wheel != 0)
            SDL_SendMouseWheel(window, 0, 0.0f, (float)event.wheel,
                               SDL_MOUSEWHEEL_NORMAL);
        SDL_SendMouseMotion(window, 0, 0, x, y);
        int old_buttons = window_data->mouse_buttons;
        int buttons = (int)event.buttons;
        int changed = old_buttons ^ buttons;
        int map[3] = {SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE};
        int bits[3] = {MOUSE_BUTTON_LEFT, MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MIDDLE};
        for (int i = 0; i < 3; i++) {
            if (changed & bits[i]) {
                SDL_SendMouseButton(window, 0,
                                    (buttons & bits[i]) ? SDL_PRESSED : SDL_RELEASED,
                                    (Uint8)map[i]);
            }
        }
        window_data->mouse_buttons = buttons;
        window_data->mouse_x = x;
        window_data->mouse_y = y;
    }
}

static void JAPOS_PumpEvents(_THIS) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    if (data->gui) {
        struct gui_event event;
        int result;
        int guard = 0;
        while (guard++ < 128 &&
               (result = gui_poll_event(data->gui, &event, 0)) == 1)
            translate_gui_event(_this, &event);
        if (result < 0) SDL_SendQuit();
    }
    if (data->direct_active) {
        pump_direct_keyboard(data);
        pump_direct_mouse(data);
    }
}

static int JAPOS_WaitEventTimeout(_THIS, int timeout) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    struct pollfd fds[3];
    int count = 0;
    if (data->gui) {
        fds[count].fd = gui_fd(data->gui);
        fds[count].events = POLLIN;
        fds[count].revents = 0;
        count++;
    }
    if (data->direct_active) {
        fds[count].fd = 0;
        fds[count].events = POLLIN;
        fds[count].revents = 0;
        count++;
        if (data->mouse_fd >= 0) {
            fds[count].fd = data->mouse_fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            count++;
        }
    }
    if (count == 0) {
        SDL_Delay(timeout > 0 ? (Uint32)timeout : 1);
        return 0;
    }
    int result = poll(fds, count, timeout);
    if (result > 0) {
        JAPOS_PumpEvents(_this);
        return 1;
    }
    return 0;
}

static int JAPOS_SetClipboardText(_THIS, const char *text) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    SDL_free(data->clipboard);
    data->clipboard = text ? SDL_strdup(text) : NULL;
    return data->clipboard || !text ? 0 : SDL_OutOfMemory();
}

static char *JAPOS_GetClipboardText(_THIS) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    return SDL_strdup(data->clipboard ? data->clipboard : "");
}

static SDL_bool JAPOS_HasClipboardText(_THIS) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    return data->clipboard && data->clipboard[0] ? SDL_TRUE : SDL_FALSE;
}

static int JAPOS_SetPrimarySelectionText(_THIS, const char *text) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    SDL_free(data->primary_selection);
    data->primary_selection = text ? SDL_strdup(text) : NULL;
    return data->primary_selection || !text ? 0 : SDL_OutOfMemory();
}

static char *JAPOS_GetPrimarySelectionText(_THIS) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    return SDL_strdup(data->primary_selection ? data->primary_selection : "");
}

static SDL_bool JAPOS_HasPrimarySelectionText(_THIS) {
    JapOS_VideoData *data = (JapOS_VideoData *)_this->driverdata;
    return data->primary_selection && data->primary_selection[0] ? SDL_TRUE
                                                                   : SDL_FALSE;
}

static void JAPOS_DeleteDevice(SDL_VideoDevice *device) {
    JapOS_VideoData *data = (JapOS_VideoData *)device->driverdata;
    if (data) {
        SDL_free(data->clipboard);
        SDL_free(data->primary_selection);
        SDL_free(data);
    }
    SDL_free(device);
}

static SDL_VideoDevice *JAPOS_CreateDevice(void) {
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(*device));
    if (!device) {
        SDL_OutOfMemory();
        return NULL;
    }
    JapOS_VideoData *data = (JapOS_VideoData *)SDL_calloc(1, sizeof(*data));
    if (!data) {
        SDL_free(device);
        SDL_OutOfMemory();
        return NULL;
    }
    data->gpu_fd = -1;
    data->fb_fd = -1;
    data->mouse_fd = -1;
    device->driverdata = data;
    device->VideoInit = JAPOS_VideoInit;
    device->VideoQuit = JAPOS_VideoQuit;
    device->CreateSDLWindow = JAPOS_CreateWindow;
    device->SetWindowTitle = JAPOS_SetWindowTitle;
    device->DestroyWindow = JAPOS_DestroyWindow;
    device->CreateWindowFramebuffer = JAPOS_CreateWindowFramebuffer;
    device->UpdateWindowFramebuffer = JAPOS_UpdateWindowFramebuffer;
    device->DestroyWindowFramebuffer = JAPOS_DestroyWindowFramebuffer;
    device->PumpEvents = JAPOS_PumpEvents;
    device->WaitEventTimeout = JAPOS_WaitEventTimeout;
    device->SetClipboardText = JAPOS_SetClipboardText;
    device->GetClipboardText = JAPOS_GetClipboardText;
    device->HasClipboardText = JAPOS_HasClipboardText;
    device->SetPrimarySelectionText = JAPOS_SetPrimarySelectionText;
    device->GetPrimarySelectionText = JAPOS_GetPrimarySelectionText;
    device->HasPrimarySelectionText = JAPOS_HasPrimarySelectionText;
    device->free = JAPOS_DeleteDevice;
    return device;
}

VideoBootStrap DUMMY_bootstrap = {
    JAPOS_DRIVER_NAME, "JapOS libgui and VirtioGPU/framebuffer video driver",
    JAPOS_CreateDevice, NULL
};
