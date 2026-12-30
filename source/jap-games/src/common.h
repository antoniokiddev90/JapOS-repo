#ifndef JAP_GAMES_COMMON_H
#define JAP_GAMES_COMMON_H
#include <gui.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/audio.h>
#include <time.h>
#include <unistd.h>

#define JG_ICON_DIR "/usr/share/jap-games/icons"

static inline long jg_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return 0;
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint32_t jg_rng_state = 0x2545f491u;

static inline void jg_rng_seed(void) {
    jg_rng_state ^= (uint32_t)jg_now_ms() * 2654435761u;
    jg_rng_state ^= (uint32_t)getpid() << 16;
    if (!jg_rng_state) jg_rng_state = 0x1234567u;
}

static inline uint32_t jg_rng_next(void) {
    uint32_t x = jg_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    jg_rng_state = x;
    return x;
}

static inline int jg_rng_range(int n) {
    if (n <= 0) return 0;
    return (int)(jg_rng_next() % (uint32_t)n);
}

static jap_audio_t *jg_audio;
static long jg_audio_retry_ms;
static int jg_audio_muted;

static inline void jg_beep(const char *name, double hz, int ms) {
    long now;
    if (jg_audio_muted || ms <= 0) return;
    if (ms > 120) ms = 120;
    now = jg_now_ms();
    if (!jg_audio) {
        if (now < jg_audio_retry_ms) return;
        jg_audio = jap_audio_open(name, 0, 70);
        if (!jg_audio) {
            jg_audio_retry_ms = now + 5000;
            return;
        }
    }
    if (jap_audio_tone(jg_audio, hz, ms, 55) < 0) {
        jap_audio_close(jg_audio);
        jg_audio = NULL;
        jg_audio_retry_ms = now + 5000;
    }
}

static inline void jg_audio_shutdown(void) {
    if (jg_audio) jap_audio_close(jg_audio);
    jg_audio = NULL;
}

struct jg_options {
    int selftest;
    int frames;
    int help;
};

static inline int jg_parse_options(int argc, char **argv,
                                   struct jg_options *opt) {
    int i;
    memset(opt, 0, sizeof(*opt));
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--selftest") == 0) {
            opt->selftest = 1;
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            opt->frames = atoi(argv[++i]);
            if (opt->frames <= 0 || opt->frames > 1000000) return -1;
        } else if (strcmp(argv[i], "--help") == 0 ||
                   strcmp(argv[i], "-h") == 0) {
            opt->help = 1;
        } else if (strcmp(argv[i], "--mute") == 0) {
            jg_audio_muted = 1;
        } else {
            return -1;
        }
    }
    return 0;
}

static inline void jg_text_center(gui_t *gui, int win, int cx, int y,
                                  int scale, gui_color_t color,
                                  const char *text) {
    gui_text(gui, win, cx - gui_text_width(text, scale) / 2, y, scale, color,
             text);
}

static inline void jg_overlay(gui_t *gui, int win, int win_w, int win_h,
                              const char *title, const char *line1,
                              const char *line2) {
    int w = 420;
    int h = 170;
    int x = (win_w - w) / 2;
    int y = (win_h - h) / 2;
    gui_round_rect(gui, win, x, y, w, h, 14, GUI_RGBA(8, 12, 22, 225),
                   GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, win_w / 2, y + 24, 2, GUI_WHITE, title);
    jg_text_center(gui, win, win_w / 2, y + 82, 1,
                   GUI_RGB(226, 232, 240), line1);
    jg_text_center(gui, win, win_w / 2, y + 110, 1,
                   GUI_RGB(148, 163, 184), line2);
}

static inline float jg_clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

#endif
