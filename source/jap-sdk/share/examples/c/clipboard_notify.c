#include <gui.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COPY_BUTTON 1
#define PASTE_BUTTON 2
#define INPUT_ID 3
#define STATUS_LABEL 4

int main(void) {
    gui_t *gui = gui_connect("clipboard-notify");
    if (!gui) {
        fprintf(stderr, "clipboard_notify: start the desktop first (ui)\n");
        return 1;
    }
    int win = gui_create_window(gui, "Clipboard and notifications", 460, 320,
                                "clipboard-notify");
    if (win < 0) {
        gui_disconnect(gui);
        return 1;
    }
    char current[128] = "text to copy";
    gui_clear(gui, win, GUI_RGB(238, 242, 247));
    gui_text(gui, win, 24, 20, 2, GUI_RGB(24, 32, 48),
             "Clipboard and notifications");
    gui_textbox(gui, win, INPUT_ID, 24, 72, 380, 36, current);
    gui_button(gui, win, COPY_BUTTON, 24, 124, 180, 38, "Copy text");
    gui_button(gui, win, PASTE_BUTTON, 220, 124, 180, 38, "Paste text");
    gui_label(gui, win, STATUS_LABEL, 24, 216, GUI_BLACK,
              "Clipboard: (not read yet)");
    gui_present(gui, win);
    struct gui_event event;
    for (;;) {
        char line[160];
        if (gui_wait_event(gui, &event) < 0) break;
        if (event.type == GUI_EV_CLOSE) break;
        if (event.type == GUI_EV_KEY && event.key == GUI_KEY_ESCAPE) break;
        if (event.type == GUI_EV_TEXT && event.widget == INPUT_ID) {
            snprintf(current, sizeof(current), "%s", event.text);
        } else if (event.type == GUI_EV_BUTTON &&
                   event.widget == COPY_BUTTON) {
            gui_clipboard_set_text(gui, current);
            gui_label(gui, win, STATUS_LABEL, 24, 216, GUI_BLACK,
                      "Clipboard: copied");
            gui_notify(gui, "Clipboard", "Text copied from C",
                       GUI_NOTIFY_LOW);
            gui_present(gui, win);
        } else if (event.type == GUI_EV_BUTTON &&
                   event.widget == PASTE_BUTTON) {
            char *text = gui_clipboard_get_text(gui);
            snprintf(line, sizeof(line), "Clipboard: %.110s",
                     text ? text : "(empty)");
            gui_label(gui, win, STATUS_LABEL, 24, 216, GUI_BLACK, line);
            if (text) {
                snprintf(current, sizeof(current), "%s", text);
                gui_textbox(gui, win, INPUT_ID, 24, 72, 380, 36, current);
                free(text);
            }
            gui_present(gui, win);
        } else if (event.type == GUI_EV_DROP && event.drop_data) {
            snprintf(line, sizeof(line), "Dropped: %.110s", event.drop_data);
            gui_label(gui, win, STATUS_LABEL, 24, 216, GUI_BLACK, line);
            gui_present(gui, win);
        }
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    return 0;
}
