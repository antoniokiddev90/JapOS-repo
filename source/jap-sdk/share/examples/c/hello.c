#include <gui.h>
#include <stdio.h>

int main(void) {
    gui_t *gui = gui_connect("hello");
    if (!gui) {
        fprintf(stderr, "hello: start the desktop first (ui)\n");
        return 1;
    }
    int win = gui_create_window(gui, "Hello", 420, 260, "hello");
    if (win < 0) {
        gui_disconnect(gui);
        return 1;
    }
    gui_clear(gui, win, GUI_RGB(238, 242, 247));
    gui_round_rect(gui, win, 24, 24, 372, 120, 12, GUI_WHITE,
                   GUI_RGB(180, 192, 210));
    gui_circle(gui, win, 80, 84, 30, 1, GUI_ORANGE);
    gui_circle(gui, win, 150, 84, 30, 0, GUI_BLUE);
    gui_line(gui, win, 210, 54, 360, 114, GUI_RED);
    gui_line(gui, win, 360, 54, 210, 114, GUI_GREEN);
    gui_text(gui, win, 24, 164, 2, GUI_RGB(24, 32, 48), "Hello from C");
    gui_text(gui, win, 24, 204, 1, GUI_GRAY,
             "Close the window or press Esc.");
    gui_present(gui, win);
    struct gui_event event;
    for (;;) {
        if (gui_wait_event(gui, &event) < 0) break;
        if (event.type == GUI_EV_CLOSE) break;
        if (event.type == GUI_EV_KEY && event.key == GUI_KEY_ESCAPE) break;
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    printf("bye\n");
    return 0;
}
