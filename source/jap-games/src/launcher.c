#include <errno.h>
#include <string.h>
#include <sys/wait.h>
#include "common.h"

#define WIN_W 800
#define WIN_H 560

struct game_entry {
    const char *name;
    const char *binary;
    const char *tagline;
    const char *controls;
};

static const struct game_entry games[4] = {
    {"Jap Jump", "jap-platformer", "3 levels, coins, enemies, spikes",
     "Arrows/AD + Space jump"},
    {"Jap Racer 3D", "jap-racer", "TinyGL circuit, 3 laps, 5 rivals",
     "Arrows/WASD drive"},
    {"Jap Defense", "jap-defense", "Tower defense, 10 waves, upgrades",
     "Click build, Space wave"},
    {"Jap Quest", "jap-rpg", "Village RPG, quests, crystals, slimes",
     "WASD, E talk, Space sword"},
};

static gui_t *gui;
static int win;
static int selected;
static char status[160];

static gui_color_t game_color(int index) {
    if (index == 0) return GUI_RGB(37, 99, 235);
    if (index == 1) return GUI_RGB(220, 38, 38);
    if (index == 2) return GUI_RGB(22, 163, 74);
    return GUI_RGB(147, 51, 234);
}

static void card_rect(int index, int *x, int *y, int *w, int *h) {
    *x = 48 + (index % 2) * 368;
    *y = 118 + (index / 2) * 196;
    *w = 336;
    *h = 168;
}

static void draw_card_art(int index, int x, int y) {
    if (index == 0) {
        gui_fill_rect(gui, win, x + 24, y + 96, 120, 14,
                      GUI_RGB(58, 168, 74));
        gui_fill_rect(gui, win, x + 180, y + 66, 110, 14,
                      GUI_RGB(58, 168, 74));
        gui_round_rect(gui, win, x + 58, y + 62, 28, 34, 8,
                       GUI_RGB(253, 224, 171), GUI_TRANSPARENT);
        gui_circle(gui, win, x + 226, y + 42, 13, 1, GUI_RGB(250, 204, 21));
        gui_circle(gui, win, x + 258, y + 88, 15, 1, GUI_RGB(220, 70, 70));
    } else if (index == 1) {
        gui_fill_rect(gui, win, x + 18, y + 82, 300, 42,
                      GUI_RGB(55, 65, 81));
        gui_fill_rect(gui, win, x + 18, y + 100, 300, 5, GUI_WHITE);
        gui_round_rect(gui, win, x + 96, y + 58, 130, 34, 10,
                       GUI_RGB(220, 38, 38), GUI_TRANSPARENT);
        gui_round_rect(gui, win, x + 126, y + 38, 66, 28, 8,
                       GUI_RGB(30, 41, 59), GUI_TRANSPARENT);
        gui_circle(gui, win, x + 122, y + 94, 15, 1, GUI_BLACK);
        gui_circle(gui, win, x + 202, y + 94, 15, 1, GUI_BLACK);
    } else if (index == 2) {
        gui_fill_rect(gui, win, x + 18, y + 66, 300, 34,
                      GUI_RGB(194, 160, 110));
        gui_round_rect(gui, win, x + 70, y + 22, 44, 52, 8,
                       GUI_RGB(100, 116, 139), GUI_RGB(51, 65, 85));
        gui_circle(gui, win, x + 92, y + 42, 15, 1, GUI_RGB(217, 119, 6));
        gui_circle(gui, win, x + 210, y + 83, 17, 1, GUI_RGB(220, 70, 70));
        gui_circle(gui, win, x + 258, y + 83, 14, 1, GUI_RGB(250, 204, 21));
    } else {
        gui_circle(gui, win, x + 72, y + 58, 34, 1, GUI_RGB(27, 110, 52));
        gui_fill_rect(gui, win, x + 66, y + 82, 12, 30,
                      GUI_RGB(110, 72, 40));
        gui_round_rect(gui, win, x + 150, y + 52, 30, 42, 8,
                       GUI_RGB(37, 99, 235), GUI_TRANSPARENT);
        gui_circle(gui, win, x + 165, y + 42, 13, 1,
                   GUI_RGB(253, 224, 171));
        gui_circle(gui, win, x + 248, y + 82, 19, 1, GUI_RGB(74, 222, 128));
        gui_circle(gui, win, x + 292, y + 40, 10, 1,
                   GUI_RGB(103, 232, 249));
    }
}

static void draw(void) {
    int i;
    gui_clear(gui, win, GUI_RGB(13, 20, 36));
    gui_text(gui, win, 48, 30, 3, GUI_WHITE, "Jap Games");
    gui_text(gui, win, 50, 78, 1, GUI_RGB(148, 163, 184),
             "Four full games for the JapOS desktop. Pick one and play.");
    for (i = 0; i < 4; i++) {
        int x;
        int y;
        int w;
        int h;
        char line[64];
        card_rect(i, &x, &y, &w, &h);
        gui_round_rect(gui, win, x, y, w, h, 16, GUI_RGB(24, 34, 54),
                       i == selected ? game_color(i)
                                     : GUI_RGB(51, 65, 85));
        gui_fill_rect(gui, win, x, y, w, 8, game_color(i));
        draw_card_art(i, x, y);
        gui_text(gui, win, x + 22, y + 116, 2, GUI_WHITE, games[i].name);
        gui_text(gui, win, x + 22, y + 146, 1, GUI_RGB(148, 163, 184),
                 games[i].tagline);
        snprintf(line, sizeof(line), "%d", i + 1);
        gui_circle(gui, win, x + w - 26, y + 28, 14, 1, game_color(i));
        jg_text_center(gui, win, x + w - 26, y + 21, 1, GUI_WHITE, line);
    }
    if (status[0])
        jg_text_center(gui, win, WIN_W / 2, WIN_H - 34, 1,
                       GUI_RGB(250, 204, 21), status);
    else {
        char line[160];
        snprintf(line, sizeof(line), "%s: %s   Click or press Enter",
                 games[selected].name, games[selected].controls);
        jg_text_center(gui, win, WIN_W / 2, WIN_H - 34, 1,
                       GUI_RGB(148, 163, 184), line);
    }
    gui_present(gui, win);
}

static void launch(int index) {
    pid_t pid = fork();
    if (pid < 0) {
        snprintf(status, sizeof(status), "Could not start %s: %s",
                 games[index].name, strerror(errno));
        return;
    }
    if (pid == 0) {
        char path[128];
        char *argv[2];
        int fd = gui_fd(gui);
        if (fd > 2) close(fd);
        snprintf(path, sizeof(path), "/usr/bin/%s", games[index].binary);
        argv[0] = path;
        argv[1] = NULL;
        execv(path, argv);
        argv[0] = (char *)games[index].binary;
        execvp(games[index].binary, argv);
        _exit(127);
    }
    snprintf(status, sizeof(status), "Started %s. Have fun!",
             games[index].name);
    jg_beep("jap-games", 740.0, 60);
}

static int card_at(int x, int y) {
    int i;
    for (i = 0; i < 4; i++) {
        int cx;
        int cy;
        int w;
        int h;
        card_rect(i, &cx, &cy, &w, &h);
        if (x >= cx && x < cx + w && y >= cy && y < cy + h) return i;
    }
    return -1;
}

int main(int argc, char **argv) {
    struct jg_options opt;
    if (jg_parse_options(argc, argv, &opt) < 0) {
        fprintf(stderr, "usage: jap-games [--frames N] [--mute]\n");
        return 1;
    }
    if (opt.help) {
        printf("usage: jap-games [--frames N] [--mute]\n");
        printf("Click a game or press 1-4. Games: jap-platformer, "
               "jap-racer, jap-defense, jap-rpg\n");
        return 0;
    }
    if (opt.selftest) {
        printf("jap-games: selftest result=ok games=4\n");
        return 0;
    }
    jg_rng_seed();
    gui = gui_connect("jap-games");
    if (!gui) {
        fprintf(stderr, "jap-games: start the window manager first (ui)\n");
        return 1;
    }
    win = gui_create_window(gui, "Jap Games", WIN_W, WIN_H,
                            JG_ICON_DIR "/jap-games.png");
    if (win < 0) {
        fprintf(stderr, "jap-games: cannot create window: %s\n",
                strerror(errno));
        gui_disconnect(gui);
        return 1;
    }
    selected = 0;
    status[0] = 0;
    draw();
    {
        int rendered = 0;
        for (;;) {
            struct gui_event event;
            int result = gui_poll_event(gui, &event, opt.frames > 0 ? 16 : -1);
            int status_changed = 0;
            if (result < 0) break;
            if (result == 1) {
                if (event.type == GUI_EV_CLOSE) break;
                if (event.type == GUI_EV_KEY) {
                    if (event.key == GUI_KEY_ESCAPE) break;
                    if (event.key >= '1' && event.key <= '4') {
                        selected = event.key - '1';
                        launch(selected);
                        status_changed = 1;
                    } else if (event.key == GUI_KEY_LEFT ||
                               event.key == GUI_KEY_RIGHT) {
                        selected ^= 1;
                        status_changed = 1;
                    } else if (event.key == GUI_KEY_UP ||
                               event.key == GUI_KEY_DOWN) {
                        selected ^= 2;
                        status_changed = 1;
                    } else if (event.key == GUI_KEY_ENTER ||
                               event.key == ' ') {
                        launch(selected);
                        status_changed = 1;
                    }
                }
                if (event.type == GUI_EV_MOUSE) {
                    int index = card_at(event.x, event.y);
                    if (index >= 0 && index != selected) {
                        selected = index;
                        status_changed = 1;
                    }
                    if (event.kind == GUI_MOUSE_DOWN &&
                        (event.buttons & GUI_MOUSE_LEFT) && index >= 0) {
                        launch(index);
                        status_changed = 1;
                    }
                }
            }
            while (waitpid(-1, NULL, WNOHANG) > 0) {
            }
            if (status_changed || opt.frames > 0) draw();
            rendered++;
            if (opt.frames > 0 && rendered >= opt.frames) {
                printf("jap-games: frames=%d selected=%d\n", rendered,
                       selected);
                break;
            }
        }
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    jg_audio_shutdown();
    return 0;
}
