#include <gui.h>
#include <stdio.h>

#define BUTTON_ID 1
#define COUNT_LABEL 2
#define INPUT_ID 3
#define ECHO_LABEL 4

int main(void) {
    gui_t *gui = gui_connect("counter");
    if (!gui) {
        fprintf(stderr, "counter: start the desktop first (ui)\n");
        return 1;
    }
    int win = gui_create_window(gui, "Counter", 400, 300, "counter");
    if (win < 0) {
        gui_disconnect(gui);
        return 1;
    }
    int clicks = 0;
    gui_clear(gui, win, GUI_RGB(238, 242, 247));
    gui_text(gui, win, 24, 20, 2, GUI_RGB(24, 32, 48), "Counter");
    gui_button(gui, win, BUTTON_ID, 24, 116, 160, 38, "Click me");
    gui_label(gui, win, COUNT_LABEL, 24, 80, GUI_BLACK, "Clicks: 0");
    gui_textbox(gui, win, INPUT_ID, 24, 168, 320, 36,
                "type here and press Enter");
    gui_label(gui, win, ECHO_LABEL, 24, 216, GUI_BLACK,
              "Echo: (nothing yet)");
    gui_present(gui, win);
    struct gui_event event;
    for (;;) {
        char line[160];
        if (gui_wait_event(gui, &event) < 0) break;
        if (event.type == GUI_EV_CLOSE) break;
        if (event.type == GUI_EV_KEY && event.key == GUI_KEY_ESCAPE) break;
        if (event.type == GUI_EV_BUTTON && event.widget == BUTTON_ID) {
            clicks++;
            snprintf(line, sizeof(line), "Clicks: %d", clicks);
            gui_label(gui, win, COUNT_LABEL, 24, 80, GUI_BLACK, line);
            if (clicks == 10)
                gui_notify(gui, "Counter", "You reached 10 clicks",
                           GUI_NOTIFY_NORMAL);
            gui_present(gui, win);
        } else if (event.type == GUI_EV_TEXT_ENTER &&
                   event.widget == INPUT_ID) {
            snprintf(line, sizeof(line), "Echo: %.120s", event.text);
            gui_label(gui, win, ECHO_LABEL, 24, 216, GUI_BLACK, line);
            gui_present(gui, win);
        }
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    printf("final clicks: %d\n", clicks);
    return 0;
}
