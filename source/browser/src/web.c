#include "web.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <quickjs.h>

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_SIMD
#define STBI_ASSERT(x) ((void)(x))
#include "stb_image.h"

#define MAX_NODES 20000
#define MAX_RULES 512
#define MAX_TIMERS 64
#define JS_MEMORY_LIMIT (32 * 1024 * 1024)
#define JS_STACK_LIMIT (512 * 1024)
#define JS_DEADLINE_MS 2000

struct style {
    gui_color_t color;
    gui_color_t background;
    int has_background;
    int font_scale;
    int bold;
    int italic;
    int underline;
    int align;
    int display;
    int margin[4];
    int padding[4];
    int width;
    int border_width;
    gui_color_t border_color;
    int line_height;
};

enum display_kind {
    DISP_INLINE = 0,
    DISP_BLOCK = 1,
    DISP_NONE = 2,
    DISP_INLINE_BLOCK = 3
};

struct node {
    char tag[32];
    char *text;
    char *id;
    char *class_name;
    char *href;
    char *src;
    char *alt;
    char *name;
    char *value;
    char *type;
    char *style_attr;
    char *action;
    char *method;
    char *placeholder;
    char *onclick;
    char *onsubmit;
    int checked;
    int selected;
    int attr_width;
    int attr_height;
    struct node *parent;
    struct node *first_child;
    struct node *last_child;
    struct node *next;
    struct style style;
    int x;
    int y;
    int width;
    int height;
    uint8_t *image;
    int image_width;
    int image_height;
    int image_tried;
    JSValue js_object;
    int js_object_valid;
};

struct css_rule {
    char selector[128];
    char *declarations;
    int specificity;
    int order;
};

struct paint_item {
    int kind;
    int x;
    int y;
    int width;
    int height;
    gui_color_t color;
    gui_color_t background;
    int has_background;
    int scale;
    int bold;
    int underline;
    char *text;
    struct node *node;
};

struct js_timer {
    int id;
    uint64_t due_ms;
    int interval_ms;
    JSValue callback;
    int active;
};

struct web_doc {
    struct web_host *host;
    char *base_url;
    char *title;
    struct node *root;
    struct node *body;
    int node_count;
    struct css_rule rules[MAX_RULES];
    int rule_count;
    struct paint_item *items;
    int item_count;
    int item_capacity;
    int layout_width;
    int document_height;
    int dark_theme;
    struct node *focused;
    JSRuntime *runtime;
    JSContext *context;
    JSClassID element_class;
    JSValue style_proto;
    uint64_t js_deadline_ms;
    struct js_timer timers[MAX_TIMERS];
    int next_timer_id;
    int scripts_ran;
};

static char *xstrdup(const char *text) {
    size_t length;
    char *copy;
    if (!text) text = "";
    length = strlen(text);
    copy = malloc(length + 1);
    if (copy) memcpy(copy, text, length + 1);
    return copy;
}

static char *xstrndup(const char *text, size_t length) {
    char *copy = malloc(length + 1);
    if (!copy) return NULL;
    memcpy(copy, text, length);
    copy[length] = 0;
    return copy;
}

static int starts_with_ci(const char *text, const char *prefix) {
    while (*prefix) {
        if (tolower((unsigned char)*text) != tolower((unsigned char)*prefix))
            return 0;
        text++;
        prefix++;
    }
    return 1;
}

static int equal_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static char *trim_dup(const char *text) {
    size_t length;
    while (*text && isspace((unsigned char)*text)) text++;
    length = strlen(text);
    while (length > 0 && isspace((unsigned char)text[length - 1])) length--;
    return xstrndup(text, length);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static int utf8_length(const char *text) {
    int count = 0;
    while (*text) {
        if (((unsigned char)*text & 0xc0) != 0x80) count++;
        text++;
    }
    return count;
}

static int text_pixel_width(const char *text, int scale) {
    return utf8_length(text) * 8 * scale;
}

char *web_url_encode(const char *text) {
    static const char hex[] = "0123456789ABCDEF";
    size_t cap = strlen(text) * 3 + 1;
    char *out = malloc(cap);
    size_t pos = 0;
    if (!out) return NULL;
    for (size_t i = 0; text[i]; i++) {
        unsigned char c = (unsigned char)text[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out[pos++] = (char)c;
        } else if (c == ' ') {
            out[pos++] = '+';
        } else {
            out[pos++] = '%';
            out[pos++] = hex[c >> 4];
            out[pos++] = hex[c & 15];
        }
    }
    out[pos] = 0;
    return out;
}

static int has_scheme(const char *url) {
    const char *colon = strchr(url, ':');
    const char *slash = strchr(url, '/');
    if (!colon || colon == url) return 0;
    if (slash && slash < colon) return 0;
    for (const char *p = url; p < colon; p++) {
        if (!isalnum((unsigned char)*p) && *p != '+' && *p != '-' && *p != '.')
            return 0;
    }
    return 1;
}

static void normalize_path(char *path) {
    char *parts[128];
    int count = 0;
    char *copy = xstrdup(path);
    char *save = NULL;
    char *token;
    int absolute = path[0] == '/';
    size_t pos = 0;
    if (!copy) return;
    for (token = strtok_r(copy, "/", &save); token;
         token = strtok_r(NULL, "/", &save)) {
        if (strcmp(token, ".") == 0) continue;
        if (strcmp(token, "..") == 0) {
            if (count > 0) count--;
            continue;
        }
        if (count < 128) parts[count++] = token;
    }
    if (absolute) path[pos++] = '/';
    for (int i = 0; i < count; i++) {
        size_t length = strlen(parts[i]);
        if (i > 0) path[pos++] = '/';
        memcpy(path + pos, parts[i], length);
        pos += length;
    }
    if (pos == 0) path[pos++] = '/';
    path[pos] = 0;
    free(copy);
}

char *web_resolve_url(const char *base, const char *ref) {
    char *result;
    char *fragment;
    size_t cap;
    if (!ref) ref = "";
    while (*ref && isspace((unsigned char)*ref)) ref++;
    if (has_scheme(ref)) return xstrdup(ref);
    if (!base || !has_scheme(base)) return xstrdup(ref);
    cap = strlen(base) + strlen(ref) + 8;
    result = malloc(cap);
    if (!result) return NULL;
    if (ref[0] == '/' && ref[1] == '/') {
        const char *colon = strchr(base, ':');
        snprintf(result, cap, "%.*s:%s", (int)(colon - base), base, ref);
        return result;
    }
    if (ref[0] == '#') {
        snprintf(result, cap, "%s%s", base, ref);
        fragment = strchr(result, '#');
        if (fragment && fragment != result + strlen(base)) *fragment = 0;
        snprintf(result + strlen(result), cap - strlen(result), "%s", ref);
        return result;
    }
    {
        const char *authority = strstr(base, "://");
        const char *path_start;
        const char *query;
        char *merged;
        if (!authority) {
            snprintf(result, cap, "%s", ref);
            return result;
        }
        authority += 3;
        path_start = strchr(authority, '/');
        if (ref[0] == '/') {
            snprintf(result, cap, "%.*s%s",
                     (int)((path_start ? path_start : base + strlen(base)) - base),
                     base, ref);
        } else if (ref[0] == '?') {
            query = strchr(base, '?');
            snprintf(result, cap, "%.*s%s",
                     (int)((query ? query : base + strlen(base)) - base),
                     base, ref);
        } else {
            const char *last_slash = path_start ? strrchr(path_start, '/') : NULL;
            char *path_copy;
            char *suffix;
            size_t path_length;
            if (!last_slash) {
                snprintf(result, cap, "%.*s/%s",
                         (int)(base + strlen(base) - base), base, ref);
                return result;
            }
            merged = malloc(cap);
            if (!merged) {
                free(result);
                return NULL;
            }
            snprintf(merged, cap, "%.*s%s",
                     (int)(last_slash - path_start + 1), path_start, ref);
            suffix = merged;
            while (*suffix && *suffix != '?' && *suffix != '#') suffix++;
            path_copy = xstrndup(merged, (size_t)(suffix - merged));
            normalize_path(path_copy);
            path_length = strlen(path_copy);
            snprintf(result, cap, "%.*s%s%s",
                     (int)(path_start - base), base, path_copy, suffix);
            (void)path_length;
            free(path_copy);
            free(merged);
        }
    }
    return result;
}

static void decode_entities(char *text) {
    char *read = text;
    char *write = text;
    while (*read) {
        if (*read == '&') {
            char *semi = strchr(read, ';');
            if (semi && semi - read < 12) {
                char name[16];
                size_t length = (size_t)(semi - read - 1);
                memcpy(name, read + 1, length);
                name[length] = 0;
                if (strcmp(name, "amp") == 0) { *write++ = '&'; read = semi + 1; continue; }
                if (strcmp(name, "lt") == 0) { *write++ = '<'; read = semi + 1; continue; }
                if (strcmp(name, "gt") == 0) { *write++ = '>'; read = semi + 1; continue; }
                if (strcmp(name, "quot") == 0) { *write++ = '"'; read = semi + 1; continue; }
                if (strcmp(name, "apos") == 0 || strcmp(name, "#39") == 0) { *write++ = '\''; read = semi + 1; continue; }
                if (strcmp(name, "nbsp") == 0) { *write++ = ' '; read = semi + 1; continue; }
                {
                    static const struct { const char *name; long code; }
                    named[] = {
                        { "copy", 169 }, { "reg", 174 }, { "trade", 8482 },
                        { "hellip", 8230 }, { "mdash", 8212 },
                        { "ndash", 8211 }, { "laquo", 171 },
                        { "raquo", 187 }, { "eacute", 233 },
                        { "egrave", 232 }, { "agrave", 224 },
                        { "aacute", 225 }, { "acirc", 226 },
                        { "atilde", 227 }, { "ccedil", 231 },
                        { "iacute", 237 }, { "oacute", 243 },
                        { "ocirc", 244 }, { "otilde", 245 },
                        { "uacute", 250 }, { "uuml", 252 },
                        { "Eacute", 201 }, { "Aacute", 193 },
                        { "Atilde", 195 }, { "Ccedil", 199 },
                        { "Otilde", 213 }, { "deg", 176 },
                        { "plusmn", 177 }, { "times", 215 },
                        { "divide", 247 }, { "euro", 8364 },
                        { "pound", 163 }, { "cent", 162 },
                        { "bull", 8226 }, { "middot", 183 },
                        { "lsquo", 8216 }, { "rsquo", 8217 },
                        { "ldquo", 8220 }, { "rdquo", 8221 },
                        { NULL, 0 }
                    };
                    int done = 0;
                    for (int i = 0; named[i].name; i++) {
                        long code;
                        if (strcmp(name, named[i].name) != 0) continue;
                        code = named[i].code;
                        if (code < 128) {
                            *write++ = (char)code;
                        } else if (code < 2048) {
                            *write++ = (char)(0xc0 | (code >> 6));
                            *write++ = (char)(0x80 | (code & 63));
                        } else {
                            *write++ = (char)(0xe0 | (code >> 12));
                            *write++ = (char)(0x80 | ((code >> 6) & 63));
                            *write++ = (char)(0x80 | (code & 63));
                        }
                        read = semi + 1;
                        done = 1;
                        break;
                    }
                    if (done) continue;
                }
                if (name[0] == '#') {
                    long code = strtol(name + 1, NULL, name[1] == 'x' || name[1] == 'X' ? 16 : 10);
                    if (code > 0 && code < 128) {
                        *write++ = (char)code;
                        read = semi + 1;
                        continue;
                    }
                    if (code >= 128 && code < 2048) {
                        *write++ = (char)(0xc0 | (code >> 6));
                        *write++ = (char)(0x80 | (code & 63));
                        read = semi + 1;
                        continue;
                    }
                    if (code >= 65536) {
                        *write++ = '?';
                        read = semi + 1;
                        continue;
                    }
                    if (code >= 2048 && code < 65536) {
                        *write++ = (char)(0xe0 | (code >> 12));
                        *write++ = (char)(0x80 | ((code >> 6) & 63));
                        *write++ = (char)(0x80 | (code & 63));
                        read = semi + 1;
                        continue;
                    }
                }
            }
        }
        *write++ = *read++;
    }
    *write = 0;
}

static struct node *node_new(struct web_doc *doc, const char *tag) {
    struct node *node;
    if (doc->node_count >= MAX_NODES) return NULL;
    node = calloc(1, sizeof(*node));
    if (!node) return NULL;
    snprintf(node->tag, sizeof(node->tag), "%s", tag);
    doc->node_count++;
    return node;
}

static void node_append(struct node *parent, struct node *child) {
    if (!parent || !child) return;
    child->parent = parent;
    if (parent->last_child) parent->last_child->next = child;
    else parent->first_child = child;
    parent->last_child = child;
}

static void node_free(struct web_doc *doc, struct node *node) {
    struct node *child;
    if (!node) return;
    child = node->first_child;
    while (child) {
        struct node *next = child->next;
        node_free(doc, child);
        child = next;
    }
    if (node->js_object_valid && doc->context)
        JS_FreeValue(doc->context, node->js_object);
    free(node->text);
    free(node->id);
    free(node->class_name);
    free(node->href);
    free(node->src);
    free(node->alt);
    free(node->name);
    free(node->value);
    free(node->type);
    free(node->style_attr);
    free(node->action);
    free(node->method);
    free(node->placeholder);
    free(node->onclick);
    free(node->onsubmit);
    if (node->image) stbi_image_free(node->image);
    free(node);
}

static int is_void_tag(const char *tag) {
    static const char *tags[] = {
        "br", "hr", "img", "input", "meta", "link", "col", "wbr", "source",
        NULL
    };
    for (int i = 0; tags[i]; i++)
        if (strcmp(tag, tags[i]) == 0) return 1;
    return 0;
}

static void set_attr(struct node *node, const char *name, const char *value) {
    char *copy = xstrdup(value);
    if (!copy) return;
    decode_entities(copy);
    if (strcmp(name, "id") == 0) { free(node->id); node->id = copy; }
    else if (strcmp(name, "class") == 0) { free(node->class_name); node->class_name = copy; }
    else if (strcmp(name, "href") == 0) { free(node->href); node->href = copy; }
    else if (strcmp(name, "src") == 0) { free(node->src); node->src = copy; }
    else if (strcmp(name, "alt") == 0) { free(node->alt); node->alt = copy; }
    else if (strcmp(name, "name") == 0) { free(node->name); node->name = copy; }
    else if (strcmp(name, "value") == 0) { free(node->value); node->value = copy; }
    else if (strcmp(name, "type") == 0) { free(node->type); node->type = copy; }
    else if (strcmp(name, "style") == 0) { free(node->style_attr); node->style_attr = copy; }
    else if (strcmp(name, "action") == 0) { free(node->action); node->action = copy; }
    else if (strcmp(name, "method") == 0) { free(node->method); node->method = copy; }
    else if (strcmp(name, "placeholder") == 0) { free(node->placeholder); node->placeholder = copy; }
    else if (strcmp(name, "onclick") == 0) { free(node->onclick); node->onclick = copy; }
    else if (strcmp(name, "onsubmit") == 0) { free(node->onsubmit); node->onsubmit = copy; }
    else if (strcmp(name, "checked") == 0) { node->checked = 1; free(copy); }
    else if (strcmp(name, "selected") == 0) { node->selected = 1; free(copy); }
    else if (strcmp(name, "width") == 0) { node->attr_width = atoi(copy); free(copy); }
    else if (strcmp(name, "height") == 0) { node->attr_height = atoi(copy); free(copy); }
    else free(copy);
}

static void add_text_node(struct web_doc *doc, struct node *parent,
                          const char *text, size_t length) {
    struct node *node;
    char *copy;
    int only_space = 1;
    for (size_t i = 0; i < length; i++)
        if (!isspace((unsigned char)text[i])) only_space = 0;
    if (length == 0) return;
    if (only_space && parent && strcmp(parent->tag, "pre") != 0) {
        copy = xstrdup(" ");
    } else {
        copy = xstrndup(text, length);
        if (copy) decode_entities(copy);
    }
    if (!copy) return;
    node = node_new(doc, "#text");
    if (!node) {
        free(copy);
        return;
    }
    node->text = copy;
    node_append(parent, node);
}

static const char *find_raw_end(const char *text, const char *tag) {
    size_t length = strlen(tag);
    for (const char *p = text; *p; p++) {
        if (p[0] == '<' && p[1] == '/' &&
            strncasecmp(p + 2, tag, length) == 0)
            return p;
    }
    return text + strlen(text);
}

static void parse_html_into(struct web_doc *doc, struct node *root,
                            const char *html, size_t length) {
    char *buffer = xstrndup(html, length);
    struct node *stack[256];
    int depth = 0;
    const char *p;
    if (!buffer) return;
    stack[depth++] = root;
    p = buffer;
    while (*p) {
        if (*p != '<') {
            const char *start = p;
            while (*p && *p != '<') p++;
            add_text_node(doc, stack[depth - 1], start, (size_t)(p - start));
            continue;
        }
        if (strncmp(p, "<!--", 4) == 0) {
            const char *end = strstr(p + 4, "-->");
            p = end ? end + 3 : p + strlen(p);
            continue;
        }
        if (p[1] == '!' || p[1] == '?') {
            const char *end = strchr(p, '>');
            p = end ? end + 1 : p + strlen(p);
            continue;
        }
        if (p[1] == '/') {
            char tag[32];
            int pos = 0;
            p += 2;
            while (*p && (isalnum((unsigned char)*p) || *p == '-') &&
                   pos < 31)
                tag[pos++] = (char)tolower((unsigned char)*p++);
            tag[pos] = 0;
            while (*p && *p != '>') p++;
            if (*p) p++;
            for (int i = depth - 1; i > 0; i--) {
                if (strcmp(stack[i]->tag, tag) == 0) {
                    depth = i;
                    break;
                }
            }
            continue;
        }
        {
            char tag[32];
            int pos = 0;
            struct node *node;
            int self_closing = 0;
            p++;
            while (*p && (isalnum((unsigned char)*p) || *p == '-') &&
                   pos < 31)
                tag[pos++] = (char)tolower((unsigned char)*p++);
            tag[pos] = 0;
            if (tag[0] == 0) continue;
            if ((strcmp(tag, "p") == 0 || strcmp(tag, "li") == 0 ||
                 strcmp(tag, "tr") == 0 || strcmp(tag, "td") == 0 ||
                 strcmp(tag, "th") == 0 || strcmp(tag, "option") == 0) &&
                depth > 1 && strcmp(stack[depth - 1]->tag, tag) == 0)
                depth--;
            node = node_new(doc, tag);
            if (!node) break;
            node_append(stack[depth - 1], node);
            while (*p && *p != '>') {
                char name[64];
                char value[1024];
                int name_pos = 0;
                int value_pos = 0;
                while (*p && isspace((unsigned char)*p)) p++;
                if (*p == '/') {
                    self_closing = 1;
                    p++;
                    continue;
                }
                if (*p == '>' || *p == 0) break;
                while (*p && !isspace((unsigned char)*p) && *p != '=' &&
                       *p != '>' && *p != '/' && name_pos < 63)
                    name[name_pos++] = (char)tolower((unsigned char)*p++);
                name[name_pos] = 0;
                while (*p && isspace((unsigned char)*p)) p++;
                value[0] = 0;
                if (*p == '=') {
                    p++;
                    while (*p && isspace((unsigned char)*p)) p++;
                    if (*p == '"' || *p == '\'') {
                        char quote = *p++;
                        while (*p && *p != quote && value_pos < 1023)
                            value[value_pos++] = *p++;
                        if (*p) p++;
                    } else {
                        while (*p && !isspace((unsigned char)*p) && *p != '>' &&
                               value_pos < 1023)
                            value[value_pos++] = *p++;
                    }
                    value[value_pos] = 0;
                }
                if (name[0]) set_attr(node, name, value);
            }
            if (*p == '>') p++;
            if (strcmp(tag, "script") == 0 || strcmp(tag, "style") == 0 ||
                strcmp(tag, "title") == 0 || strcmp(tag, "textarea") == 0) {
                const char *end = find_raw_end(p, tag);
                node->text = xstrndup(p, (size_t)(end - p));
                if (strcmp(tag, "textarea") == 0 && node->text) {
                    free(node->value);
                    node->value = xstrdup(node->text);
                }
                if (node->text && strcmp(tag, "script") != 0 &&
                    strcmp(tag, "style") != 0)
                    decode_entities(node->text);
                p = end;
                if (*p) {
                    const char *close = strchr(p, '>');
                    p = close ? close + 1 : p + strlen(p);
                }
                continue;
            }
            if (!self_closing && !is_void_tag(tag) && depth < 256)
                stack[depth++] = node;
        }
    }
    free(buffer);
}

static struct node *find_tag(struct node *node, const char *tag) {
    if (!node) return NULL;
    if (strcmp(node->tag, tag) == 0) return node;
    for (struct node *child = node->first_child; child; child = child->next) {
        struct node *found = find_tag(child, tag);
        if (found) return found;
    }
    return NULL;
}

static void collect_text(struct node *node, char *out, size_t cap, size_t *pos) {
    if (!node || *pos + 1 >= cap) return;
    if (strcmp(node->tag, "#text") == 0 && node->text) {
        size_t length = strlen(node->text);
        if (*pos + length >= cap) length = cap - *pos - 1;
        memcpy(out + *pos, node->text, length);
        *pos += length;
        out[*pos] = 0;
        return;
    }
    if (node->text && (strcmp(node->tag, "title") == 0 ||
                       strcmp(node->tag, "textarea") == 0 ||
                       strcmp(node->tag, "option") == 0 ||
                       strcmp(node->tag, "button") == 0)) {
        size_t length = strlen(node->text);
        if (*pos + length >= cap) length = cap - *pos - 1;
        memcpy(out + *pos, node->text, length);
        *pos += length;
        out[*pos] = 0;
    }
    for (struct node *child = node->first_child; child; child = child->next)
        collect_text(child, out, cap, pos);
}

static char *node_text_content(struct node *node) {
    char *out = malloc(8192);
    size_t pos = 0;
    if (!out) return xstrdup("");
    out[0] = 0;
    collect_text(node, out, 8192, &pos);
    return out;
}

static int parse_color(const char *value, gui_color_t *out) {
    static const struct { const char *name; gui_color_t color; } names[] = {
        { "black", GUI_RGB(0, 0, 0) }, { "white", GUI_RGB(255, 255, 255) },
        { "red", GUI_RGB(220, 38, 38) }, { "green", GUI_RGB(22, 163, 74) },
        { "blue", GUI_RGB(37, 99, 235) }, { "yellow", GUI_RGB(250, 204, 21) },
        { "orange", GUI_RGB(234, 88, 12) }, { "purple", GUI_RGB(147, 51, 234) },
        { "pink", GUI_RGB(236, 72, 153) }, { "gray", GUI_RGB(107, 114, 128) },
        { "grey", GUI_RGB(107, 114, 128) }, { "silver", GUI_RGB(192, 192, 192) },
        { "navy", GUI_RGB(30, 58, 138) }, { "teal", GUI_RGB(13, 148, 136) },
        { "cyan", GUI_RGB(6, 182, 212) }, { "magenta", GUI_RGB(217, 70, 239) },
        { "brown", GUI_RGB(146, 64, 14) }, { "lime", GUI_RGB(132, 204, 22) },
        { "maroon", GUI_RGB(127, 29, 29) }, { "olive", GUI_RGB(101, 163, 13) },
        { "aqua", GUI_RGB(34, 211, 238) }, { "fuchsia", GUI_RGB(232, 121, 249) },
        { NULL, 0 }
    };
    char *trimmed = trim_dup(value);
    int ok = 0;
    if (!trimmed) return 0;
    if (trimmed[0] == '#') {
        unsigned long number = strtoul(trimmed + 1, NULL, 16);
        size_t length = strlen(trimmed + 1);
        if (length == 3) {
            int r = (int)((number >> 8) & 15);
            int g = (int)((number >> 4) & 15);
            int b = (int)(number & 15);
            *out = GUI_RGB(r * 17, g * 17, b * 17);
            ok = 1;
        } else if (length == 6) {
            *out = GUI_RGB((int)(number >> 16) & 255,
                           (int)(number >> 8) & 255, (int)number & 255);
            ok = 1;
        }
    } else if (starts_with_ci(trimmed, "rgb")) {
        int r = 0, g = 0, b = 0;
        const char *p = strchr(trimmed, '(');
        if (p && sscanf(p + 1, "%d,%d,%d", &r, &g, &b) == 3) {
            if (r < 0) r = 0;
            if (r > 255) r = 255;
            if (g < 0) g = 0;
            if (g > 255) g = 255;
            if (b < 0) b = 0;
            if (b > 255) b = 255;
            *out = GUI_RGB(r, g, b);
            ok = 1;
        }
    } else {
        for (int i = 0; names[i].name; i++) {
            if (equal_ci(trimmed, names[i].name)) {
                *out = names[i].color;
                ok = 1;
                break;
            }
        }
    }
    free(trimmed);
    return ok;
}

static int parse_px(const char *value, int fallback) {
    char *end = NULL;
    double number = strtod(value, &end);
    if (end == value) return fallback;
    if (end && strstr(end, "em")) number *= 16;
    if (end && strstr(end, "rem")) number *= 16;
    if (end && strchr(end, '%')) return fallback;
    if (number < -2000) number = -2000;
    if (number > 4000) number = 4000;
    return (int)(number + (number >= 0 ? 0.5 : -0.5));
}

static void apply_declarations(struct style *style, const char *text) {
    char *copy = xstrdup(text ? text : "");
    char *save = NULL;
    char *decl;
    if (!copy) return;
    for (decl = strtok_r(copy, ";", &save); decl;
         decl = strtok_r(NULL, ";", &save)) {
        char *colon = strchr(decl, ':');
        char *name;
        char *value;
        gui_color_t color;
        if (!colon) continue;
        *colon = 0;
        name = trim_dup(decl);
        value = trim_dup(colon + 1);
        if (!name || !value) {
            free(name);
            free(value);
            continue;
        }
        for (char *p = name; *p; p++) *p = (char)tolower((unsigned char)*p);
        if (strcmp(name, "color") == 0) {
            if (parse_color(value, &color)) style->color = color;
        } else if (strcmp(name, "background-color") == 0 ||
                   strcmp(name, "background") == 0) {
            if (equal_ci(value, "transparent") || equal_ci(value, "none")) {
                style->has_background = 0;
            } else if (parse_color(value, &color)) {
                style->background = color;
                style->has_background = 1;
            }
        } else if (strcmp(name, "font-size") == 0) {
            int px = parse_px(value, 16);
            if (strstr(value, "em") && !strstr(value, "rem"))
                px = style->font_scale * 16 * parse_px(value, 1);
            style->font_scale = px >= 40 ? 3 : px >= 24 ? 2 : 1;
            if (equal_ci(value, "small") || equal_ci(value, "x-small"))
                style->font_scale = 1;
            if (equal_ci(value, "large") || equal_ci(value, "x-large"))
                style->font_scale = 2;
            if (equal_ci(value, "xx-large")) style->font_scale = 3;
        } else if (strcmp(name, "font-weight") == 0) {
            style->bold = equal_ci(value, "bold") || equal_ci(value, "bolder") ||
                          atoi(value) >= 600;
        } else if (strcmp(name, "font-style") == 0) {
            style->italic = equal_ci(value, "italic") || equal_ci(value, "oblique");
        } else if (strcmp(name, "text-decoration") == 0) {
            style->underline = strstr(value, "underline") != NULL;
        } else if (strcmp(name, "text-align") == 0) {
            style->align = equal_ci(value, "center") ? 1 :
                           equal_ci(value, "right") ? 2 : 0;
        } else if (strcmp(name, "display") == 0) {
            if (equal_ci(value, "none")) style->display = DISP_NONE;
            else if (equal_ci(value, "block") || equal_ci(value, "flex") ||
                     equal_ci(value, "grid") || equal_ci(value, "table"))
                style->display = DISP_BLOCK;
            else if (equal_ci(value, "inline-block"))
                style->display = DISP_INLINE_BLOCK;
            else style->display = DISP_INLINE;
        } else if (strcmp(name, "width") == 0) {
            style->width = parse_px(value, 0);
        } else if (strcmp(name, "line-height") == 0) {
            int px = parse_px(value, 0);
            if (px > 0) style->line_height = px;
        } else if (strcmp(name, "margin") == 0 || strcmp(name, "padding") == 0) {
            int *target = strcmp(name, "margin") == 0 ? style->margin : style->padding;
            int values[4] = { 0, 0, 0, 0 };
            int count = 0;
            char *value_copy = xstrdup(value);
            char *value_save = NULL;
            char *token;
            for (token = strtok_r(value_copy, " \t", &value_save);
                 token && count < 4;
                 token = strtok_r(NULL, " \t", &value_save))
                values[count++] = parse_px(token, 0);
            if (count == 1) {
                target[0] = target[1] = target[2] = target[3] = values[0];
            } else if (count == 2) {
                target[0] = target[2] = values[0];
                target[1] = target[3] = values[1];
            } else if (count >= 3) {
                target[0] = values[0];
                target[1] = values[1];
                target[2] = values[2];
                target[3] = count > 3 ? values[3] : values[1];
            }
            free(value_copy);
        } else if (strncmp(name, "margin-", 7) == 0 ||
                   strncmp(name, "padding-", 8) == 0) {
            int *target = strncmp(name, "margin-", 7) == 0 ? style->margin : style->padding;
            const char *side = strchr(name, '-') + 1;
            int index = strcmp(side, "top") == 0 ? 0 :
                        strcmp(side, "right") == 0 ? 1 :
                        strcmp(side, "bottom") == 0 ? 2 : 3;
            target[index] = parse_px(value, 0);
        } else if (strcmp(name, "border") == 0 ||
                   strcmp(name, "border-width") == 0) {
            style->border_width = parse_px(value, 1);
            if (strstr(value, "none")) style->border_width = 0;
            {
                char *hash = strchr(value, '#');
                if (hash && parse_color(hash, &color))
                    style->border_color = color;
            }
        } else if (strcmp(name, "border-color") == 0) {
            if (parse_color(value, &color)) style->border_color = color;
        }
        free(name);
        free(value);
    }
    free(copy);
}

static void parse_css(struct web_doc *doc, const char *css) {
    const char *p = css;
    while (*p && doc->rule_count < MAX_RULES) {
        const char *open;
        const char *close;
        char *selectors;
        char *save = NULL;
        char *selector;
        while (*p && isspace((unsigned char)*p)) p++;
        if (strncmp(p, "/*", 2) == 0) {
            const char *end = strstr(p + 2, "*/");
            p = end ? end + 2 : p + strlen(p);
            continue;
        }
        if (*p == '@') {
            const char *semi = strchr(p, ';');
            const char *brace = strchr(p, '{');
            if (brace && (!semi || brace < semi)) {
                int depth = 0;
                p = brace;
                while (*p) {
                    if (*p == '{') depth++;
                    if (*p == '}') {
                        depth--;
                        if (depth == 0) {
                            p++;
                            break;
                        }
                    }
                    p++;
                }
            } else {
                p = semi ? semi + 1 : p + strlen(p);
            }
            continue;
        }
        open = strchr(p, '{');
        if (!open) break;
        close = strchr(open, '}');
        if (!close) break;
        selectors = xstrndup(p, (size_t)(open - p));
        for (selector = strtok_r(selectors, ",", &save); selector;
             selector = strtok_r(NULL, ",", &save)) {
            char *trimmed = trim_dup(selector);
            struct css_rule *rule;
            if (!trimmed || trimmed[0] == 0 || doc->rule_count >= MAX_RULES) {
                free(trimmed);
                continue;
            }
            rule = &doc->rules[doc->rule_count];
            snprintf(rule->selector, sizeof(rule->selector), "%s", trimmed);
            rule->declarations = xstrndup(open + 1, (size_t)(close - open - 1));
            rule->specificity = (strchr(trimmed, '#') ? 100 : 0) +
                                (strchr(trimmed, '.') ? 10 : 0) +
                                (isalpha((unsigned char)trimmed[0]) ? 1 : 0);
            rule->order = doc->rule_count;
            doc->rule_count++;
            free(trimmed);
        }
        free(selectors);
        p = close + 1;
    }
}

static int class_matches(const char *class_name, const char *wanted) {
    size_t length;
    if (!class_name) return 0;
    length = strlen(wanted);
    for (const char *p = class_name; *p; p++) {
        if ((p == class_name || isspace((unsigned char)p[-1])) &&
            strncmp(p, wanted, length) == 0 &&
            (p[length] == 0 || isspace((unsigned char)p[length])))
            return 1;
    }
    return 0;
}

static int compound_matches(struct node *node, const char *compound) {
    char buffer[128];
    char *p;
    char *tag_end;
    snprintf(buffer, sizeof(buffer), "%s", compound);
    p = strchr(buffer, ':');
    if (p) *p = 0;
    if (buffer[0] == 0 || strcmp(buffer, "*") == 0) return 1;
    p = buffer;
    tag_end = p;
    while (*tag_end && *tag_end != '.' && *tag_end != '#' && *tag_end != '[')
        tag_end++;
    if (tag_end > p) {
        char saved = *tag_end;
        *tag_end = 0;
        if (!equal_ci(node->tag, p)) return 0;
        *tag_end = saved;
        p = tag_end;
    }
    while (*p) {
        if (*p == '.') {
            char *end = p + 1;
            char saved;
            while (*end && *end != '.' && *end != '#' && *end != '[') end++;
            saved = *end;
            *end = 0;
            if (!class_matches(node->class_name, p + 1)) return 0;
            *end = saved;
            p = end;
        } else if (*p == '#') {
            char *end = p + 1;
            char saved;
            while (*end && *end != '.' && *end != '#' && *end != '[') end++;
            saved = *end;
            *end = 0;
            if (!node->id || strcmp(node->id, p + 1) != 0) return 0;
            *end = saved;
            p = end;
        } else if (*p == '[') {
            char *close = strchr(p, ']');
            char *equals;
            const char *actual = NULL;
            if (!close) return 0;
            *close = 0;
            equals = strchr(p, '=');
            if (equals) {
                char *wanted = equals + 1;
                size_t length = strlen(wanted);
                *equals = 0;
                if (length >= 2 && (wanted[0] == '"' || wanted[0] == '\'') &&
                    wanted[length - 1] == wanted[0]) {
                    wanted[length - 1] = 0;
                    wanted++;
                }
                if (strcmp(p + 1, "type") == 0) actual = node->type;
                else if (strcmp(p + 1, "name") == 0) actual = node->name;
                else if (strcmp(p + 1, "id") == 0) actual = node->id;
                else if (strcmp(p + 1, "class") == 0) actual = node->class_name;
                else if (strcmp(p + 1, "href") == 0) actual = node->href;
                if (!actual || strcmp(actual, wanted) != 0) return 0;
            }
            p = close + 1;
        } else {
            return 0;
        }
    }
    return 1;
}

static int selector_matches(struct node *node, const char *selector) {
    char buffer[256];
    char *last_space;
    snprintf(buffer, sizeof(buffer), "%s", selector);
    last_space = strrchr(buffer, ' ');
    if (!last_space) return compound_matches(node, buffer);
    *last_space = 0;
    if (!compound_matches(node, last_space + 1)) return 0;
    for (struct node *ancestor = node->parent; ancestor;
         ancestor = ancestor->parent)
        if (selector_matches(ancestor, buffer)) return 1;
    return 0;
}

static int is_block_tag(const char *tag) {
    static const char *tags[] = {
        "html", "body", "div", "p", "h1", "h2", "h3", "h4", "h5", "h6",
        "ul", "ol", "li", "table", "thead", "tbody", "tr", "blockquote",
        "pre", "form", "section", "article", "header", "footer", "nav",
        "main", "aside", "figure", "figcaption", "fieldset", "address",
        "details", "summary", "dl", "dt", "dd", "hr", NULL
    };
    for (int i = 0; tags[i]; i++)
        if (strcmp(tag, tags[i]) == 0) return 1;
    return 0;
}

static void default_style(struct web_doc *doc, struct node *node,
                          struct style *parent) {
    struct style *style = &node->style;
    memset(style, 0, sizeof(*style));
    style->color = parent ? parent->color :
                   doc->dark_theme ? GUI_RGB(226, 232, 240) : GUI_RGB(17, 24, 39);
    style->font_scale = parent ? parent->font_scale : 1;
    style->bold = parent ? parent->bold : 0;
    style->italic = parent ? parent->italic : 0;
    style->align = parent ? parent->align : 0;
    style->display = is_block_tag(node->tag) ? DISP_BLOCK : DISP_INLINE;
    style->border_color = doc->dark_theme ? GUI_RGB(71, 85, 105) :
                                            GUI_RGB(148, 163, 184);
    if (strcmp(node->tag, "body") == 0) {
        style->margin[0] = style->margin[2] = 12;
        style->margin[1] = style->margin[3] = 16;
        style->background = doc->dark_theme ? GUI_RGB(15, 23, 42) :
                                              GUI_RGB(255, 255, 255);
        style->has_background = 1;
    }
    if (strcmp(node->tag, "h1") == 0) { style->font_scale = 3; style->bold = 1; style->margin[0] = 14; style->margin[2] = 10; }
    if (strcmp(node->tag, "h2") == 0) { style->font_scale = 2; style->bold = 1; style->margin[0] = 12; style->margin[2] = 8; }
    if (strcmp(node->tag, "h3") == 0) { style->font_scale = 2; style->bold = 1; style->margin[0] = 10; style->margin[2] = 6; }
    if (strcmp(node->tag, "h4") == 0 || strcmp(node->tag, "h5") == 0 ||
        strcmp(node->tag, "h6") == 0) { style->bold = 1; style->margin[0] = 8; style->margin[2] = 4; }
    if (strcmp(node->tag, "p") == 0) { style->margin[0] = 6; style->margin[2] = 10; }
    if (strcmp(node->tag, "ul") == 0 || strcmp(node->tag, "ol") == 0) {
        style->margin[0] = 6;
        style->margin[2] = 10;
        style->padding[3] = 28;
    }
    if (strcmp(node->tag, "li") == 0) style->margin[2] = 4;
    if (strcmp(node->tag, "blockquote") == 0) {
        style->margin[1] = style->margin[3] = 32;
        style->margin[0] = style->margin[2] = 10;
        style->italic = 1;
    }
    if (strcmp(node->tag, "pre") == 0) {
        style->margin[0] = style->margin[2] = 10;
        style->padding[0] = style->padding[1] = style->padding[2] = style->padding[3] = 10;
        style->background = doc->dark_theme ? GUI_RGB(30, 41, 59) :
                                              GUI_RGB(241, 245, 249);
        style->has_background = 1;
    }
    if (strcmp(node->tag, "code") == 0) {
        style->background = doc->dark_theme ? GUI_RGB(30, 41, 59) :
                                              GUI_RGB(241, 245, 249);
        style->has_background = 1;
    }
    if (strcmp(node->tag, "a") == 0) {
        style->color = doc->dark_theme ? GUI_RGB(96, 165, 250) :
                                         GUI_RGB(29, 78, 216);
        style->underline = 1;
    }
    if (strcmp(node->tag, "b") == 0 || strcmp(node->tag, "strong") == 0 ||
        strcmp(node->tag, "th") == 0)
        style->bold = 1;
    if (strcmp(node->tag, "i") == 0 || strcmp(node->tag, "em") == 0)
        style->italic = 1;
    if (strcmp(node->tag, "head") == 0 || strcmp(node->tag, "title") == 0 ||
        strcmp(node->tag, "meta") == 0 || strcmp(node->tag, "link") == 0 ||
        strcmp(node->tag, "script") == 0 || strcmp(node->tag, "style") == 0 ||
        strcmp(node->tag, "noscript") == 0)
        style->display = DISP_NONE;
    if (strcmp(node->tag, "img") == 0 || strcmp(node->tag, "input") == 0 ||
        strcmp(node->tag, "button") == 0 || strcmp(node->tag, "select") == 0 ||
        strcmp(node->tag, "textarea") == 0)
        style->display = DISP_INLINE_BLOCK;
    if (strcmp(node->tag, "input") == 0 && node->type &&
        equal_ci(node->type, "hidden"))
        style->display = DISP_NONE;
    if (strcmp(node->tag, "legend") == 0) style->bold = 1;
    if (strcmp(node->tag, "td") == 0 || strcmp(node->tag, "th") == 0) {
        style->padding[0] = style->padding[2] = 6;
        style->padding[1] = style->padding[3] = 10;
        style->border_width = 1;
    }
    if (strcmp(node->tag, "hr") == 0) {
        style->margin[0] = style->margin[2] = 12;
        style->border_width = 1;
    }
}

static void compute_styles(struct web_doc *doc, struct node *node,
                           struct style *parent) {
    int order[MAX_RULES];
    int count = 0;
    default_style(doc, node, parent);
    for (int i = 0; i < doc->rule_count; i++)
        if (selector_matches(node, doc->rules[i].selector)) order[count++] = i;
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            struct css_rule *a = &doc->rules[order[i]];
            struct css_rule *b = &doc->rules[order[j]];
            if (b->specificity < a->specificity ||
                (b->specificity == a->specificity && b->order < a->order)) {
                int swap = order[i];
                order[i] = order[j];
                order[j] = swap;
            }
        }
    }
    for (int i = 0; i < count; i++)
        apply_declarations(&node->style, doc->rules[order[i]].declarations);
    if (node->style_attr) apply_declarations(&node->style, node->style_attr);
    for (struct node *child = node->first_child; child; child = child->next)
        compute_styles(doc, child, &node->style);
}

static void add_item(struct web_doc *doc, int kind, int x, int y,
                     int width, int height, struct node *node,
                     const char *text) {
    struct paint_item *item;
    if (doc->item_count >= doc->item_capacity) {
        int capacity = doc->item_capacity ? doc->item_capacity * 2 : 512;
        struct paint_item *items = realloc(doc->items,
                                           (size_t)capacity * sizeof(*items));
        if (!items) return;
        doc->items = items;
        doc->item_capacity = capacity;
    }
    item = &doc->items[doc->item_count++];
    memset(item, 0, sizeof(*item));
    item->kind = kind;
    item->x = x;
    item->y = y;
    item->width = width;
    item->height = height;
    item->node = node;
    item->text = text ? xstrdup(text) : NULL;
    if (node) {
        item->color = node->style.color;
        item->background = node->style.background;
        item->has_background = node->style.has_background;
        item->scale = node->style.font_scale;
        item->bold = node->style.bold;
        item->underline = node->style.underline;
    }
}

enum {
    ITEM_RECT = 1,
    ITEM_TEXT = 2,
    ITEM_IMAGE = 3,
    ITEM_CONTROL = 4,
    ITEM_LINE = 5
};

static int line_height_for(struct style *style) {
    int height = 16 * style->font_scale + 6;
    if (style->line_height > height) height = style->line_height;
    return height;
}

static void ensure_image(struct web_doc *doc, struct node *node, int max_width) {
    char *url;
    struct web_fetch_result result;
    int width = 0;
    int height = 0;
    int channels = 0;
    int target_width;
    int target_height;
    if (node->image_tried) return;
    node->image_tried = 1;
    if (!node->src || !doc->host || !doc->host->fetch) return;
    url = web_resolve_url(doc->base_url, node->src);
    if (!url) return;
    memset(&result, 0, sizeof(result));
    if (doc->host->fetch(doc->host->userdata, url, "GET", NULL, &result) != 0) {
        free(url);
        free(result.data);
        return;
    }
    free(url);
    node->image = stbi_load_from_memory(result.data, (int)result.length,
                                        &width, &height, &channels, 4);
    free(result.data);
    if (!node->image || width <= 0 || height <= 0) return;
    node->image_width = width;
    node->image_height = height;
    target_width = node->attr_width > 0 ? node->attr_width : width;
    target_height = node->attr_height > 0 ? node->attr_height :
                    (int)((long long)height * target_width / width);
    if (target_width > max_width && max_width > 0) {
        target_height = (int)((long long)target_height * max_width / target_width);
        target_width = max_width;
    }
    if (target_width < 1) target_width = 1;
    if (target_height < 1) target_height = 1;
    if (target_width != width || target_height != height) {
        uint8_t *scaled = malloc((size_t)target_width * target_height * 4);
        if (scaled) {
            for (int y = 0; y < target_height; y++) {
                int source_y = y * height / target_height;
                for (int x = 0; x < target_width; x++) {
                    int source_x = x * width / target_width;
                    memcpy(scaled + ((size_t)y * target_width + x) * 4,
                           node->image + ((size_t)source_y * width + source_x) * 4,
                           4);
                }
            }
            stbi_image_free(node->image);
            node->image = scaled;
            node->image_width = target_width;
            node->image_height = target_height;
        }
    }
}

struct inline_box {
    struct node *node;
    char *text;
    int width;
    int height;
    int kind;
    int space_before;
};

struct line_builder {
    struct web_doc *doc;
    int x;
    int y;
    int width;
    int cursor_x;
    int line_height;
    int align;
    struct inline_box boxes[256];
    int count;
    int pending_space;
};

static void flush_line(struct line_builder *line) {
    int total = 0;
    int start_x;
    if (line->count == 0) return;
    for (int i = 0; i < line->count; i++) {
        if (i > 0 && line->boxes[i].space_before)
            total += 8 * line->boxes[i].node->style.font_scale;
        total += line->boxes[i].width;
    }
    start_x = line->x;
    if (line->align == 1 && total < line->width)
        start_x += (line->width - total) / 2;
    if (line->align == 2 && total < line->width)
        start_x += line->width - total;
    line->cursor_x = start_x;
    for (int i = 0; i < line->count; i++) {
        struct inline_box *box = &line->boxes[i];
        int item_y = line->y + line->line_height - box->height;
        if (i > 0 && box->space_before)
            line->cursor_x += 8 * box->node->style.font_scale;
        box->node->x = line->cursor_x;
        box->node->y = item_y;
        if (box->kind == ITEM_TEXT) {
            if (box->node->style.has_background)
                add_item(line->doc, ITEM_RECT, line->cursor_x, item_y,
                         box->width, box->height, box->node, NULL);
            else if (box->node->parent &&
                     box->node->parent->style.has_background &&
                     box->node->parent->style.display != DISP_BLOCK)
                add_item(line->doc, ITEM_RECT, line->cursor_x - 3, item_y,
                         box->width + 6, box->height,
                         box->node->parent, NULL);
            add_item(line->doc, ITEM_TEXT, line->cursor_x, item_y,
                     box->width, box->height, box->node, box->text);
        } else {
            add_item(line->doc, box->kind, line->cursor_x, item_y,
                     box->width, box->height, box->node, box->text);
        }
        line->cursor_x += box->width;
        free(box->text);
    }
    line->y += line->line_height;
    line->pending_space = 0;
    line->count = 0;
    line->line_height = 0;
    line->cursor_x = line->x;
}

static void line_add(struct line_builder *line, struct node *node,
                     const char *text, int width, int height, int kind,
                     int space_before) {
    int space_width;
    if (line->pending_space && line->count > 0) space_before = 1;
    line->pending_space = 0;
    space_width = space_before && line->count > 0 ?
                      8 * node->style.font_scale : 0;
    int used = 0;
    if (width > line->width) width = line->width;
    for (int i = 0; i < line->count; i++) {
        if (i > 0 && line->boxes[i].space_before)
            used += 8 * line->boxes[i].node->style.font_scale;
        used += line->boxes[i].width;
    }
    if (line->count > 0 && used + space_width + width > line->width)
        flush_line(line);
    if (line->count >= 256) flush_line(line);
    line->boxes[line->count].node = node;
    line->boxes[line->count].text = text ? xstrdup(text) : NULL;
    line->boxes[line->count].width = width;
    line->boxes[line->count].height = height;
    line->boxes[line->count].kind = kind;
    line->boxes[line->count].space_before = space_before;
    line->count++;
    if (height > line->line_height) line->line_height = height;
}

static int control_size(struct web_doc *doc, struct node *node, int max_width,
                        int *width, int *height) {
    const char *type = node->type ? node->type : "text";
    if (strcmp(node->tag, "img") == 0) {
        ensure_image(doc, node, max_width);
        if (node->image) {
            *width = node->image_width;
            *height = node->image_height;
        } else {
            *width = node->attr_width > 0 ? node->attr_width : 160;
            *height = node->attr_height > 0 ? node->attr_height : 90;
            if (*width > max_width) *width = max_width;
        }
        node->width = *width;
        node->height = *height;
        return ITEM_IMAGE;
    }
    if (strcmp(node->tag, "input") == 0 &&
        (equal_ci(type, "checkbox") || equal_ci(type, "radio"))) {
        *width = 20;
        *height = 20;
    } else if (strcmp(node->tag, "textarea") == 0) {
        *width = 340;
        *height = 96;
    } else if (strcmp(node->tag, "select") == 0) {
        *width = 220;
        *height = 32;
    } else if (strcmp(node->tag, "button") == 0 ||
               (strcmp(node->tag, "input") == 0 &&
                (equal_ci(type, "submit") || equal_ci(type, "button")))) {
        char *label = node->value ? xstrdup(node->value) : node_text_content(node);
        *width = text_pixel_width(label ? label : "Button", 1) + 36;
        if (*width < 96) *width = 96;
        *height = 34;
        free(label);
    } else {
        *width = 240;
        *height = 32;
    }
    if (*width > max_width) *width = max_width;
    node->width = *width;
    node->height = *height;
    return ITEM_CONTROL;
}

static void layout_inline_node(struct web_doc *doc, struct node *node,
                               struct line_builder *line) {
    if (node->style.display == DISP_NONE) return;
    if (strcmp(node->tag, "br") == 0) {
        if (line->count == 0) line->line_height = 22;
        flush_line(line);
        return;
    }
    if (strcmp(node->tag, "#text") == 0) {
        char *copy = xstrdup(node->text ? node->text : "");
        char *p = copy;
        int first = 1;
        size_t copy_length;
        if (!copy) return;
        copy_length = strlen(copy);
        while (*p) {
            int space_before = 0;
            char *start;
            char saved;
            int width;
            while (*p && isspace((unsigned char)*p)) {
                space_before = 1;
                p++;
            }
            if (!*p) break;
            start = p;
            while (*p && !isspace((unsigned char)*p)) p++;
            saved = *p;
            *p = 0;
            width = text_pixel_width(start, node->style.font_scale);
            if (width > line->width) {
                int chars = line->width / (8 * node->style.font_scale);
                if (chars < 1) chars = 1;
                while ((int)strlen(start) > chars) {
                    char chunk_saved = start[chars];
                    start[chars] = 0;
                    line_add(line, node, start,
                             text_pixel_width(start, node->style.font_scale),
                             line_height_for(&node->style), ITEM_TEXT,
                             space_before && first);
                    start[chars] = chunk_saved;
                    start += chars;
                    space_before = 0;
                    first = 0;
                }
                width = text_pixel_width(start, node->style.font_scale);
            }
            line_add(line, node, start, width,
                     line_height_for(&node->style), ITEM_TEXT,
                     space_before);
            first = 0;
            if (saved) *p = saved;
        }
        if (copy_length > 0 &&
            isspace((unsigned char)copy[copy_length - 1]))
            line->pending_space = 1;
        free(copy);
        return;
    }
    if (strcmp(node->tag, "img") == 0 || strcmp(node->tag, "input") == 0 ||
        strcmp(node->tag, "button") == 0 || strcmp(node->tag, "select") == 0 ||
        strcmp(node->tag, "textarea") == 0) {
        int width = 0;
        int height = 0;
        int kind = control_size(doc, node, line->width, &width, &height);
        line_add(line, node, NULL, width, height, kind, 1);
        return;
    }
    for (struct node *child = node->first_child; child; child = child->next)
        layout_inline_node(doc, child, line);
}

static int layout_block(struct web_doc *doc, struct node *node,
                        int x, int y, int width);

static int layout_children(struct web_doc *doc, struct node *node,
                           int x, int y, int width) {
    struct line_builder line;
    int cursor_y = y;
    int list_index = 1;
    memset(&line, 0, sizeof(line));
    line.doc = doc;
    line.x = x;
    line.y = y;
    line.width = width;
    line.cursor_x = x;
    line.align = node->style.align;
    for (struct node *child = node->first_child; child; child = child->next) {
        if (child->style.display == DISP_NONE) continue;
        if (strcmp(child->tag, "table") == 0) {
            flush_line(&line);
            cursor_y = line.y;
            cursor_y += layout_block(doc, child, x, cursor_y, width);
            line.y = cursor_y;
            continue;
        }
        if (child->style.display == DISP_BLOCK) {
            int child_width = width;
            int child_x = x;
            flush_line(&line);
            cursor_y = line.y;
            if (child->style.width > 0 && child->style.width < width) {
                child_width = child->style.width;
                if (child->style.margin[3] > 0 && child->style.margin[1] > 0)
                    child_x = x + (width - child_width) / 2;
            }
            if (strcmp(child->tag, "li") == 0) {
                char marker[16];
                if (node && strcmp(node->tag, "ol") == 0)
                    snprintf(marker, sizeof(marker), "%d.", list_index++);
                else
                    snprintf(marker, sizeof(marker), "-");
                add_item(doc, ITEM_TEXT, x - 24,
                         cursor_y + child->style.margin[0], 20, 22,
                         child, marker);
            }
            cursor_y += layout_block(doc, child, child_x, cursor_y, child_width);
            line.y = cursor_y;
        } else {
            layout_inline_node(doc, child, &line);
        }
    }
    flush_line(&line);
    return line.y - y;
}

static int layout_table(struct web_doc *doc, struct node *node,
                        int x, int y, int width) {
    int cursor_y = y;
    struct node *rows[128];
    int row_count = 0;
    for (struct node *child = node->first_child; child && row_count < 128;
         child = child->next) {
        if (strcmp(child->tag, "tr") == 0) rows[row_count++] = child;
        else if (strcmp(child->tag, "thead") == 0 ||
                 strcmp(child->tag, "tbody") == 0 ||
                 strcmp(child->tag, "tfoot") == 0) {
            for (struct node *row = child->first_child;
                 row && row_count < 128; row = row->next)
                if (strcmp(row->tag, "tr") == 0) rows[row_count++] = row;
        }
    }
    for (int r = 0; r < row_count; r++) {
        struct node *cells[32];
        int cell_count = 0;
        int row_height = 0;
        int cell_width;
        for (struct node *cell = rows[r]->first_child;
             cell && cell_count < 32; cell = cell->next)
            if (strcmp(cell->tag, "td") == 0 || strcmp(cell->tag, "th") == 0)
                cells[cell_count++] = cell;
        if (cell_count == 0) continue;
        cell_width = width / cell_count;
        for (int c = 0; c < cell_count; c++) {
            int height = layout_block(doc, cells[c], x + c * cell_width,
                                      cursor_y, cell_width);
            if (height > row_height) row_height = height;
        }
        cursor_y += row_height;
    }
    return cursor_y - y;
}

static int layout_block(struct web_doc *doc, struct node *node,
                        int x, int y, int width) {
    int margin_top = node->style.margin[0];
    int margin_bottom = node->style.margin[2];
    int content_x;
    int content_y;
    int content_width;
    int content_height;
    int total_height;
    int item_start = doc->item_count;
    if (node->style.display == DISP_NONE) {
        node->x = x;
        node->y = y;
        node->width = 0;
        node->height = 0;
        return 0;
    }
    x += node->style.margin[3];
    width -= node->style.margin[3] + node->style.margin[1];
    if (width < 40) width = 40;
    y += margin_top;
    content_x = x + node->style.padding[3] + node->style.border_width;
    content_y = y + node->style.padding[0] + node->style.border_width;
    content_width = width - node->style.padding[3] - node->style.padding[1] -
                    node->style.border_width * 2;
    if (content_width < 20) content_width = 20;
    node->x = x;
    node->y = y;
    node->width = width;
    if (strcmp(node->tag, "hr") == 0) {
        add_item(doc, ITEM_LINE, x, y + 6, width, 2, node, NULL);
        node->height = 14;
        return margin_top + 14 + margin_bottom;
    }
    if (strcmp(node->tag, "pre") == 0) {
        char *text = node_text_content(node);
        char *save = NULL;
        char *line_text;
        int cursor_y = content_y;
        for (line_text = strtok_r(text, "\n", &save); line_text;
             line_text = strtok_r(NULL, "\n", &save)) {
            add_item(doc, ITEM_TEXT, content_x, cursor_y,
                     text_pixel_width(line_text, 1), 22, node, line_text);
            cursor_y += 22;
        }
        free(text);
        content_height = cursor_y - content_y;
    } else if (strcmp(node->tag, "table") == 0) {
        content_height = layout_table(doc, node, content_x, content_y,
                                      content_width);
    } else {
        content_height = layout_children(doc, node, content_x, content_y,
                                         content_width);
    }
    total_height = node->style.padding[0] + content_height +
                   node->style.padding[2] + node->style.border_width * 2;
    node->height = total_height;
    if (node->style.has_background || node->style.border_width > 0) {
        struct paint_item background;
        memset(&background, 0, sizeof(background));
        background.kind = ITEM_RECT;
        background.x = x;
        background.y = y;
        background.width = width;
        background.height = total_height;
        background.node = node;
        background.color = node->style.border_color;
        background.background = node->style.background;
        background.has_background = node->style.has_background;
        if (doc->item_count >= doc->item_capacity) {
            int capacity = doc->item_capacity ? doc->item_capacity * 2 : 512;
            struct paint_item *items = realloc(doc->items,
                                               (size_t)capacity * sizeof(*items));
            if (items) {
                doc->items = items;
                doc->item_capacity = capacity;
            }
        }
        if (doc->item_count < doc->item_capacity) {
            memmove(&doc->items[item_start + 1], &doc->items[item_start],
                    (size_t)(doc->item_count - item_start) * sizeof(*doc->items));
            doc->items[item_start] = background;
            doc->item_count++;
        }
    }
    return margin_top + total_height + margin_bottom;
}

static struct node *find_by_id(struct node *node, const char *id);

void web_doc_layout(struct web_doc *doc, int width) {
    if (!doc || !doc->body) return;
    for (int i = 0; i < doc->item_count; i++) free(doc->items[i].text);
    doc->item_count = 0;
    doc->layout_width = width;
    doc->document_height = layout_block(doc, doc->body, 0, 0, width);
    if (doc->document_height < 1) doc->document_height = 1;
}

int web_doc_height(struct web_doc *doc) {
    return doc ? doc->document_height : 0;
}

int web_doc_anchor_y(struct web_doc *doc, const char *id) {
    struct node *node;
    if (!doc || !id || !id[0]) return -1;
    node = find_by_id(doc->root, id);
    return node ? node->y : -1;
}

const char *web_doc_title(struct web_doc *doc) {
    return doc && doc->title ? doc->title : "Untitled";
}

const char *web_doc_url(struct web_doc *doc) {
    return doc && doc->base_url ? doc->base_url : "";
}

static void paint_text_clipped(struct web_doc *doc, gui_t *gui, int window,
                               struct paint_item *item, int origin_x,
                               int origin_y, int clip_x, int clip_y,
                               int clip_width, int clip_height) {
    char buffer[128];
    const char *text = item->text ? item->text : "";
    int x = origin_x + item->x;
    int y = origin_y + item->y;
    size_t length = strlen(text);
    int char_width = 8 * item->scale;
    int skip = 0;
    int max_chars;
    (void)doc;
    if (y + item->height < clip_y || y >= clip_y + clip_height) return;
    if (x < clip_x) {
        skip = (clip_x - x + char_width - 1) / char_width;
        x += skip * char_width;
    }
    if (skip >= (int)length) return;
    text += skip;
    length -= (size_t)skip;
    max_chars = (clip_x + clip_width - x) / char_width;
    if (max_chars <= 0) return;
    if ((int)length > max_chars) length = (size_t)max_chars;
    if (length > 120) length = 120;
    memcpy(buffer, text, length);
    buffer[length] = 0;
    gui_text(gui, window, x, y + 2, item->scale, item->color, buffer);
    if (item->bold)
        gui_text(gui, window, x + 1, y + 2, item->scale, item->color, buffer);
    if (item->underline)
        gui_fill_rect(gui, window, x, y + 16 * item->scale + 3,
                      (int)length * char_width, 1, item->color);
}

static const char *control_label(struct node *node) {
    if (node->value && node->value[0]) return node->value;
    if (strcmp(node->tag, "button") == 0) return "Button";
    if (node->type && equal_ci(node->type, "submit")) return "Submit";
    return "";
}

static void paint_control(struct web_doc *doc, gui_t *gui, int window,
                          struct paint_item *item, int x, int y) {
    struct node *node = item->node;
    int dark = doc->dark_theme;
    gui_color_t field = dark ? GUI_RGB(30, 41, 59) : GUI_RGB(255, 255, 255);
    gui_color_t ink = dark ? GUI_RGB(226, 232, 240) : GUI_RGB(17, 24, 39);
    gui_color_t muted = dark ? GUI_RGB(148, 163, 184) : GUI_RGB(100, 116, 139);
    gui_color_t accent = GUI_RGB(47, 111, 237);
    gui_color_t border = doc->focused == node ? accent :
                         dark ? GUI_RGB(71, 85, 105) : GUI_RGB(148, 163, 184);
    const char *type = node->type ? node->type : "text";
    if (strcmp(node->tag, "input") == 0 &&
        (equal_ci(type, "checkbox") || equal_ci(type, "radio"))) {
        gui_round_rect(gui, window, x + 1, y + 1, 18, 18,
                       equal_ci(type, "radio") ? 9 : 4, field, border);
        if (node->checked) {
            if (equal_ci(type, "radio"))
                gui_circle(gui, window, x + 10, y + 10, 5, 1, accent);
            else
                gui_text(gui, window, x + 5, y + 2, 1, accent, "x");
        }
        return;
    }
    if (strcmp(node->tag, "button") == 0 ||
        (strcmp(node->tag, "input") == 0 &&
         (equal_ci(type, "submit") || equal_ci(type, "button")))) {
        char *label = strcmp(node->tag, "button") == 0 ?
                      node_text_content(node) : xstrdup(control_label(node));
        char *trimmed = trim_dup(label ? label : "Button");
        int text_width = text_pixel_width(trimmed, 1);
        gui_round_rect(gui, window, x, y, item->width, item->height, 8,
                       accent, accent);
        gui_text(gui, window, x + (item->width - text_width) / 2, y + 9, 1,
                 GUI_WHITE, trimmed);
        free(label);
        free(trimmed);
        return;
    }
    gui_round_rect(gui, window, x, y, item->width, item->height, 6,
                   field, border);
    if (strcmp(node->tag, "select") == 0) {
        char *label = NULL;
        for (struct node *child = node->first_child; child; child = child->next) {
            if (strcmp(child->tag, "option") != 0) continue;
            if (!label || child->selected) {
                free(label);
                label = node_text_content(child);
                if (child->selected) break;
            }
        }
        if (label) {
            char *trimmed = trim_dup(label);
            gui_text(gui, window, x + 10, y + 8, 1, ink, trimmed);
            free(trimmed);
            free(label);
        }
        gui_text(gui, window, x + item->width - 24, y + 8, 1, muted, "v");
        return;
    }
    {
        const char *value = node->value ? node->value : "";
        char display[128];
        if (equal_ci(type, "password")) {
            size_t length = strlen(value);
            if (length > 40) length = 40;
            memset(display, '*', length);
            display[length] = 0;
            value = display;
        }
        if (value[0]) {
            char clipped[64];
            size_t length = strlen(value);
            int max_chars = (item->width - 20) / 8;
            if (max_chars < 1) max_chars = 1;
            if (strcmp(node->tag, "textarea") == 0) {
                char *copy = xstrdup(value);
                char *save = NULL;
                char *line_text;
                int line_y = y + 8;
                for (line_text = strtok_r(copy, "\n", &save);
                     line_text && line_y < y + item->height - 18;
                     line_text = strtok_r(NULL, "\n", &save)) {
                    snprintf(clipped, sizeof(clipped), "%.*s",
                             max_chars, line_text);
                    gui_text(gui, window, x + 10, line_y, 1, ink, clipped);
                    line_y += 20;
                }
                free(copy);
            } else {
                const char *shown = value;
                if ((int)length > max_chars) shown += length - max_chars;
                snprintf(clipped, sizeof(clipped), "%s", shown);
                gui_text(gui, window, x + 10, y + 8, 1, ink, clipped);
            }
        } else if (node->placeholder) {
            gui_text(gui, window, x + 10, y + 8, 1, muted, node->placeholder);
        }
        if (doc->focused == node && strcmp(node->tag, "textarea") != 0) {
            int caret_x = x + 12 + text_pixel_width(value, 1);
            if (caret_x > x + item->width - 10) caret_x = x + item->width - 10;
            gui_fill_rect(gui, window, caret_x, y + 7, 2, 18, accent);
        }
    }
}

void web_doc_paint(struct web_doc *doc, gui_t *gui, int window,
                   int x, int y, int width, int height, int scroll_y) {
    gui_color_t page = doc->dark_theme ? GUI_RGB(15, 23, 42) :
                                         GUI_RGB(255, 255, 255);
    gui_fill_rect(gui, window, x, y, width, height, page);
    for (int i = 0; i < doc->item_count; i++) {
        struct paint_item *item = &doc->items[i];
        int item_x = x + item->x;
        int item_y = y + item->y - scroll_y;
        if (item_y + item->height < y || item_y >= y + height) continue;
        if (item_x + item->width < x || item_x >= x + width) continue;
        if (item->kind == ITEM_RECT) {
            int draw_x = item_x < x ? x : item_x;
            int draw_y = item_y < y ? y : item_y;
            int draw_right = item_x + item->width > x + width ?
                             x + width : item_x + item->width;
            int draw_bottom = item_y + item->height > y + height ?
                              y + height : item_y + item->height;
            if (item->has_background)
                gui_fill_rect(gui, window, draw_x, draw_y,
                              draw_right - draw_x, draw_bottom - draw_y,
                              item->background);
            if (item->node && item->node->style.border_width > 0) {
                gui_color_t border = item->node->style.border_color;
                gui_fill_rect(gui, window, draw_x, draw_y,
                              draw_right - draw_x, 1, border);
                gui_fill_rect(gui, window, draw_x, draw_bottom - 1,
                              draw_right - draw_x, 1, border);
                gui_fill_rect(gui, window, draw_x, draw_y, 1,
                              draw_bottom - draw_y, border);
                gui_fill_rect(gui, window, draw_right - 1, draw_y, 1,
                              draw_bottom - draw_y, border);
            }
        } else if (item->kind == ITEM_TEXT) {
            paint_text_clipped(doc, gui, window, item, x, y - scroll_y,
                               x, y, width, height);
        } else if (item->kind == ITEM_LINE) {
            gui_fill_rect(gui, window, item_x, item_y, item->width, 2,
                          doc->dark_theme ? GUI_RGB(71, 85, 105) :
                                            GUI_RGB(203, 213, 225));
        } else if (item->kind == ITEM_IMAGE) {
            if (item->node && item->node->image) {
                gui_draw_image_rgba(gui, window, item_x, item_y,
                                    item->width, item->height,
                                    item->node->image);
            } else {
                gui_round_rect(gui, window, item_x, item_y,
                               item->width, item->height, 6,
                               doc->dark_theme ? GUI_RGB(30, 41, 59) :
                                                 GUI_RGB(241, 245, 249),
                               doc->dark_theme ? GUI_RGB(71, 85, 105) :
                                                 GUI_RGB(148, 163, 184));
                if (item->node && item->node->alt)
                    gui_text(gui, window, item_x + 10, item_y + 10, 1,
                             doc->dark_theme ? GUI_RGB(148, 163, 184) :
                                               GUI_RGB(100, 116, 139),
                             item->node->alt);
            }
        } else if (item->kind == ITEM_CONTROL) {
            paint_control(doc, gui, window, item, item_x, item_y);
        }
    }
}

static int js_interrupt(JSRuntime *runtime, void *opaque) {
    struct web_doc *doc = opaque;
    (void)runtime;
    return doc->js_deadline_ms && now_ms() > doc->js_deadline_ms;
}

static struct node *find_by_id(struct node *node, const char *id) {
    if (!node) return NULL;
    if (node->id && strcmp(node->id, id) == 0) return node;
    for (struct node *child = node->first_child; child; child = child->next) {
        struct node *found = find_by_id(child, id);
        if (found) return found;
    }
    return NULL;
}

static struct node *find_by_selector(struct node *node, const char *selector) {
    if (!node) return NULL;
    if (strcmp(node->tag, "#text") != 0 && selector_matches(node, selector))
        return node;
    for (struct node *child = node->first_child; child; child = child->next) {
        struct node *found = find_by_selector(child, selector);
        if (found) return found;
    }
    return NULL;
}

static JSValue js_element_wrap(JSContext *ctx, struct web_doc *doc,
                               struct node *node) {
    JSValue object;
    if (!node) return JS_NULL;
    if (node->js_object_valid) return JS_DupValue(ctx, node->js_object);
    object = JS_NewObjectClass(ctx, (int)doc->element_class);
    if (JS_IsException(object)) return object;
    JS_SetOpaque(object, node);
    node->js_object = JS_DupValue(ctx, object);
    node->js_object_valid = 1;
    return object;
}

static struct node *js_element_node(JSContext *ctx, JSValue value) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    return JS_GetOpaque2(ctx, value, doc->element_class);
}

static JSValue js_get_text_content(JSContext *ctx, JSValue this_val) {
    struct node *node = js_element_node(ctx, this_val);
    char *text;
    JSValue result;
    if (!node) return JS_UNDEFINED;
    text = node_text_content(node);
    result = JS_NewString(ctx, text ? text : "");
    free(text);
    return result;
}

static void clear_children(struct web_doc *doc, struct node *node) {
    struct node *child = node->first_child;
    while (child) {
        struct node *next = child->next;
        child->next = NULL;
        node_free(doc, child);
        child = next;
    }
    node->first_child = NULL;
    node->last_child = NULL;
}

static JSValue js_set_text_content(JSContext *ctx, JSValue this_val,
                                   JSValue value) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    struct node *node = js_element_node(ctx, this_val);
    const char *text;
    if (!node) return JS_UNDEFINED;
    text = JS_ToCString(ctx, value);
    if (!text) return JS_EXCEPTION;
    clear_children(doc, node);
    free(node->text);
    node->text = NULL;
    add_text_node(doc, node, text, strlen(text));
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue js_set_inner_html(JSContext *ctx, JSValue this_val,
                                   JSValue value) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    struct node *node = js_element_node(ctx, this_val);
    const char *html;
    if (!node) return JS_UNDEFINED;
    html = JS_ToCString(ctx, value);
    if (!html) return JS_EXCEPTION;
    clear_children(doc, node);
    parse_html_into(doc, node, html, strlen(html));
    compute_styles(doc, node, node->parent ? &node->parent->style : NULL);
    JS_FreeCString(ctx, html);
    return JS_UNDEFINED;
}

static JSValue js_get_value(JSContext *ctx, JSValue this_val) {
    struct node *node = js_element_node(ctx, this_val);
    if (!node) return JS_UNDEFINED;
    return JS_NewString(ctx, node->value ? node->value : "");
}

static JSValue js_set_value(JSContext *ctx, JSValue this_val,
                                   JSValue value) {
    struct node *node = js_element_node(ctx, this_val);
    const char *text;
    if (!node) return JS_UNDEFINED;
    text = JS_ToCString(ctx, value);
    if (!text) return JS_EXCEPTION;
    free(node->value);
    node->value = xstrdup(text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue js_get_tag_name(JSContext *ctx, JSValue this_val) {
    struct node *node = js_element_node(ctx, this_val);
    char upper[32];
    size_t i;
    if (!node) return JS_UNDEFINED;
    for (i = 0; node->tag[i] && i < sizeof(upper) - 1; i++)
        upper[i] = (char)toupper((unsigned char)node->tag[i]);
    upper[i] = 0;
    return JS_NewString(ctx, upper);
}

static JSValue js_style_set(JSContext *ctx, JSValue this_val,
                            int argc, JSValue *argv, int magic) {
    struct node *node = js_element_node(ctx, this_val);
    const char *text;
    char declaration[512];
    static const char *properties[] = {
        "color", "background-color", "font-size", "display", "font-weight",
        "border-color"
    };
    if (!node || argc < 1) return JS_UNDEFINED;
    text = JS_ToCString(ctx, argv[0]);
    if (!text) return JS_EXCEPTION;
    snprintf(declaration, sizeof(declaration), "%s: %s",
             properties[magic], text);
    apply_declarations(&node->style, declaration);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue js_add_event_listener(JSContext *ctx, JSValue this_val,
                                     int argc, JSValue *argv) {
    struct node *node = js_element_node(ctx, this_val);
    const char *event_name;
    if (!node || argc < 2) return JS_UNDEFINED;
    event_name = JS_ToCString(ctx, argv[0]);
    if (!event_name) return JS_EXCEPTION;
    if (strcmp(event_name, "click") == 0) {
        JSValue global = JS_GetGlobalObject(ctx);
        char key[64];
        snprintf(key, sizeof(key), "__jap_click_%p", (void *)node);
        JS_SetPropertyStr(ctx, global, key, JS_DupValue(ctx, argv[1]));
        JS_FreeValue(ctx, global);
    }
    JS_FreeCString(ctx, event_name);
    return JS_UNDEFINED;
}

static JSValue js_append_child(JSContext *ctx, JSValue this_val,
                               int argc, JSValue *argv) {
    struct node *parent = js_element_node(ctx, this_val);
    struct node *child;
    if (!parent || argc < 1) return JS_UNDEFINED;
    child = js_element_node(ctx, argv[0]);
    if (!child) return JS_UNDEFINED;
    if (child->parent) {
        struct node *previous = NULL;
        for (struct node *scan = child->parent->first_child; scan;
             scan = scan->next) {
            if (scan == child) {
                if (previous) previous->next = child->next;
                else child->parent->first_child = child->next;
                if (child->parent->last_child == child)
                    child->parent->last_child = previous;
                break;
            }
            previous = scan;
        }
        child->next = NULL;
    }
    node_append(parent, child);
    return JS_DupValue(ctx, argv[0]);
}

static JSValue js_set_attribute(JSContext *ctx, JSValue this_val,
                                int argc, JSValue *argv) {
    struct node *node = js_element_node(ctx, this_val);
    const char *name;
    const char *value;
    if (!node || argc < 2) return JS_UNDEFINED;
    name = JS_ToCString(ctx, argv[0]);
    value = JS_ToCString(ctx, argv[1]);
    if (!name || !value) {
        if (name) JS_FreeCString(ctx, name);
        if (value) JS_FreeCString(ctx, value);
        return JS_EXCEPTION;
    }
    set_attr(node, name, value);
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, value);
    return JS_UNDEFINED;
}

static JSValue js_get_attribute(JSContext *ctx, JSValue this_val,
                                int argc, JSValue *argv) {
    struct node *node = js_element_node(ctx, this_val);
    const char *name;
    const char *value = NULL;
    JSValue result;
    if (!node || argc < 1) return JS_NULL;
    name = JS_ToCString(ctx, argv[0]);
    if (!name) return JS_EXCEPTION;
    if (strcmp(name, "id") == 0) value = node->id;
    else if (strcmp(name, "class") == 0) value = node->class_name;
    else if (strcmp(name, "href") == 0) value = node->href;
    else if (strcmp(name, "src") == 0) value = node->src;
    else if (strcmp(name, "value") == 0) value = node->value;
    result = value ? JS_NewString(ctx, value) : JS_NULL;
    JS_FreeCString(ctx, name);
    return result;
}

static JSValue js_get_style(JSContext *ctx, JSValue this_val) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    struct node *node = js_element_node(ctx, this_val);
    JSValue object;
    if (!node) return JS_UNDEFINED;
    object = JS_NewObjectProtoClass(ctx, doc->style_proto, (int)doc->element_class);
    if (JS_IsException(object)) return object;
    JS_SetOpaque(object, node);
    return object;
}

static JSValue js_get_class_name(JSContext *ctx, JSValue this_val) {
    struct node *node = js_element_node(ctx, this_val);
    return JS_NewString(ctx, node && node->class_name ? node->class_name : "");
}

static JSValue js_set_class_name(JSContext *ctx, JSValue this_val,
                                 JSValue value) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    struct node *node = js_element_node(ctx, this_val);
    const char *text;
    if (!node) return JS_UNDEFINED;
    text = JS_ToCString(ctx, value);
    if (!text) return JS_EXCEPTION;
    free(node->class_name);
    node->class_name = xstrdup(text);
    JS_FreeCString(ctx, text);
    compute_styles(doc, doc->root, NULL);
    return JS_UNDEFINED;
}

static JSValue js_get_id(JSContext *ctx, JSValue this_val) {
    struct node *node = js_element_node(ctx, this_val);
    return JS_NewString(ctx, node && node->id ? node->id : "");
}

static JSValue js_set_id(JSContext *ctx, JSValue this_val, JSValue value) {
    struct node *node = js_element_node(ctx, this_val);
    const char *text;
    if (!node) return JS_UNDEFINED;
    text = JS_ToCString(ctx, value);
    if (!text) return JS_EXCEPTION;
    free(node->id);
    node->id = xstrdup(text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue js_element_query_selector(JSContext *ctx, JSValue this_val,
                                         int argc, JSValue *argv) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    struct node *node = js_element_node(ctx, this_val);
    const char *selector;
    struct node *found = NULL;
    if (!node || argc < 1) return JS_NULL;
    selector = JS_ToCString(ctx, argv[0]);
    if (!selector) return JS_EXCEPTION;
    for (struct node *child = node->first_child; child && !found;
         child = child->next)
        found = find_by_selector(child, selector);
    JS_FreeCString(ctx, selector);
    return js_element_wrap(ctx, doc, found);
}

static const JSCFunctionListEntry element_proto[] = {
    JS_CGETSET_DEF("textContent", js_get_text_content, js_set_text_content),
    JS_CGETSET_DEF("innerHTML", js_get_text_content, js_set_inner_html),
    JS_CGETSET_DEF("value", js_get_value, js_set_value),
    JS_CGETSET_DEF("tagName", js_get_tag_name, NULL),
    JS_CGETSET_DEF("style", js_get_style, NULL),
    JS_CGETSET_DEF("className", js_get_class_name, js_set_class_name),
    JS_CGETSET_DEF("id", js_get_id, js_set_id),
    JS_CFUNC_DEF("addEventListener", 2, js_add_event_listener),
    JS_CFUNC_DEF("appendChild", 1, js_append_child),
    JS_CFUNC_DEF("setAttribute", 2, js_set_attribute),
    JS_CFUNC_DEF("getAttribute", 1, js_get_attribute),
    JS_CFUNC_DEF("querySelector", 1, js_element_query_selector),
};

static JSValue js_document_get_element_by_id(JSContext *ctx, JSValue this_val,
                                             int argc, JSValue *argv) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    const char *id;
    struct node *node;
    (void)this_val;
    if (argc < 1) return JS_NULL;
    id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_EXCEPTION;
    node = find_by_id(doc->root, id);
    JS_FreeCString(ctx, id);
    return js_element_wrap(ctx, doc, node);
}

static JSValue js_document_query_selector(JSContext *ctx, JSValue this_val,
                                          int argc, JSValue *argv) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    const char *selector;
    struct node *node;
    (void)this_val;
    if (argc < 1) return JS_NULL;
    selector = JS_ToCString(ctx, argv[0]);
    if (!selector) return JS_EXCEPTION;
    node = find_by_selector(doc->root, selector);
    JS_FreeCString(ctx, selector);
    return js_element_wrap(ctx, doc, node);
}

static JSValue js_document_create_element(JSContext *ctx, JSValue this_val,
                                          int argc, JSValue *argv) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    const char *tag;
    char lower[32];
    size_t i;
    struct node *node;
    (void)this_val;
    if (argc < 1) return JS_NULL;
    tag = JS_ToCString(ctx, argv[0]);
    if (!tag) return JS_EXCEPTION;
    for (i = 0; tag[i] && i < sizeof(lower) - 1; i++)
        lower[i] = (char)tolower((unsigned char)tag[i]);
    lower[i] = 0;
    JS_FreeCString(ctx, tag);
    node = node_new(doc, lower);
    if (!node) return JS_NULL;
    default_style(doc, node, NULL);
    return js_element_wrap(ctx, doc, node);
}

static JSValue js_document_add_event_listener(JSContext *ctx,
                                              JSValue this_val,
                                              int argc, JSValue *argv) {
    const char *event_name;
    (void)this_val;
    if (argc < 2) return JS_UNDEFINED;
    event_name = JS_ToCString(ctx, argv[0]);
    if (!event_name) return JS_EXCEPTION;
    if (strcmp(event_name, "DOMContentLoaded") == 0 ||
        strcmp(event_name, "load") == 0) {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue list = JS_GetPropertyStr(ctx, global, "__jap_ready");
        uint32_t length = 0;
        if (!JS_IsArray(ctx, list)) {
            JS_FreeValue(ctx, list);
            list = JS_NewArray(ctx);
        }
        JS_ToUint32(ctx, &length,
                    JS_GetPropertyStr(ctx, list, "length"));
        JS_SetPropertyUint32(ctx, list, length, JS_DupValue(ctx, argv[1]));
        JS_SetPropertyStr(ctx, global, "__jap_ready", list);
        JS_FreeValue(ctx, global);
    }
    JS_FreeCString(ctx, event_name);
    return JS_UNDEFINED;
}

static JSValue js_get_document_title(JSContext *ctx, JSValue this_val) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    (void)this_val;
    return JS_NewString(ctx, doc->title ? doc->title : "");
}

static JSValue js_set_document_title(JSContext *ctx, JSValue this_val,
                                     JSValue value) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    const char *text;
    (void)this_val;
    text = JS_ToCString(ctx, value);
    if (!text) return JS_EXCEPTION;
    free(doc->title);
    doc->title = xstrdup(text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue js_alert(JSContext *ctx, JSValue this_val,
                        int argc, JSValue *argv) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    const char *text;
    (void)this_val;
    if (argc < 1) return JS_UNDEFINED;
    text = JS_ToCString(ctx, argv[0]);
    if (!text) return JS_EXCEPTION;
    if (doc->host && doc->host->alert)
        doc->host->alert(doc->host->userdata, text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue js_console_log(JSContext *ctx, JSValue this_val,
                              int argc, JSValue *argv) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    char buffer[1024];
    size_t pos = 0;
    (void)this_val;
    buffer[0] = 0;
    for (int i = 0; i < argc; i++) {
        const char *text = JS_ToCString(ctx, argv[i]);
        if (!text) continue;
        pos += (size_t)snprintf(buffer + pos, sizeof(buffer) - pos,
                                "%s%s", i ? " " : "", text);
        JS_FreeCString(ctx, text);
        if (pos >= sizeof(buffer) - 1) break;
    }
    if (doc->host && doc->host->log)
        doc->host->log(doc->host->userdata, buffer);
    return JS_UNDEFINED;
}

static JSValue js_set_timer(JSContext *ctx, JSValue this_val,
                            int argc, JSValue *argv, int magic) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    int delay = 0;
    (void)this_val;
    if (argc < 1) return JS_NewInt32(ctx, 0);
    if (argc >= 2) JS_ToInt32(ctx, &delay, argv[1]);
    if (delay < 0) delay = 0;
    if (delay > 60000) delay = 60000;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!doc->timers[i].active) {
            doc->timers[i].id = doc->next_timer_id++;
            doc->timers[i].due_ms = now_ms() + (uint64_t)delay;
            doc->timers[i].interval_ms = magic ? (delay > 16 ? delay : 16) : 0;
            doc->timers[i].callback = JS_DupValue(ctx, argv[0]);
            doc->timers[i].active = 1;
            return JS_NewInt32(ctx, doc->timers[i].id);
        }
    }
    return JS_NewInt32(ctx, 0);
}

static JSValue js_clear_timer(JSContext *ctx, JSValue this_val,
                              int argc, JSValue *argv) {
    struct web_doc *doc = JS_GetContextOpaque(ctx);
    int id = 0;
    (void)this_val;
    if (argc >= 1) JS_ToInt32(ctx, &id, argv[0]);
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (doc->timers[i].active && doc->timers[i].id == id) {
            JS_FreeValue(ctx, doc->timers[i].callback);
            doc->timers[i].active = 0;
        }
    }
    return JS_UNDEFINED;
}

static void js_report_exception(struct web_doc *doc) {
    JSValue exception = JS_GetException(doc->context);
    const char *text = JS_ToCString(doc->context, exception);
    if (text && doc->host && doc->host->log) {
        char buffer[1024];
        snprintf(buffer, sizeof(buffer), "JavaScript error: %s", text);
        doc->host->log(doc->host->userdata, buffer);
    }
    if (text) JS_FreeCString(doc->context, text);
    JS_FreeValue(doc->context, exception);
}

static int js_eval(struct web_doc *doc, const char *code, const char *name) {
    JSValue result;
    int jobs = 0;
    if (!doc->context) return -1;
    doc->js_deadline_ms = now_ms() + JS_DEADLINE_MS;
    result = JS_Eval(doc->context, code, strlen(code), name,
                     JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result)) {
        js_report_exception(doc);
        JS_FreeValue(doc->context, result);
        doc->js_deadline_ms = 0;
        return -1;
    }
    JS_FreeValue(doc->context, result);
    while (jobs < 1000) {
        JSContext *job_context = NULL;
        int status = JS_ExecutePendingJob(doc->runtime, &job_context);
        if (status <= 0) {
            if (status < 0) js_report_exception(doc);
            break;
        }
        jobs++;
        if (now_ms() > doc->js_deadline_ms) break;
    }
    doc->js_deadline_ms = 0;
    return 0;
}

static void js_init(struct web_doc *doc) {
    JSValue global;
    JSValue document;
    JSValue console_object;
    JSValue location;
    JSValue proto;
    JSValue style_proto;
    doc->runtime = JS_NewRuntime();
    if (!doc->runtime) return;
    JS_SetMemoryLimit(doc->runtime, JS_MEMORY_LIMIT);
    JS_SetMaxStackSize(doc->runtime, JS_STACK_LIMIT);
    JS_SetInterruptHandler(doc->runtime, js_interrupt, doc);
    doc->context = JS_NewContext(doc->runtime);
    if (!doc->context) return;
    JS_SetContextOpaque(doc->context, doc);
    JS_NewClassID(&doc->element_class);
    {
        JSClassDef class_def;
        memset(&class_def, 0, sizeof(class_def));
        class_def.class_name = "Element";
        JS_NewClass(doc->runtime, doc->element_class, &class_def);
    }
    proto = JS_NewObject(doc->context);
    JS_SetPropertyFunctionList(doc->context, proto, element_proto,
                               (int)(sizeof(element_proto) /
                                     sizeof(element_proto[0])));
    style_proto = JS_NewObject(doc->context);
    JS_DefinePropertyGetSet(doc->context, style_proto,
                            JS_NewAtom(doc->context, "color"),
                            JS_UNDEFINED,
                            JS_NewCFunctionMagic(doc->context, js_style_set,
                                                 "set color", 1,
                                                 JS_CFUNC_generic_magic, 0),
                            JS_PROP_CONFIGURABLE);
    JS_DefinePropertyGetSet(doc->context, style_proto,
                            JS_NewAtom(doc->context, "backgroundColor"),
                            JS_UNDEFINED,
                            JS_NewCFunctionMagic(doc->context, js_style_set,
                                                 "set backgroundColor", 1,
                                                 JS_CFUNC_generic_magic, 1),
                            JS_PROP_CONFIGURABLE);
    JS_DefinePropertyGetSet(doc->context, style_proto,
                            JS_NewAtom(doc->context, "fontSize"),
                            JS_UNDEFINED,
                            JS_NewCFunctionMagic(doc->context, js_style_set,
                                                 "set fontSize", 1,
                                                 JS_CFUNC_generic_magic, 2),
                            JS_PROP_CONFIGURABLE);
    JS_DefinePropertyGetSet(doc->context, style_proto,
                            JS_NewAtom(doc->context, "fontWeight"),
                            JS_UNDEFINED,
                            JS_NewCFunctionMagic(doc->context, js_style_set,
                                                 "set fontWeight", 1,
                                                 JS_CFUNC_generic_magic, 4),
                            JS_PROP_CONFIGURABLE);
    JS_DefinePropertyGetSet(doc->context, style_proto,
                            JS_NewAtom(doc->context, "borderLeftColor"),
                            JS_UNDEFINED,
                            JS_NewCFunctionMagic(doc->context, js_style_set,
                                                 "set borderLeftColor", 1,
                                                 JS_CFUNC_generic_magic, 5),
                            JS_PROP_CONFIGURABLE);
    JS_DefinePropertyGetSet(doc->context, style_proto,
                            JS_NewAtom(doc->context, "display"),
                            JS_UNDEFINED,
                            JS_NewCFunctionMagic(doc->context, js_style_set,
                                                 "set display", 1,
                                                 JS_CFUNC_generic_magic, 3),
                            JS_PROP_CONFIGURABLE);
    doc->style_proto = style_proto;
    JS_SetClassProto(doc->context, doc->element_class, proto);
    global = JS_GetGlobalObject(doc->context);
    document = JS_NewObject(doc->context);
    JS_SetPropertyStr(doc->context, document, "getElementById",
                      JS_NewCFunction(doc->context,
                                      js_document_get_element_by_id,
                                      "getElementById", 1));
    JS_SetPropertyStr(doc->context, document, "querySelector",
                      JS_NewCFunction(doc->context,
                                      js_document_query_selector,
                                      "querySelector", 1));
    JS_SetPropertyStr(doc->context, document, "createElement",
                      JS_NewCFunction(doc->context,
                                      js_document_create_element,
                                      "createElement", 1));
    JS_DefinePropertyGetSet(doc->context, document,
                            JS_NewAtom(doc->context, "title"),
                            JS_NewCFunction2(doc->context,
                                             (JSCFunction *)(void *)
                                                 js_get_document_title,
                                             "get title", 0,
                                             JS_CFUNC_getter, 0),
                            JS_NewCFunction2(doc->context,
                                             (JSCFunction *)(void *)
                                                 js_set_document_title,
                                             "set title", 1,
                                             JS_CFUNC_setter, 0),
                            JS_PROP_CONFIGURABLE);
    JS_SetPropertyStr(doc->context, document, "addEventListener",
                      JS_NewCFunction(doc->context,
                                      js_document_add_event_listener,
                                      "addEventListener", 2));
    if (doc->body)
        JS_SetPropertyStr(doc->context, document, "body",
                          js_element_wrap(doc->context, doc, doc->body));
    JS_SetPropertyStr(doc->context, global, "document", document);
    console_object = JS_NewObject(doc->context);
    JS_SetPropertyStr(doc->context, console_object, "log",
                      JS_NewCFunction(doc->context, js_console_log, "log", 1));
    JS_SetPropertyStr(doc->context, global, "console", console_object);
    location = JS_NewObject(doc->context);
    JS_SetPropertyStr(doc->context, location, "href",
                      JS_NewString(doc->context,
                                   doc->base_url ? doc->base_url : ""));
    JS_SetPropertyStr(doc->context, global, "location", location);
    JS_SetPropertyStr(doc->context, global, "window",
                      JS_DupValue(doc->context, global));
    JS_SetPropertyStr(doc->context, global, "addEventListener",
                      JS_NewCFunction(doc->context,
                                      js_document_add_event_listener,
                                      "addEventListener", 2));
    JS_SetPropertyStr(doc->context, global, "alert",
                      JS_NewCFunction(doc->context, js_alert, "alert", 1));
    JS_SetPropertyStr(doc->context, global, "setTimeout",
                      JS_NewCFunctionMagic(doc->context, js_set_timer,
                                           "setTimeout", 2,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(doc->context, global, "setInterval",
                      JS_NewCFunctionMagic(doc->context, js_set_timer,
                                           "setInterval", 2,
                                           JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(doc->context, global, "clearTimeout",
                      JS_NewCFunction(doc->context, js_clear_timer,
                                      "clearTimeout", 1));
    JS_SetPropertyStr(doc->context, global, "clearInterval",
                      JS_NewCFunction(doc->context, js_clear_timer,
                                      "clearInterval", 1));
    JS_FreeValue(doc->context, global);
    doc->next_timer_id = 1;
}

static void run_scripts(struct web_doc *doc, struct node *node) {
    if (!node || !doc->context) return;
    if (strcmp(node->tag, "script") == 0) {
        const char *type = node->type;
        if (!type || type[0] == 0 || strstr(type, "javascript") ||
            strstr(type, "ecmascript")) {
            if (node->src && node->src[0]) {
                char *url = web_resolve_url(doc->base_url, node->src);
                struct web_fetch_result result;
                memset(&result, 0, sizeof(result));
                if (url && doc->host && doc->host->fetch &&
                    doc->host->fetch(doc->host->userdata, url, "GET", NULL,
                                     &result) == 0 && result.data) {
                    char *code = xstrndup((const char *)result.data,
                                          result.length);
                    if (code) {
                        js_eval(doc, code, url);
                        free(code);
                    }
                }
                free(result.data);
                free(url);
            } else if (node->text && node->text[0]) {
                js_eval(doc, node->text, doc->base_url);
            }
        }
    }
    for (struct node *child = node->first_child; child; child = child->next)
        run_scripts(doc, child);
}

static void collect_css(struct web_doc *doc, struct node *node) {
    if (!node) return;
    if (strcmp(node->tag, "style") == 0 && node->text)
        parse_css(doc, node->text);
    if (strcmp(node->tag, "link") == 0 && node->href) {
        char *url = web_resolve_url(doc->base_url, node->href);
        struct web_fetch_result result;
        memset(&result, 0, sizeof(result));
        if (url && doc->host && doc->host->fetch &&
            doc->host->fetch(doc->host->userdata, url, "GET", NULL,
                             &result) == 0 && result.data) {
            char *css = xstrndup((const char *)result.data, result.length);
            if (css) {
                parse_css(doc, css);
                free(css);
            }
        }
        free(result.data);
        free(url);
    }
    for (struct node *child = node->first_child; child; child = child->next)
        collect_css(doc, child);
}

struct web_doc *web_doc_parse(struct web_host *host, const char *base_url,
                              const char *html, size_t length, int dark_theme) {
    struct web_doc *doc = calloc(1, sizeof(*doc));
    struct node *title_node;
    if (!doc) return NULL;
    doc->host = host;
    doc->style_proto = JS_UNDEFINED;
    doc->base_url = xstrdup(base_url ? base_url : "about:blank");
    doc->dark_theme = dark_theme;
    doc->root = node_new(doc, "#document");
    if (!doc->root) {
        free(doc->base_url);
        free(doc);
        return NULL;
    }
    parse_html_into(doc, doc->root, html, length);
    doc->body = find_tag(doc->root, "body");
    if (!doc->body) {
        doc->body = node_new(doc, "body");
        if (doc->body) {
            struct node *child = doc->root->first_child;
            doc->root->first_child = NULL;
            doc->root->last_child = NULL;
            node_append(doc->root, doc->body);
            while (child) {
                struct node *next = child->next;
                child->next = NULL;
                if (strcmp(child->tag, "head") != 0)
                    node_append(doc->body, child);
                else
                    node_append(doc->root, child);
                child = next;
            }
        }
    }
    title_node = find_tag(doc->root, "title");
    if (title_node && title_node->text) {
        char *trimmed = trim_dup(title_node->text);
        doc->title = trimmed;
    } else {
        doc->title = xstrdup("Untitled");
    }
    collect_css(doc, doc->root);
    compute_styles(doc, doc->root, NULL);
    js_init(doc);
    run_scripts(doc, doc->root);
    if (doc->context)
        js_eval(doc,
                "(function(){var list=globalThis.__jap_ready||[];"
                "for(var i=0;i<list.length;i++){try{list[i]({type:"
                "'DOMContentLoaded'});}catch(e){console.log('JavaScript "
                "error: '+e);}}})();",
                "DOMContentLoaded");
    doc->scripts_ran = 1;
    compute_styles(doc, doc->root, NULL);
    return doc;
}

void web_doc_free(struct web_doc *doc) {
    if (!doc) return;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (doc->timers[i].active && doc->context)
            JS_FreeValue(doc->context, doc->timers[i].callback);
    }
    if (doc->root) node_free(doc, doc->root);
    if (doc->context && !JS_IsUndefined(doc->style_proto))
        JS_FreeValue(doc->context, doc->style_proto);
    if (doc->context) JS_FreeContext(doc->context);
    if (doc->runtime) JS_FreeRuntime(doc->runtime);
    for (int i = 0; i < doc->item_count; i++) free(doc->items[i].text);
    free(doc->items);
    for (int i = 0; i < doc->rule_count; i++) free(doc->rules[i].declarations);
    free(doc->base_url);
    free(doc->title);
    free(doc);
}

int web_doc_tick(struct web_doc *doc, uint64_t now) {
    int changed = 0;
    if (!doc || !doc->context) return 0;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!doc->timers[i].active || now < doc->timers[i].due_ms) continue;
        {
            JSValue callback = JS_DupValue(doc->context,
                                           doc->timers[i].callback);
            JSValue global = JS_GetGlobalObject(doc->context);
            JSValue result;
            if (doc->timers[i].interval_ms > 0)
                doc->timers[i].due_ms = now + (uint64_t)doc->timers[i].interval_ms;
            else {
                JS_FreeValue(doc->context, doc->timers[i].callback);
                doc->timers[i].active = 0;
            }
            doc->js_deadline_ms = now_ms() + JS_DEADLINE_MS;
            result = JS_Call(doc->context, callback, global, 0, NULL);
            if (JS_IsException(result)) js_report_exception(doc);
            JS_FreeValue(doc->context, result);
            JS_FreeValue(doc->context, global);
            JS_FreeValue(doc->context, callback);
            doc->js_deadline_ms = 0;
            changed = 1;
        }
    }
    return changed;
}

void web_action_clear(struct web_action *action) {
    if (!action) return;
    free(action->body);
    memset(action, 0, sizeof(*action));
}

static struct node *ancestor_tag(struct node *node, const char *tag) {
    for (struct node *scan = node; scan; scan = scan->parent)
        if (strcmp(scan->tag, tag) == 0) return scan;
    return NULL;
}

static void append_form_field(char **body, size_t *length, size_t *capacity,
                              const char *name, const char *value) {
    char *encoded_name = web_url_encode(name);
    char *encoded_value = web_url_encode(value ? value : "");
    size_t needed;
    if (!encoded_name || !encoded_value) {
        free(encoded_name);
        free(encoded_value);
        return;
    }
    needed = *length + strlen(encoded_name) + strlen(encoded_value) + 3;
    if (needed > *capacity) {
        size_t capacity_new = *capacity ? *capacity * 2 : 512;
        char *grown;
        while (capacity_new < needed) capacity_new *= 2;
        grown = realloc(*body, capacity_new);
        if (!grown) {
            free(encoded_name);
            free(encoded_value);
            return;
        }
        *body = grown;
        *capacity = capacity_new;
    }
    *length += (size_t)snprintf(*body + *length, *capacity - *length,
                                "%s%s=%s", *length ? "&" : "",
                                encoded_name, encoded_value);
    free(encoded_name);
    free(encoded_value);
}

static void collect_form_fields(struct node *node, char **body,
                                size_t *length, size_t *capacity) {
    if (!node) return;
    if (node->name && node->name[0]) {
        if (strcmp(node->tag, "input") == 0) {
            const char *type = node->type ? node->type : "text";
            if (equal_ci(type, "checkbox") || equal_ci(type, "radio")) {
                if (node->checked)
                    append_form_field(body, length, capacity, node->name,
                                      node->value ? node->value : "on");
            } else if (!equal_ci(type, "submit") && !equal_ci(type, "button") &&
                       !equal_ci(type, "reset") && !equal_ci(type, "file")) {
                append_form_field(body, length, capacity, node->name,
                                  node->value ? node->value : "");
            }
        } else if (strcmp(node->tag, "textarea") == 0) {
            append_form_field(body, length, capacity, node->name,
                              node->value ? node->value :
                              node->text ? node->text : "");
        } else if (strcmp(node->tag, "select") == 0) {
            char *value = NULL;
            for (struct node *child = node->first_child; child;
                 child = child->next) {
                if (strcmp(child->tag, "option") != 0) continue;
                if (!value || child->selected) {
                    free(value);
                    value = child->value ? xstrdup(child->value) :
                                           node_text_content(child);
                    if (child->selected) break;
                }
            }
            append_form_field(body, length, capacity, node->name,
                              value ? value : "");
            free(value);
        }
    }
    for (struct node *child = node->first_child; child; child = child->next)
        collect_form_fields(child, body, length, capacity);
}

static int submit_form(struct web_doc *doc, struct node *form,
                       struct web_action *action) {
    char *body = NULL;
    size_t length = 0;
    size_t capacity = 0;
    char *url;
    const char *method = form->method ? form->method : "get";
    if (form->onsubmit && form->onsubmit[0] && doc->context) {
        char code[1200];
        JSValue result;
        int allowed = 1;
        snprintf(code, sizeof(code), "(function(){%s})()", form->onsubmit);
        doc->js_deadline_ms = now_ms() + JS_DEADLINE_MS;
        result = JS_Eval(doc->context, code, strlen(code), "onsubmit",
                         JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(result)) js_report_exception(doc);
        else if (JS_IsBool(result)) allowed = JS_ToBool(doc->context, result);
        JS_FreeValue(doc->context, result);
        doc->js_deadline_ms = 0;
        if (!allowed) {
            action->kind = WEB_ACTION_CHANGED;
            return 1;
        }
    }
    collect_form_fields(form, &body, &length, &capacity);
    if (!body) body = xstrdup("");
    url = web_resolve_url(doc->base_url,
                          form->action && form->action[0] ? form->action :
                                                            doc->base_url);
    if (!url) {
        free(body);
        return 0;
    }
    if (equal_ci(method, "post")) {
        snprintf(action->url, sizeof(action->url), "%s", url);
        snprintf(action->method, sizeof(action->method), "POST");
        action->body = body;
    } else {
        char *query = strchr(url, '?');
        if (query) *query = 0;
        snprintf(action->url, sizeof(action->url), "%s%s%s", url,
                 body[0] ? "?" : "", body);
        snprintf(action->method, sizeof(action->method), "GET");
        free(body);
    }
    free(url);
    action->kind = WEB_ACTION_FORM;
    return 1;
}

static int run_click_handler(struct web_doc *doc, struct node *node) {
    int changed = 0;
    if (!doc->context) return 0;
    for (struct node *scan = node; scan; scan = scan->parent) {
        JSValue global;
        JSValue callback;
        char key[64];
        if (scan->onclick && scan->onclick[0]) {
            js_eval(doc, scan->onclick, doc->base_url);
            changed = 1;
        }
        global = JS_GetGlobalObject(doc->context);
        snprintf(key, sizeof(key), "__jap_click_%p", (void *)scan);
        callback = JS_GetPropertyStr(doc->context, global, key);
        if (JS_IsFunction(doc->context, callback)) {
            JSValue event = JS_NewObject(doc->context);
            JSValue result;
            JS_SetPropertyStr(doc->context, event, "type",
                              JS_NewString(doc->context, "click"));
            JS_SetPropertyStr(doc->context, event, "target",
                              js_element_wrap(doc->context, doc, scan));
            doc->js_deadline_ms = now_ms() + JS_DEADLINE_MS;
            result = JS_Call(doc->context, callback, global, 1, &event);
            if (JS_IsException(result)) js_report_exception(doc);
            JS_FreeValue(doc->context, result);
            JS_FreeValue(doc->context, event);
            doc->js_deadline_ms = 0;
            changed = 1;
        }
        JS_FreeValue(doc->context, callback);
        JS_FreeValue(doc->context, global);
    }
    return changed;
}

static struct paint_item *item_at(struct web_doc *doc, int x, int y) {
    for (int i = doc->item_count - 1; i >= 0; i--) {
        struct paint_item *item = &doc->items[i];
        if (x >= item->x && x < item->x + item->width &&
            y >= item->y && y < item->y + item->height)
            return item;
    }
    return NULL;
}

int web_doc_hover(struct web_doc *doc, int x, int y, char *url, size_t cap) {
    struct paint_item *item = item_at(doc, x, y);
    struct node *link;
    char *resolved;
    if (!item || !item->node) return 0;
    link = ancestor_tag(item->node, "a");
    if (!link || !link->href) return 0;
    resolved = web_resolve_url(doc->base_url, link->href);
    if (!resolved) return 0;
    snprintf(url, cap, "%s", resolved);
    free(resolved);
    return 1;
}

int web_doc_click(struct web_doc *doc, int x, int y, struct web_action *action) {
    struct paint_item *item;
    struct node *node;
    struct node *link;
    memset(action, 0, sizeof(*action));
    item = item_at(doc, x, y);
    if (!item || !item->node) {
        doc->focused = NULL;
        return 0;
    }
    node = item->node;
    if (run_click_handler(doc, node)) {
        action->kind = WEB_ACTION_CHANGED;
        compute_styles(doc, doc->root, NULL);
    }
    if (strcmp(node->tag, "input") == 0 ||
        strcmp(node->tag, "textarea") == 0 ||
        strcmp(node->tag, "select") == 0) {
        const char *type = node->type ? node->type : "text";
        if (strcmp(node->tag, "input") == 0 && equal_ci(type, "checkbox")) {
            node->checked = !node->checked;
            action->kind = WEB_ACTION_CHANGED;
            return 1;
        }
        if (strcmp(node->tag, "input") == 0 && equal_ci(type, "radio")) {
            struct node *form = ancestor_tag(node, "form");
            struct node *scope = form ? form : doc->root;
            struct node *stack[512];
            int depth = 0;
            stack[depth++] = scope;
            while (depth > 0) {
                struct node *scan = stack[--depth];
                if (strcmp(scan->tag, "input") == 0 && scan->type &&
                    equal_ci(scan->type, "radio") && scan->name &&
                    node->name && strcmp(scan->name, node->name) == 0)
                    scan->checked = 0;
                for (struct node *child = scan->first_child;
                     child && depth < 512; child = child->next)
                    stack[depth++] = child;
            }
            node->checked = 1;
            action->kind = WEB_ACTION_CHANGED;
            return 1;
        }
        if (strcmp(node->tag, "input") == 0 && equal_ci(type, "submit")) {
            struct node *form = ancestor_tag(node, "form");
            if (form) return submit_form(doc, form, action);
            return 0;
        }
        if (strcmp(node->tag, "select") == 0) {
            struct node *options[64];
            int count = 0;
            int selected = 0;
            for (struct node *child = node->first_child;
                 child && count < 64; child = child->next) {
                if (strcmp(child->tag, "option") == 0) {
                    if (child->selected) selected = count;
                    options[count++] = child;
                }
            }
            if (count > 0) {
                for (int i = 0; i < count; i++) options[i]->selected = 0;
                options[(selected + 1) % count]->selected = 1;
            }
            doc->focused = node;
            action->kind = WEB_ACTION_CHANGED;
            return 1;
        }
        doc->focused = node;
        if (!node->value) node->value = xstrdup(node->text ? node->text : "");
        action->kind = WEB_ACTION_FOCUS;
        return 1;
    }
    if (strcmp(node->tag, "button") == 0) {
        struct node *form = ancestor_tag(node, "form");
        const char *type = node->type ? node->type : "submit";
        if (form && !equal_ci(type, "button"))
            return submit_form(doc, form, action);
        if (action->kind == WEB_ACTION_CHANGED) return 1;
        return 0;
    }
    link = ancestor_tag(node, "a");
    if (link && link->href) {
        char *resolved;
        if (starts_with_ci(link->href, "javascript:")) {
            js_eval(doc, link->href + 11, doc->base_url);
            compute_styles(doc, doc->root, NULL);
            action->kind = WEB_ACTION_CHANGED;
            return 1;
        }
        resolved = web_resolve_url(doc->base_url, link->href);
        if (!resolved) return 0;
        snprintf(action->url, sizeof(action->url), "%s", resolved);
        snprintf(action->method, sizeof(action->method), "GET");
        free(resolved);
        action->kind = WEB_ACTION_LINK;
        return 1;
    }
    if (action->kind == WEB_ACTION_CHANGED) return 1;
    doc->focused = NULL;
    return 0;
}

int web_doc_has_focus(struct web_doc *doc) {
    return doc && doc->focused != NULL;
}

int web_doc_key(struct web_doc *doc, int key, struct web_action *action) {
    struct node *node = doc ? doc->focused : NULL;
    size_t length;
    memset(action, 0, sizeof(*action));
    if (!node) return 0;
    if (!node->value) node->value = xstrdup("");
    length = strlen(node->value);
    if (key == 10 || key == 13) {
        if (strcmp(node->tag, "textarea") == 0) {
            char *grown = realloc(node->value, length + 2);
            if (!grown) return 0;
            node->value = grown;
            node->value[length] = '\n';
            node->value[length + 1] = 0;
            action->kind = WEB_ACTION_CHANGED;
            return 1;
        }
        {
            struct node *form = ancestor_tag(node, "form");
            if (form) return submit_form(doc, form, action);
        }
        return 0;
    }
    if (key == 8 || key == 127) {
        if (length > 0) {
            length--;
            while (length > 0 &&
                   ((unsigned char)node->value[length] & 0xc0) == 0x80)
                length--;
            node->value[length] = 0;
            action->kind = WEB_ACTION_CHANGED;
            return 1;
        }
        return 0;
    }
    if (key >= 32 && key < 127) {
        char *grown = realloc(node->value, length + 2);
        if (!grown) return 0;
        node->value = grown;
        node->value[length] = (char)key;
        node->value[length + 1] = 0;
        action->kind = WEB_ACTION_CHANGED;
        return 1;
    }
    if (key >= 128 && key < 2048) {
        char *grown = realloc(node->value, length + 3);
        if (!grown) return 0;
        node->value = grown;
        node->value[length] = (char)(0xc0 | (key >> 6));
        node->value[length + 1] = (char)(0x80 | (key & 63));
        node->value[length + 2] = 0;
        action->kind = WEB_ACTION_CHANGED;
        return 1;
    }
    return 0;
}

char *web_doc_selected_text(struct web_doc *doc) {
    if (!doc) return xstrdup("");
    if (doc->focused && doc->focused->value)
        return xstrdup(doc->focused->value);
    return xstrdup(doc->base_url ? doc->base_url : "");
}
