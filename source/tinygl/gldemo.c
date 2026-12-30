#include <errno.h>
#include <fcntl.h>
#include <gui.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mouse.h>
#include <tgl_japos.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <GL/gl.h>

static uint64_t now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void usage(void) {
    printf("usage: gldemo [--window|--fullscreen|--offscreen] [--frames N]\n");
    printf("              [--width N] [--height N] [--bench]\n");
    printf("window mode needs the ui window manager; fullscreen uses\n");
    printf("/dev/gpu0 when present and the framebuffer otherwise.\n");
    printf("keys: arrows or drag rotate, space pauses, q or Esc quits\n");
}

static void make_texture(void) {
    static uint8_t texture[64 * 64 * 3];
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int checker = ((x >> 3) + (y >> 3)) & 1;
            uint8_t *pixel = texture + (y * 64 + x) * 3;
            pixel[0] = checker ? 245 : 28;
            pixel[1] = checker ? 166 : 92;
            pixel[2] = checker ? 35 : 210;
            if (x == 0 || y == 0 || x == 63 || y == 63) {
                pixel[0] = 20;
                pixel[1] = 24;
                pixel[2] = 32;
            }
        }
    }
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, 3, 64, 64, 0, GL_RGB,
                 GL_UNSIGNED_BYTE, texture);
}

static void setup_gl(int width, int height) {
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    float aspect = (float)width / (float)height;
    float top = 0.55f;
    glFrustum(-top * aspect, top * aspect, -top, top, 1.0f, 20.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_COLOR_MATERIAL);
    GLfloat light_position[] = {2.0f, 3.0f, 4.0f, 0.0f};
    GLfloat light_diffuse[] = {1.0f, 0.96f, 0.88f, 1.0f};
    GLfloat light_ambient[] = {0.22f, 0.24f, 0.30f, 1.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, light_position);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, light_diffuse);
    glLightfv(GL_LIGHT0, GL_AMBIENT, light_ambient);
    make_texture();
}

static void face(float nx, float ny, float nz,
                 float x1, float y1, float z1,
                 float x2, float y2, float z2,
                 float x3, float y3, float z3,
                 float x4, float y4, float z4,
                 float r, float g, float b) {
    glColor3f(r, g, b);
    glNormal3f(nx, ny, nz);
    glTexCoord2f(0.0f, 0.0f);
    glVertex3f(x1, y1, z1);
    glTexCoord2f(1.0f, 0.0f);
    glVertex3f(x2, y2, z2);
    glTexCoord2f(1.0f, 1.0f);
    glVertex3f(x3, y3, z3);
    glTexCoord2f(0.0f, 1.0f);
    glVertex3f(x4, y4, z4);
}

static void draw_cube(float angle_x, float angle_y) {
    glClearColor(0.035f, 0.055f, 0.10f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, -4.2f);
    glRotatef(angle_x, 1.0f, 0.0f, 0.0f);
    glRotatef(angle_y, 0.0f, 1.0f, 0.0f);
    glBegin(GL_QUADS);
    face(0, 0, 1, -1,-1,1, 1,-1,1, 1,1,1, -1,1,1, 1.0f, 0.72f, 0.35f);
    face(0, 0,-1, 1,-1,-1, -1,-1,-1, -1,1,-1, 1,1,-1, 0.35f, 0.65f, 1.0f);
    face(1, 0, 0, 1,-1,1, 1,-1,-1, 1,1,-1, 1,1,1, 0.45f, 1.0f, 0.55f);
    face(-1,0, 0, -1,-1,-1, -1,-1,1, -1,1,1, -1,1,-1, 1.0f, 0.42f, 0.48f);
    face(0, 1, 0, -1,1,1, 1,1,1, 1,1,-1, -1,1,-1, 0.85f, 0.55f, 1.0f);
    face(0,-1, 0, -1,-1,-1, 1,-1,-1, 1,-1,1, -1,-1,1, 0.35f, 0.90f, 0.95f);
    glEnd();
}

static void print_stats(const char *mode, const char *backend, int frames,
                        uint64_t elapsed_ns, uint64_t damage_pixels,
                        uint64_t full_pixels, uint64_t convert_ns,
                        uint64_t present_ns, int width, int height) {
    double seconds = (double)elapsed_ns / 1000000000.0;
    double fps = seconds > 0.0 ? (double)frames / seconds : 0.0;
    double damage_percent = full_pixels ?
        100.0 * (double)damage_pixels / (double)full_pixels : 0.0;
    printf("gldemo: mode=%s backend=%s size=%dx%d frames=%d fps=%.2f "
           "damage=%.1f%% convert=%.3fms/frame present=%.3fms/frame\n",
           mode, backend, width, height, frames, fps, damage_percent,
           frames ? (double)convert_ns / (double)frames / 1000000.0 : 0.0,
           frames ? (double)present_ns / (double)frames / 1000000.0 : 0.0);
    printf("gldemo: all tests passed\n");
}

static int run_window(int frames, int width, int height, int bench) {
    gui_t *gui = gui_connect("gldemo");
    if (!gui) {
        fprintf(stderr, "gldemo: start the window manager first (ui)\n");
        return 1;
    }
    int win = gui_create_window(gui, "TinyGL cube", width, height, "settings");
    if (win < 0) {
        fprintf(stderr, "gldemo: cannot create window: %s\n", strerror(errno));
        gui_disconnect(gui);
        return 1;
    }
    gui_gl_t *gl = gui_gl_create(gui, win);
    if (!gl) {
        fprintf(stderr, "gldemo: cannot create TinyGL context: %s\n",
                strerror(errno));
        gui_destroy_window(gui, win);
        gui_disconnect(gui);
        return 1;
    }
    gui_gl_size(gl, &width, &height);
    setup_gl(width, height);
    float angle_x = 24.0f;
    float angle_y = 32.0f;
    int paused = 0;
    int done = 0;
    int rendered = 0;
    int dragging = 0;
    int last_x = 0;
    int last_y = 0;
    uint64_t start = now_ns();
    while (!done && (frames == 0 || rendered < frames)) {
        struct gui_event event;
        int result = gui_poll_event(gui, &event, bench ? 0 : 16);
        if (result < 0) break;
        if (result == 1) {
            if (event.type == GUI_EV_CLOSE) break;
            if (event.type == GUI_EV_KEY) {
                if (event.key == GUI_KEY_ESCAPE || event.key == 'q') break;
                if (event.key == ' ') paused = !paused;
                if (event.key == GUI_KEY_LEFT) angle_y -= 6.0f;
                if (event.key == GUI_KEY_RIGHT) angle_y += 6.0f;
                if (event.key == GUI_KEY_UP) angle_x -= 6.0f;
                if (event.key == GUI_KEY_DOWN) angle_x += 6.0f;
            }
            if (event.type == GUI_EV_MOUSE) {
                if (event.kind == GUI_MOUSE_DOWN &&
                    (event.buttons & GUI_MOUSE_LEFT)) {
                    dragging = 1;
                    last_x = event.x;
                    last_y = event.y;
                } else if (event.kind == GUI_MOUSE_UP) {
                    dragging = 0;
                } else if (dragging && event.kind == GUI_MOUSE_MOVE) {
                    angle_y += (float)(event.x - last_x) * 0.5f;
                    angle_x += (float)(event.y - last_y) * 0.5f;
                    last_x = event.x;
                    last_y = event.y;
                }
            }
            if (!bench && frames == 0) continue;
        }
        draw_cube(angle_x, angle_y);
        if (gui_gl_swap_buffers(gl) < 0) {
            fprintf(stderr, "gldemo: present failed: %s\n", strerror(errno));
            done = 1;
            break;
        }
        if (bench) gui_sync(gui);
        rendered++;
        if (!paused) {
            angle_y += 2.4f;
            angle_x += 0.7f;
        }
    }
    uint64_t elapsed = now_ns() - start;
    struct gui_gl_stats stats;
    gui_gl_stats(gl, &stats);
    print_stats("window", "libgui-window", rendered, elapsed,
                stats.damage_pixels, stats.full_pixels, stats.convert_ns,
                stats.present_ns, width, height);
    gui_gl_destroy(gl);
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    return done && rendered == 0 ? 1 : 0;
}

static int run_surface(int fullscreen, int frames, int width, int height) {
    int flags = fullscreen ? TGL_SURFACE_FULLSCREEN : TGL_SURFACE_OFFSCREEN;
    tgl_surface_t *surface = tgl_surface_create(width, height, flags);
    if (!surface) {
        fprintf(stderr, "gldemo: cannot create TinyGL surface: %s\n",
                strerror(errno));
        if (fullscreen && errno == EBUSY)
            fprintf(stderr, "gldemo: GPU master busy, close ui first\n");
        return 1;
    }
    setup_gl(width, height);
    struct termios old_termios;
    int have_termios = 0;
    int old_flags = -1;
    if (fullscreen && tcgetattr(STDIN_FILENO, &old_termios) == 0) {
        struct termios raw = old_termios;
        raw.c_lflag &= ~(ICANON | ECHO);
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
            have_termios = 1;
            old_flags = fcntl(STDIN_FILENO, F_GETFL, 0);
            if (old_flags >= 0)
                fcntl(STDIN_FILENO, F_SETFL, old_flags | O_NONBLOCK);
        }
    }
    float angle_x = 24.0f;
    float angle_y = 32.0f;
    int rendered = 0;
    int limit = frames ? frames : 0;
    uint64_t start = now_ns();
    while (limit == 0 || rendered < limit) {
        if (fullscreen && limit == 0) {
            char key = 0;
            ssize_t count = read(STDIN_FILENO, &key, 1);
            if (count == 1 && (key == 'q' || key == 27)) break;
        }
        draw_cube(angle_x, angle_y);
        if (tgl_surface_swap_buffers(surface) < 0) {
            fprintf(stderr, "gldemo: present failed: %s\n", strerror(errno));
            if (have_termios)
                tcsetattr(STDIN_FILENO, TCSANOW, &old_termios);
            if (old_flags >= 0)
                fcntl(STDIN_FILENO, F_SETFL, old_flags);
            tgl_surface_destroy(surface);
            return 1;
        }
        rendered++;
        angle_y += 2.4f;
        angle_x += 0.7f;
        if (fullscreen && limit == 0) usleep(16000);
    }
    uint64_t elapsed = now_ns() - start;
    struct tgl_stats stats;
    tgl_surface_stats(surface, &stats);
    const char *backend = tgl_backend_name(tgl_surface_backend(surface));
    if (have_termios) tcsetattr(STDIN_FILENO, TCSANOW, &old_termios);
    if (old_flags >= 0) fcntl(STDIN_FILENO, F_SETFL, old_flags);
    print_stats(fullscreen ? "fullscreen" : "offscreen", backend, rendered,
                elapsed, stats.damage_pixels, stats.full_pixels,
                stats.convert_ns, stats.present_ns, width, height);
    tgl_surface_destroy(surface);
    return 0;
}

int main(int argc, char **argv) {
    int mode = 0;
    int frames = 0;
    int width = 640;
    int height = 480;
    int bench = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "--window") == 0) {
            mode = 0;
        } else if (strcmp(argv[i], "--fullscreen") == 0) {
            mode = 1;
        } else if (strcmp(argv[i], "--offscreen") == 0) {
            mode = 2;
        } else if (strcmp(argv[i], "--bench") == 0) {
            bench = 1;
            if (!frames) frames = 120;
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            width = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            height = atoi(argv[++i]);
        } else {
            usage();
            return 1;
        }
    }
    if (frames < 0 || frames > 100000 || width < 120 || width > 1280 ||
        height < 80 || height > 800) {
        usage();
        return 1;
    }
    if (mode == 0) return run_window(frames, width, height, bench);
    return run_surface(mode == 1, frames, width, height);
}
