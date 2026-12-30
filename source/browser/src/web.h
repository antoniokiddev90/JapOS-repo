#ifndef WEB_H
#define WEB_H

#include <stddef.h>
#include <stdint.h>
#include <gui.h>

struct web_fetch_result {
    uint8_t *data;
    size_t length;
    char final_url[1024];
    char content_type[128];
    char disposition[512];
    int status;
};

struct web_host {
    void *userdata;
    int (*fetch)(void *userdata, const char *url, const char *method,
                 const char *body, struct web_fetch_result *out);
    void (*navigate)(void *userdata, const char *url);
    void (*alert)(void *userdata, const char *message);
    void (*log)(void *userdata, const char *message);
};

struct web_doc;

enum web_action_kind {
    WEB_ACTION_NONE = 0,
    WEB_ACTION_LINK,
    WEB_ACTION_FORM,
    WEB_ACTION_CHANGED,
    WEB_ACTION_FOCUS
};

struct web_action {
    enum web_action_kind kind;
    char url[1024];
    char method[8];
    char *body;
};

struct web_doc *web_doc_parse(struct web_host *host, const char *base_url,
                              const char *html, size_t length, int dark_theme);
void web_doc_free(struct web_doc *doc);
void web_doc_layout(struct web_doc *doc, int width);
int web_doc_height(struct web_doc *doc);
int web_doc_anchor_y(struct web_doc *doc, const char *id);
const char *web_doc_title(struct web_doc *doc);
const char *web_doc_url(struct web_doc *doc);
void web_doc_paint(struct web_doc *doc, gui_t *gui, int window,
                   int x, int y, int width, int height, int scroll_y);
int web_doc_click(struct web_doc *doc, int x, int y, struct web_action *action);
int web_doc_hover(struct web_doc *doc, int x, int y, char *url, size_t cap);
int web_doc_key(struct web_doc *doc, int key, struct web_action *action);
int web_doc_tick(struct web_doc *doc, uint64_t now_ms);
int web_doc_has_focus(struct web_doc *doc);
char *web_doc_selected_text(struct web_doc *doc);
void web_action_clear(struct web_action *action);
char *web_resolve_url(const char *base, const char *ref);
char *web_url_encode(const char *text);

#endif
