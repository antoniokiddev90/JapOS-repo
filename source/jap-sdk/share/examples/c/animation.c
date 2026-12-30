#include <gui.h>
#include <stdio.h>

static void draw(gui_t *gui, int win, int x, int y, int paused) {
    gui_clear(gui, win, GUI_RGB(16, 24, 40));
    gui_circle(gui, win, x, y, 24, 1, GUI_ORANGE);
    gui_circle(gui, win, x, y, 10, 1, GUI_YELLOW);
    gui_text(gui, win, 16, 288, 1, GUI_WHITE,
             paused ? "paused - click or space to resume"
                    : "click or space to pause, Esc to quit");
    gui_present(gui, win);
}

int main(void) {
    gui_t *gui = gui_connect("animation");
    if (!gui) {
        fprintf(stderr, "animation: start the desktop first (ui)\n");
        return 1;
    }
    int win = gui_create_window(gui, "Animation", 480, 320, "animation");
    if (win < 0) {
        gui_disconnect(gui);
        return 1;
    }
    int x = 60;
    int y = 60;
    int vx = 4;
    int vy = 3;
    int paused = 0;
    int done = 0;
    draw(gui, win, x, y, paused);
    while (!done) {
        struct gui_event event;
        int rc = gui_poll_event(gui, &event, 33);
        if (rc < 0) break;
        if (rc > 0) {
            if (event.type == GUI_EV_CLOSE) done = 1;
            if (event.type == GUI_EV_KEY && event.key == GUI_KEY_ESCAPE)
                done = 1;
            if (event.type == GUI_EV_MOUSE &&
                event.kind == GUI_MOUSE_DOWN) {
                paused = !paused;
                draw(gui, win, x, y, paused);
            }
            if (event.type == GUI_EV_KEY && event.key == ' ') {
                paused = !paused;
                draw(gui, win, x, y, paused);
            }
        } else if (!paused) {
            x += vx;
            y += vy;
            if (x < 28 || x > 452) vx = -vx;
            if (y < 28 || y > 268) vy = -vy;
            draw(gui, win, x, y, paused);
        }
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    return 0;
}
