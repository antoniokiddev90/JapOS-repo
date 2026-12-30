#include "web.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/japos_config.h>
#include <time.h>
#include <unistd.h>
#include "japos_tls.h"

#define WIN_W 960
#define WIN_H 660
#define TAB_BAR_H 36
#define TOOLBAR_H 48
#define STATUS_H 24
#define MAX_TABS 8
#define MAX_HISTORY 64
#define MAX_CACHE 32
#define MAX_COOKIES 128
#define MAX_RESPONSE (8 * 1024 * 1024)

struct cookie {
    char host[256];
    char path[256];
    char name[128];
    char value[512];
};

struct cache_entry {
    char *url;
    uint8_t *data;
    size_t length;
    char content_type[128];
    int status;
};

struct tab {
    struct web_doc *doc;
    char *url;
    char *title;
    char *history[MAX_HISTORY];
    int history_count;
    int history_pos;
    int scroll_y;
    int scroll_target;
};

struct browser {
    gui_t *gui;
    int window;
    int width;
    int height;
    int dark;
    int font_scale;
    struct tab tabs[MAX_TABS];
    int tab_count;
    int active_tab;
    char address[1024];
    int address_focused;
    int address_cursor;
    char status[512];
    char hover_url[1024];
    struct cookie cookies[MAX_COOKIES];
    int cookie_count;
    struct cache_entry cache[MAX_CACHE];
    int cache_count;
    char home_dir[512];
    int mouse_x;
    int mouse_y;
    int mouse_down;
    int drag_started;
    int down_x;
    int down_y;
    int scrollbar_drag;
    int running;
    int needs_paint;
};

static struct browser app;
static char cfg_home[1024] = "file:///usr/share/browser/japsearch.html";
static char cfg_search[512] = "https://html.duckduckgo.com/html/?q=";
static struct web_host host;

static char *xstrdup(const char *text) {
    size_t length = strlen(text ? text : "");
    char *copy = malloc(length + 1);
    if (copy) memcpy(copy, text ? text : "", length + 1);
    return copy;
}

static void copy_text(char *dst, size_t cap, const char *src) {
    snprintf(dst, cap, "%s", src ? src : "");
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void set_status(const char *text) {
    copy_text(app.status, sizeof(app.status), text);
    app.needs_paint = 1;
}

static void ensure_dir(const char *path) {
    mkdir(path, 0755);
}

static void browser_paths(char *dir, size_t cap) {
    const char *home = getenv("HOME");
    if (!home || !home[0]) home = "/root";
    snprintf(dir, cap, "%s/.browser", home);
    ensure_dir(home);
    ensure_dir(dir);
}

static void load_cookies(void) {
    char dir[512];
    char path[640];
    FILE *file;
    char line[1200];
    browser_paths(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/cookies.txt", dir);
    file = fopen(path, "r");
    if (!file) return;
    while (fgets(line, sizeof(line), file) &&
           app.cookie_count < MAX_COOKIES) {
        struct cookie *cookie = &app.cookies[app.cookie_count];
        char *save = NULL;
        char *host_name = strtok_r(line, "\t", &save);
        char *cookie_path = strtok_r(NULL, "\t", &save);
        char *name = strtok_r(NULL, "\t", &save);
        char *value = strtok_r(NULL, "\r\n", &save);
        if (!host_name || !cookie_path || !name || !value) continue;
        copy_text(cookie->host, sizeof(cookie->host), host_name);
        copy_text(cookie->path, sizeof(cookie->path), cookie_path);
        copy_text(cookie->name, sizeof(cookie->name), name);
        copy_text(cookie->value, sizeof(cookie->value), value);
        app.cookie_count++;
    }
    fclose(file);
}

static void save_cookies(void) {
    char dir[512];
    char path[640];
    FILE *file;
    browser_paths(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/cookies.txt", dir);
    file = fopen(path, "w");
    if (!file) return;
    for (int i = 0; i < app.cookie_count; i++)
        fprintf(file, "%s\t%s\t%s\t%s\n", app.cookies[i].host,
                app.cookies[i].path, app.cookies[i].name,
                app.cookies[i].value);
    fclose(file);
}

static void store_cookie(const char *host_name, const char *header) {
    char *copy = xstrdup(header);
    char *semi;
    char *equal;
    char *path_part;
    char path[256] = "/";
    if (!copy) return;
    semi = strchr(copy, ';');
    if (semi) *semi = 0;
    equal = strchr(copy, '=');
    if (!equal) {
        free(copy);
        return;
    }
    *equal = 0;
    path_part = strstr(header, "Path=");
    if (!path_part) path_part = strstr(header, "path=");
    if (path_part) {
        int pos = 0;
        path_part += 5;
        while (*path_part && *path_part != ';' && *path_part != ' ' &&
               pos < 255)
            path[pos++] = *path_part++;
        path[pos] = 0;
    }
    for (int i = 0; i < app.cookie_count; i++) {
        if (strcmp(app.cookies[i].host, host_name) == 0 &&
            strcmp(app.cookies[i].name, copy) == 0 &&
            strcmp(app.cookies[i].path, path) == 0) {
            copy_text(app.cookies[i].value,
                      sizeof(app.cookies[i].value), equal + 1);
            free(copy);
            save_cookies();
            return;
        }
    }
    if (app.cookie_count < MAX_COOKIES) {
        struct cookie *cookie = &app.cookies[app.cookie_count++];
        copy_text(cookie->host, sizeof(cookie->host), host_name);
        copy_text(cookie->path, sizeof(cookie->path), path);
        copy_text(cookie->name, sizeof(cookie->name), copy);
        copy_text(cookie->value, sizeof(cookie->value), equal + 1);
        save_cookies();
    }
    free(copy);
}

static void append_history_file(const char *url, const char *title) {
    char dir[512];
    char path[640];
    FILE *file;
    if (strncmp(url, "about:", 6) == 0) return;
    browser_paths(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/history.txt", dir);
    file = fopen(path, "a");
    if (!file) return;
    fprintf(file, "%s\t%s\n", url, title ? title : "");
    fclose(file);
}

static int is_bookmarked(const char *url) {
    char dir[512];
    char path[640];
    FILE *file;
    char line[1400];
    int found = 0;
    browser_paths(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/bookmarks.txt", dir);
    file = fopen(path, "r");
    if (!file) return 0;
    while (fgets(line, sizeof(line), file)) {
        char *tab = strchr(line, '\t');
        if (tab) *tab = 0;
        line[strcspn(line, "\r\n")] = 0;
        if (strcmp(line, url) == 0) found = 1;
    }
    fclose(file);
    return found;
}

static void toggle_bookmark(const char *url, const char *title) {
    char dir[512];
    char path[640];
    char temp_path[680];
    FILE *in;
    FILE *out;
    char line[1400];
    int found = 0;
    browser_paths(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/bookmarks.txt", dir);
    snprintf(temp_path, sizeof(temp_path), "%s/bookmarks.tmp", dir);
    in = fopen(path, "r");
    out = fopen(temp_path, "w");
    if (!out) {
        if (in) fclose(in);
        return;
    }
    if (in) {
        while (fgets(line, sizeof(line), in)) {
            char check[1400];
            char *tab;
            copy_text(check, sizeof(check), line);
            tab = strchr(check, '\t');
            if (tab) *tab = 0;
            check[strcspn(check, "\r\n")] = 0;
            if (strcmp(check, url) == 0) {
                found = 1;
                continue;
            }
            fputs(line, out);
        }
        fclose(in);
    }
    if (!found) fprintf(out, "%s\t%s\n", url, title ? title : url);
    fclose(out);
    rename(temp_path, path);
    if (app.gui)
        gui_notify(app.gui, found ? "Bookmark removed" : "Bookmark added",
                   title ? title : url, GUI_NOTIFY_LOW);
    set_status(found ? "Bookmark removed" : "Bookmark added");
}

struct parsed_url {
    char scheme[16];
    char host[256];
    int port;
    char path[1024];
};

static int parse_url(const char *url, struct parsed_url *out) {
    const char *authority;
    const char *path;
    const char *colon;
    memset(out, 0, sizeof(*out));
    colon = strstr(url, "://");
    if (!colon) return -1;
    snprintf(out->scheme, sizeof(out->scheme), "%.*s",
             (int)(colon - url), url);
    authority = colon + 3;
    path = strchr(authority, '/');
    if (!path) path = authority + strlen(authority);
    {
        const char *port_colon = strchr(authority, ':');
        if (port_colon && port_colon < path) {
            snprintf(out->host, sizeof(out->host), "%.*s",
                     (int)(port_colon - authority), authority);
            out->port = atoi(port_colon + 1);
        } else {
            snprintf(out->host, sizeof(out->host), "%.*s",
                     (int)(path - authority), authority);
            out->port = strcmp(out->scheme, "https") == 0 ? 443 : 80;
        }
    }
    snprintf(out->path, sizeof(out->path), "%s", *path ? path : "/");
    return out->host[0] ? 0 : -1;
}

static int cache_lookup(const char *url, struct web_fetch_result *out) {
    for (int i = 0; i < app.cache_count; i++) {
        if (strcmp(app.cache[i].url, url) == 0) {
            out->data = malloc(app.cache[i].length + 1);
            if (!out->data) return -1;
            memcpy(out->data, app.cache[i].data, app.cache[i].length);
            out->data[app.cache[i].length] = 0;
            out->length = app.cache[i].length;
            copy_text(out->final_url, sizeof(out->final_url), url);
            copy_text(out->content_type, sizeof(out->content_type),
                      app.cache[i].content_type);
            out->status = app.cache[i].status;
            return 0;
        }
    }
    return -1;
}

static void cache_store(const char *url, struct web_fetch_result *result) {
    struct cache_entry *entry;
    if (result->length > 1024 * 1024) return;
    if (app.cache_count >= MAX_CACHE) {
        free(app.cache[0].url);
        free(app.cache[0].data);
        memmove(&app.cache[0], &app.cache[1],
                (MAX_CACHE - 1) * sizeof(app.cache[0]));
        app.cache_count--;
    }
    entry = &app.cache[app.cache_count++];
    entry->url = xstrdup(url);
    entry->data = malloc(result->length + 1);
    if (entry->data) {
        memcpy(entry->data, result->data, result->length);
        entry->data[result->length] = 0;
    }
    entry->length = result->length;
    copy_text(entry->content_type, sizeof(entry->content_type),
              result->content_type);
    entry->status = result->status;
}

static int read_file_url(const char *url, struct web_fetch_result *out) {
    const char *path = url + 7;
    FILE *file;
    long size;
    if (strncmp(path, "//", 2) == 0) path += 2;
    if (path[0] != '/') path--;
    file = fopen(path, "rb");
    if (!file) return -1;
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size < 0 || size > MAX_RESPONSE) {
        fclose(file);
        return -1;
    }
    out->data = malloc((size_t)size + 1);
    if (!out->data) {
        fclose(file);
        return -1;
    }
    out->length = fread(out->data, 1, (size_t)size, file);
    out->data[out->length] = 0;
    fclose(file);
    copy_text(out->final_url, sizeof(out->final_url), url);
    if (strstr(path, ".html") || strstr(path, ".htm"))
        copy_text(out->content_type, sizeof(out->content_type), "text/html");
    else if (strstr(path, ".css"))
        copy_text(out->content_type, sizeof(out->content_type), "text/css");
    else if (strstr(path, ".png"))
        copy_text(out->content_type, sizeof(out->content_type), "image/png");
    else if (strstr(path, ".jpg") || strstr(path, ".jpeg"))
        copy_text(out->content_type, sizeof(out->content_type), "image/jpeg");
    else
        copy_text(out->content_type, sizeof(out->content_type), "text/plain");
    out->status = 200;
    return 0;
}

static int fetch_once(const char *url, const char *method, const char *body,
                      struct web_fetch_result *out, char *redirect,
                      size_t redirect_cap, char *disposition,
                      size_t disposition_cap) {
    struct parsed_url parsed;
    struct addrinfo hints;
    struct addrinfo *addresses = NULL;
    char port_text[16];
    int fd = -1;
    struct japos_tls tls;
    int use_tls;
    char request[4096];
    int request_length;
    uint8_t *response = NULL;
    size_t response_length = 0;
    size_t response_capacity = 0;
    char *header_end;
    int status = 0;
    if (parse_url(url, &parsed) != 0) return -1;
    use_tls = strcmp(parsed.scheme, "https") == 0;
    if (!use_tls && strcmp(parsed.scheme, "http") != 0) return -1;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port_text, sizeof(port_text), "%d", parsed.port);
    if (getaddrinfo(parsed.host, port_text, &hints, &addresses) != 0)
        return -1;
    for (struct addrinfo *address = addresses; address;
         address = address->ai_next) {
        fd = socket(address->ai_family, address->ai_socktype,
                    address->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, address->ai_addr, address->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(addresses);
    if (fd < 0) return -1;
    memset(&tls, 0, sizeof(tls));
    if (use_tls) {
        struct japos_tls_options options;
        const char *ca_file = getenv("BROWSER_CA_FILE");
        memset(&options, 0, sizeof(options));
        options.ca_file = ca_file && ca_file[0] ? ca_file : NULL;
        options.server_name = parsed.host;
        options.alpn = "http/1.1";
        options.timeout_seconds = 10;
        if (japos_tls_client_connect(&tls, fd, &options) != 0) {
            close(fd);
            return -1;
        }
    }
    {
        char cookie_header[2048] = "";
        size_t cookie_pos = 0;
        for (int i = 0; i < app.cookie_count; i++) {
            if (strcmp(app.cookies[i].host, parsed.host) != 0) continue;
            if (strncmp(parsed.path, app.cookies[i].path,
                        strlen(app.cookies[i].path)) != 0) continue;
            cookie_pos += (size_t)snprintf(
                cookie_header + cookie_pos, sizeof(cookie_header) - cookie_pos,
                "%s%s=%s", cookie_pos ? "; " : "", app.cookies[i].name,
                app.cookies[i].value);
            if (cookie_pos >= sizeof(cookie_header) - 1) break;
        }
        request_length = snprintf(
            request, sizeof(request),
            "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: JapOS Browser/1.5\r\n"
            "Accept: text/html,application/xhtml+xml,text/css,image/png,"
            "image/jpeg,*/*\r\nAccept-Encoding: identity\r\n"
            "Connection: close\r\n%s%s%s",
            method, parsed.path, parsed.host,
            cookie_pos ? "Cookie: " : "", cookie_header,
            cookie_pos ? "\r\n" : "");
        if (body) {
            request_length += snprintf(
                request + request_length, sizeof(request) - request_length,
                "Content-Type: application/x-www-form-urlencoded\r\n"
                "Content-Length: %zu\r\n", strlen(body));
        }
        request_length += snprintf(request + request_length,
                                   sizeof(request) - request_length, "\r\n");
    }
    if (use_tls) {
        if (japos_tls_write(&tls, request, (size_t)request_length) < 0 ||
            (body && japos_tls_write(&tls, body, strlen(body)) < 0)) {
            japos_tls_close(&tls);
            close(fd);
            return -1;
        }
    } else {
        if (write(fd, request, (size_t)request_length) < 0 ||
            (body && write(fd, body, strlen(body)) < 0)) {
            close(fd);
            return -1;
        }
    }
    for (;;) {
        uint8_t chunk[8192];
        ssize_t count;
        struct pollfd poll_fd;
        poll_fd.fd = fd;
        poll_fd.events = POLLIN;
        poll_fd.revents = 0;
        if (!use_tls || japos_tls_pending(&tls) == 0) {
            int ready = poll(&poll_fd, 1, 10000);
            if (ready <= 0) break;
        }
        count = use_tls ? japos_tls_read(&tls, chunk, sizeof(chunk)) :
                          read(fd, chunk, sizeof(chunk));
        if (count <= 0) break;
        if (response_length + (size_t)count > MAX_RESPONSE) break;
        if (response_length + (size_t)count + 1 > response_capacity) {
            size_t capacity = response_capacity ? response_capacity * 2 : 65536;
            uint8_t *grown;
            while (capacity < response_length + (size_t)count + 1)
                capacity *= 2;
            grown = realloc(response, capacity);
            if (!grown) break;
            response = grown;
            response_capacity = capacity;
        }
        memcpy(response + response_length, chunk, (size_t)count);
        response_length += (size_t)count;
    }
    if (use_tls) japos_tls_close(&tls);
    close(fd);
    if (!response || response_length == 0) {
        free(response);
        return -1;
    }
    response[response_length] = 0;
    header_end = strstr((char *)response, "\r\n\r\n");
    if (!header_end) {
        free(response);
        return -1;
    }
    sscanf((char *)response, "HTTP/%*s %d", &status);
    out->status = status;
    copy_text(out->final_url, sizeof(out->final_url), url);
    copy_text(out->content_type, sizeof(out->content_type), "text/html");
    redirect[0] = 0;
    disposition[0] = 0;
    {
        char *headers = strndup((char *)response,
                                (size_t)(header_end - (char *)response));
        char *save = NULL;
        char *line;
        int chunked = 0;
        long content_length = -1;
        for (line = strtok_r(headers, "\r\n", &save); line;
             line = strtok_r(NULL, "\r\n", &save)) {
            char *colon = strchr(line, ':');
            char *value;
            if (!colon) continue;
            *colon = 0;
            value = colon + 1;
            while (*value == ' ') value++;
            if (strcasecmp(line, "Content-Type") == 0)
                copy_text(out->content_type, sizeof(out->content_type), value);
            else if (strcasecmp(line, "Location") == 0)
                copy_text(redirect, redirect_cap, value);
            else if (strcasecmp(line, "Content-Disposition") == 0)
                copy_text(disposition, disposition_cap, value);
            else if (strcasecmp(line, "Set-Cookie") == 0)
                store_cookie(parsed.host, value);
            else if (strcasecmp(line, "Transfer-Encoding") == 0 &&
                     strstr(value, "chunked"))
                chunked = 1;
            else if (strcasecmp(line, "Content-Length") == 0)
                content_length = atol(value);
        }
        {
            uint8_t *body_data = (uint8_t *)header_end + 4;
            size_t body_length = response_length -
                                 (size_t)(body_data - response);
            if (chunked) {
                uint8_t *decoded = malloc(body_length + 1);
                size_t decoded_length = 0;
                size_t pos = 0;
                if (!decoded) {
                    free(headers);
                    free(response);
                    return -1;
                }
                while (pos < body_length) {
                    char size_text[32];
                    size_t line_length = 0;
                    long chunk_size;
                    while (pos + line_length < body_length &&
                           body_data[pos + line_length] != '\r' &&
                           line_length < sizeof(size_text) - 1) {
                        size_text[line_length] =
                            (char)body_data[pos + line_length];
                        line_length++;
                    }
                    size_text[line_length] = 0;
                    chunk_size = strtol(size_text, NULL, 16);
                    pos += line_length + 2;
                    if (chunk_size <= 0) break;
                    if (pos + (size_t)chunk_size > body_length)
                        chunk_size = (long)(body_length - pos);
                    memcpy(decoded + decoded_length, body_data + pos,
                           (size_t)chunk_size);
                    decoded_length += (size_t)chunk_size;
                    pos += (size_t)chunk_size + 2;
                }
                decoded[decoded_length] = 0;
                out->data = decoded;
                out->length = decoded_length;
            } else {
                if (content_length >= 0 &&
                    (size_t)content_length < body_length)
                    body_length = (size_t)content_length;
                out->data = malloc(body_length + 1);
                if (!out->data) {
                    free(headers);
                    free(response);
                    return -1;
                }
                memcpy(out->data, body_data, body_length);
                out->data[body_length] = 0;
                out->length = body_length;
            }
        }
        free(headers);
    }
    free(response);
    return 0;
}

static int host_fetch(void *userdata, const char *url, const char *method,
                      const char *body, struct web_fetch_result *out) {
    char current[1024];
    char current_method[8];
    const char *current_body = body;
    (void)userdata;
    memset(out, 0, sizeof(*out));
    copy_text(current, sizeof(current), url);
    copy_text(current_method, sizeof(current_method), method);
    if (strncmp(current, "file:", 5) == 0)
        return read_file_url(current, out);
    if (strcmp(current_method, "GET") == 0 &&
        cache_lookup(current, out) == 0)
        return 0;
    for (int redirect_count = 0; redirect_count < 10; redirect_count++) {
        char redirect[1024];
        char disposition[512];
        if (fetch_once(current, current_method, current_body, out,
                       redirect, sizeof(redirect), disposition,
                       sizeof(disposition)) != 0)
            return -1;
        if ((out->status == 301 || out->status == 302 || out->status == 303 ||
             out->status == 307 || out->status == 308) && redirect[0]) {
            char *resolved = web_resolve_url(current, redirect);
            if (!resolved) return -1;
            copy_text(current, sizeof(current), resolved);
            free(resolved);
            {
                int redirect_status = out->status;
                free(out->data);
                memset(out, 0, sizeof(*out));
                if (redirect_status == 303) {
                    copy_text(current_method, sizeof(current_method), "GET");
                    current_body = NULL;
                }
            }
            continue;
        }
        copy_text(out->final_url, sizeof(out->final_url), current);
        copy_text(out->disposition, sizeof(out->disposition), disposition);
        if (strcmp(current_method, "GET") == 0 && out->status == 200)
            cache_store(current, out);
        return 0;
    }
    return -1;
}

static void host_alert(void *userdata, const char *message) {
    (void)userdata;
    set_status(message);
    if (app.gui) gui_notify(app.gui, "Browser", message, GUI_NOTIFY_NORMAL);
}

static void host_log(void *userdata, const char *message) {
    (void)userdata;
    fprintf(stderr, "browser: %s\n", message);
    set_status(message);
}

static void host_navigate(void *userdata, const char *url) {
    (void)userdata;
    (void)url;
}

static struct tab *active_tab(void) {
    return &app.tabs[app.active_tab];
}

static char *normalize_address(const char *text) {
    char *trimmed;
    char buffer[1200];
    int has_dot = 0;
    int has_space = 0;
    while (*text && isspace((unsigned char)*text)) text++;
    trimmed = xstrdup(text);
    if (!trimmed) return NULL;
    {
        size_t length = strlen(trimmed);
        while (length > 0 && isspace((unsigned char)trimmed[length - 1]))
            trimmed[--length] = 0;
    }
    if (trimmed[0] == 0 || strcmp(trimmed, "home") == 0) {
        free(trimmed);
        return xstrdup(cfg_home);
    }
    if (strstr(trimmed, "://") || strncmp(trimmed, "about:", 6) == 0 ||
        strncmp(trimmed, "file:", 5) == 0)
        return trimmed;
    for (char *p = trimmed; *p; p++) {
        if (*p == '.') has_dot = 1;
        if (isspace((unsigned char)*p)) has_space = 1;
    }
    if (!has_dot || has_space) {
        char *encoded = web_url_encode(trimmed);
        snprintf(buffer, sizeof(buffer), "%s%s", cfg_search,
                 encoded ? encoded : trimmed);
        free(encoded);
        free(trimmed);
        return xstrdup(buffer);
    }
    if (strncmp(trimmed, "localhost", 9) == 0 ||
        isdigit((unsigned char)trimmed[0]))
        snprintf(buffer, sizeof(buffer), "http://%s", trimmed);
    else
        snprintf(buffer, sizeof(buffer), "https://%s", trimmed);
    free(trimmed);
    return xstrdup(buffer);
}

static char *escape_html(const char *text) {
    size_t cap = strlen(text) * 6 + 1;
    char *out = malloc(cap);
    size_t pos = 0;
    if (!out) return xstrdup("");
    for (size_t i = 0; text[i]; i++) {
        const char *replacement = NULL;
        if (text[i] == '&') replacement = "&amp;";
        else if (text[i] == '<') replacement = "&lt;";
        else if (text[i] == '>') replacement = "&gt;";
        else if (text[i] == '"') replacement = "&quot;";
        if (replacement) {
            size_t length = strlen(replacement);
            memcpy(out + pos, replacement, length);
            pos += length;
        } else {
            out[pos++] = text[i];
        }
    }
    out[pos] = 0;
    return out;
}

static void append_text(char **buffer, size_t *length, size_t *capacity,
                        const char *text) {
    size_t needed = *length + strlen(text) + 1;
    if (needed > *capacity) {
        size_t grown_capacity = *capacity ? *capacity * 2 : 4096;
        char *grown;
        while (grown_capacity < needed) grown_capacity *= 2;
        grown = realloc(*buffer, grown_capacity);
        if (!grown) return;
        *buffer = grown;
        *capacity = grown_capacity;
    }
    memcpy(*buffer + *length, text, strlen(text) + 1);
    *length += strlen(text);
}

static void append_link_list(char **html, size_t *length, size_t *capacity,
                             const char *filename, int limit, int reverse) {
    char dir[512];
    char path[640];
    FILE *file;
    char *lines[256];
    int count = 0;
    browser_paths(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s", dir, filename);
    file = fopen(path, "r");
    if (!file) {
        append_text(html, length, capacity, "<p class=\"muted\">None yet.</p>");
        return;
    }
    {
        char line[1400];
        while (fgets(line, sizeof(line), file) && count < 256) {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0]) lines[count++] = xstrdup(line);
        }
    }
    fclose(file);
    if (count == 0) {
        append_text(html, length, capacity, "<p class=\"muted\">None yet.</p>");
        return;
    }
    append_text(html, length, capacity, "<ul>");
    {
        int shown = 0;
        for (int index = 0; index < count && shown < limit; index++) {
            int i = reverse ? count - 1 - index : index;
            char *tab = strchr(lines[i], '\t');
            char *url;
            char *title;
            char *escaped_url;
            char *escaped_title;
            char item[3000];
            if (tab) *tab = 0;
            url = lines[i];
            title = tab ? tab + 1 : lines[i];
            escaped_url = escape_html(url);
            escaped_title = escape_html(title[0] ? title : url);
            snprintf(item, sizeof(item),
                     "<li><a href=\"%s\">%s</a> <span class=\"muted\">%s</span></li>",
                     escaped_url, escaped_title, escaped_url);
            append_text(html, length, capacity, item);
            free(escaped_url);
            free(escaped_title);
            shown++;
        }
    }
    append_text(html, length, capacity, "</ul>");
    for (int i = 0; i < count; i++) free(lines[i]);
}

static char *home_page_html(void) {
    char *html = NULL;
    size_t length = 0;
    size_t capacity = 0;
    append_text(&html, &length, &capacity,
        "<!DOCTYPE html><html><head><title>JapOS Browser</title><style>"
        "body{margin:28px} .hero{background:#1d4ed8;color:#ffffff;padding:28px;"
        "border-radius:12px} .hero h1{color:#ffffff;margin:0} "
        ".card{background:#f1f5f9;color:#111827;padding:18px;margin:18px 0;border-radius:10px} "
        ".muted{color:#64748b} a{color:#1d4ed8} li{margin:8px 0}"
        "</style></head><body>"
        "<div class=\"hero\"><h1>JapOS Browser</h1>"
        "<p>Web pages, JavaScript, downloads and bookmarks, right on JapOS.</p></div>"
        "<div class=\"card\"><h2>Start</h2><ul>"
        "<li><a href=\"https://example.com/\">Example Domain</a></li>"
        "<li><a href=\"https://en.wikipedia.org/wiki/Operating_system\">"
        "Operating system on Wikipedia</a></li>"
        "<li><a href=\"https://antoniokiddev90.github.io/JapOS-repo/\">"
        "JapOS package repository</a></li></ul></div>"
        "<div class=\"card\"><h2>Bookmarks</h2>");
    append_link_list(&html, &length, &capacity, "bookmarks.txt", 20, 0);
    append_text(&html, &length, &capacity,
                "</div><div class=\"card\"><h2>Recent history</h2>");
    append_link_list(&html, &length, &capacity, "history.txt", 12, 1);
    append_text(&html, &length, &capacity,
                "</div><p class=\"muted\">Type an address or search above. "
                "Ctrl+T opens a tab, Ctrl+L focuses the address bar.</p>"
                "</body></html>");
    return html;
}

static char *error_page_html(const char *url, const char *message) {
    char *escaped_url = escape_html(url);
    char *escaped_message = escape_html(message);
    char *html = malloc(strlen(escaped_url) + strlen(escaped_message) + 1024);
    if (html) {
        snprintf(html, strlen(escaped_url) + strlen(escaped_message) + 1024,
                 "<!DOCTYPE html><html><head><title>Page unavailable</title>"
                 "<style>body{margin:36px}.card{background:#fef2f2;color:#111827;"
                 "border:1px solid #fecaca;padding:24px;border-radius:10px}"
                 "h1{color:#b91c1c}.muted{color:#64748b}</style></head><body>"
                 "<div class=\"card\"><h1>Page unavailable</h1>"
                 "<p>%s</p><p class=\"muted\">%s</p>"
                 "<p>Check the address and network, then reload. "
                 "HTTPS certificates are verified; a private test server "
                 "needs BROWSER_CA_FILE set to its CA.</p></div></body></html>",
                 escaped_message, escaped_url);
    }
    free(escaped_url);
    free(escaped_message);
    return html;
}

static int looks_like_download(const char *url, const char *content_type,
                               const char *disposition) {
    if (disposition && strstr(disposition, "attachment")) return 1;
    if (!content_type) return 0;
    if (strstr(content_type, "text/html") ||
        strstr(content_type, "text/css") ||
        strstr(content_type, "javascript") ||
        strstr(content_type, "image/") ||
        strstr(content_type, "text/plain"))
        return 0;
    (void)url;
    return 1;
}

static void save_download(const char *url, struct web_fetch_result *result) {
    const char *home = getenv("HOME");
    char dir[640];
    char path[900];
    const char *name = strrchr(url, '/');
    char filename[256];
    FILE *file;
    if (!home || !home[0]) home = "/root";
    snprintf(dir, sizeof(dir), "%s/Downloads", home);
    ensure_dir(dir);
    name = name ? name + 1 : "download";
    copy_text(filename, sizeof(filename), name);
    {
        const char *given = strstr(result->disposition, "filename=");
        if (given) {
            given += 9;
            if (*given == '"') given++;
            copy_text(filename, sizeof(filename), given);
            filename[strcspn(filename, "\";")] = 0;
        }
    }
    filename[strcspn(filename, "?#")] = 0;
    if (filename[0] == 0) copy_text(filename, sizeof(filename), "download.bin");
    snprintf(path, sizeof(path), "%s/%s", dir, filename);
    file = fopen(path, "wb");
    if (!file) {
        set_status("Download failed: cannot create file");
        return;
    }
    fwrite(result->data, 1, result->length, file);
    fclose(file);
    {
        char message[700];
        snprintf(message, sizeof(message), "Saved to %s", path);
        set_status(message);
        if (app.gui)
            gui_notify(app.gui, "Download complete", path, GUI_NOTIFY_NORMAL);
        if (app.gui) gui_clipboard_set_files(app.gui, path);
    }
}

static void tab_set_document(struct tab *tab, const char *url,
                             const char *html, size_t length) {
    if (tab->doc) web_doc_free(tab->doc);
    tab->doc = web_doc_parse(&host, url, html, length, app.dark);
    free(tab->url);
    free(tab->title);
    tab->url = xstrdup(url);
    tab->title = xstrdup(tab->doc ? web_doc_title(tab->doc) : "Untitled");
    tab->scroll_y = 0;
    tab->scroll_target = 0;
    if (tab->doc) {
        const char *fragment = strchr(url, '#');
        web_doc_layout(tab->doc, app.width - 18);
        if (fragment && fragment[1]) {
            int anchor_y = web_doc_anchor_y(tab->doc, fragment + 1);
            if (anchor_y > 0) {
                tab->scroll_y = anchor_y;
                tab->scroll_target = anchor_y;
            }
        }
    }
}

static void navigate_tab(struct tab *tab, const char *url,
                         const char *method, const char *body,
                         int record_history);

static void navigate_tab(struct tab *tab, const char *url,
                         const char *method, const char *body,
                         int record_history) {
    char loading[1100];
    snprintf(loading, sizeof(loading), "Loading %s", url);
    set_status(loading);
    if (app.gui && tab == active_tab()) {
        extern void paint_browser(void);
        paint_browser();
        gui_present(app.gui, app.window);
    }
    if (strcmp(url, "about:home") == 0) {
        char *html = home_page_html();
        tab_set_document(tab, url, html, strlen(html));
        free(html);
        set_status("Ready");
    } else {
        struct web_fetch_result result;
        memset(&result, 0, sizeof(result));
        if (host_fetch(NULL, url, method, body, &result) != 0) {
            char *html = error_page_html(
                url, strncmp(url, "file:", 5) == 0 ?
                     "The local page could not be opened. "
                     "Check that the file exists in the system." :
                     "The browser could not load this address. "
                     "DNS, connection or TLS verification failed.");
            tab_set_document(tab, url, html, strlen(html));
            free(html);
            set_status("Load failed");
        } else if (looks_like_download(result.final_url,
                                       result.content_type,
                                       result.disposition)) {
            save_download(result.final_url, &result);
            free(result.data);
            if (!tab->doc) {
                char *html = home_page_html();
                tab_set_document(tab, "about:home", html, strlen(html));
                free(html);
            }
            app.needs_paint = 1;
            return;
        } else {
            const char *html = (const char *)result.data;
            char *plain = NULL;
            if (strstr(result.content_type, "text/plain") &&
                !strstr(html, "<html")) {
                char *escaped = escape_html(html);
                plain = malloc(strlen(escaped) + 256);
                snprintf(plain, strlen(escaped) + 256,
                         "<html><head><title>%s</title></head><body><pre>%s"
                         "</pre></body></html>", result.final_url, escaped);
                free(escaped);
                html = plain;
            }
            tab_set_document(tab, result.final_url, html,
                             plain ? strlen(plain) : result.length);
            free(plain);
            free(result.data);
            if (result.status >= 400) {
                char message[128];
                snprintf(message, sizeof(message), "Server returned %d",
                         result.status);
                set_status(message);
            } else {
                set_status("Ready");
            }
        }
    }
    if (record_history) {
        if (tab->history_pos < tab->history_count - 1) {
            for (int i = tab->history_pos + 1; i < tab->history_count; i++)
                free(tab->history[i]);
            tab->history_count = tab->history_pos + 1;
        }
        if (tab->history_count >= MAX_HISTORY) {
            free(tab->history[0]);
            memmove(&tab->history[0], &tab->history[1],
                    (MAX_HISTORY - 1) * sizeof(char *));
            tab->history_count--;
        }
        tab->history[tab->history_count++] = xstrdup(tab->url);
        tab->history_pos = tab->history_count - 1;
        append_history_file(tab->url, tab->title);
    }
    if (tab == active_tab()) {
        copy_text(app.address, sizeof(app.address), tab->url);
        app.address_cursor = (int)strlen(app.address);
    }
    app.needs_paint = 1;
}

static void new_tab(const char *url) {
    struct tab *tab;
    if (app.tab_count >= MAX_TABS) {
        set_status("Tab limit reached");
        return;
    }
    tab = &app.tabs[app.tab_count];
    memset(tab, 0, sizeof(*tab));
    tab->history_pos = -1;
    app.active_tab = app.tab_count;
    app.tab_count++;
    navigate_tab(tab, url, "GET", NULL, 1);
}

static void close_tab(int index) {
    struct tab *tab;
    if (app.tab_count <= 1) {
        app.running = 0;
        return;
    }
    tab = &app.tabs[index];
    if (tab->doc) web_doc_free(tab->doc);
    free(tab->url);
    free(tab->title);
    for (int i = 0; i < tab->history_count; i++) free(tab->history[i]);
    memmove(&app.tabs[index], &app.tabs[index + 1],
            (size_t)(app.tab_count - index - 1) * sizeof(struct tab));
    app.tab_count--;
    if (app.active_tab >= app.tab_count) app.active_tab = app.tab_count - 1;
    copy_text(app.address, sizeof(app.address), active_tab()->url);
    app.needs_paint = 1;
}

static void switch_tab(int index) {
    if (index < 0 || index >= app.tab_count) return;
    app.active_tab = index;
    copy_text(app.address, sizeof(app.address), active_tab()->url);
    app.address_cursor = (int)strlen(app.address);
    app.address_focused = 0;
    app.needs_paint = 1;
}

struct palette {
    gui_color_t chrome;
    gui_color_t chrome_alt;
    gui_color_t ink;
    gui_color_t muted;
    gui_color_t border;
    gui_color_t accent;
    gui_color_t field;
};

static struct palette palette(void) {
    struct palette colors;
    if (app.dark) {
        colors.chrome = GUI_RGB(30, 41, 59);
        colors.chrome_alt = GUI_RGB(15, 23, 42);
        colors.ink = GUI_RGB(226, 232, 240);
        colors.muted = GUI_RGB(148, 163, 184);
        colors.border = GUI_RGB(71, 85, 105);
        colors.accent = GUI_RGB(96, 165, 250);
        colors.field = GUI_RGB(15, 23, 42);
    } else {
        colors.chrome = GUI_RGB(241, 245, 249);
        colors.chrome_alt = GUI_RGB(226, 232, 240);
        colors.ink = GUI_RGB(17, 24, 39);
        colors.muted = GUI_RGB(100, 116, 139);
        colors.border = GUI_RGB(203, 213, 225);
        colors.accent = GUI_RGB(47, 111, 237);
        colors.field = GUI_RGB(255, 255, 255);
    }
    return colors;
}

static void draw_button(int x, int y, int width, const char *label,
                        int enabled, int active) {
    struct palette colors = palette();
    gui_color_t background = active ? colors.accent : colors.field;
    gui_color_t ink = !enabled ? colors.muted :
                       active ? GUI_WHITE : colors.ink;
    int text_width = (int)strlen(label) * 8;
    gui_round_rect(app.gui, app.window, x, y, width, 34, 8,
                   background, colors.border);
    gui_text(app.gui, app.window, x + (width - text_width) / 2, y + 9, 1,
             ink, label);
}

void paint_browser(void) {
    struct palette colors = palette();
    struct tab *tab = active_tab();
    int page_y = TAB_BAR_H + TOOLBAR_H;
    int page_height = app.height - page_y - STATUS_H;
    int tab_width;
    gui_begin_batch(app.gui);
    gui_fill_rect(app.gui, app.window, 0, 0, app.width, app.height,
                  colors.chrome);
    tab_width = (app.width - 56) / (app.tab_count > 0 ? app.tab_count : 1);
    if (tab_width > 210) tab_width = 210;
    for (int i = 0; i < app.tab_count; i++) {
        int x = 8 + i * (tab_width + 4);
        int active = i == app.active_tab;
        char label[64];
        snprintf(label, sizeof(label), "%.24s",
                 app.tabs[i].title ? app.tabs[i].title : "Tab");
        gui_round_rect(app.gui, app.window, x, 5, tab_width, 31, 8,
                       active ? colors.field : colors.chrome_alt,
                       colors.border);
        gui_text(app.gui, app.window, x + 10, 13, 1,
                 active ? colors.ink : colors.muted, label);
        gui_text(app.gui, app.window, x + tab_width - 20, 13, 1,
                 colors.muted, "x");
    }
    draw_button(8 + app.tab_count * (tab_width + 4), 5, 36, "+", 1, 0);
    gui_fill_rect(app.gui, app.window, 0, TAB_BAR_H, app.width, TOOLBAR_H,
                  colors.chrome);
    draw_button(8, TAB_BAR_H + 7, 38, "<", tab->history_pos > 0, 0);
    draw_button(50, TAB_BAR_H + 7, 38, ">",
                tab->history_pos < tab->history_count - 1, 0);
    draw_button(92, TAB_BAR_H + 7, 38, "R", 1, 0);
    draw_button(134, TAB_BAR_H + 7, 38, "H", 1, 0);
    {
        int address_x = 180;
        int address_width = app.width - address_x - 96;
        const char *shown = app.address;
        int max_chars = (address_width - 24) / 8;
        char clipped[160];
        gui_round_rect(app.gui, app.window, address_x, TAB_BAR_H + 7,
                       address_width, 34, 9, colors.field,
                       app.address_focused ? colors.accent : colors.border);
        if ((int)strlen(shown) > max_chars)
            shown += strlen(shown) - max_chars;
        snprintf(clipped, sizeof(clipped), "%s", shown);
        gui_text(app.gui, app.window, address_x + 12, TAB_BAR_H + 16, 1,
                 colors.ink, clipped);
        if (app.address_focused) {
            int caret = address_x + 14 +
                        (int)strlen(clipped) * 8;
            if (caret > address_x + address_width - 10)
                caret = address_x + address_width - 10;
            gui_fill_rect(app.gui, app.window, caret, TAB_BAR_H + 14, 2, 20,
                          colors.accent);
        }
    }
    draw_button(app.width - 88, TAB_BAR_H + 7, 38, "*",
                1, is_bookmarked(tab->url ? tab->url : ""));
    draw_button(app.width - 46, TAB_BAR_H + 7, 38, "Go", 1, 0);
    if (tab->doc) {
        web_doc_paint(tab->doc, app.gui, app.window, 0, page_y,
                      app.width - 18, page_height, tab->scroll_y);
        {
            int document_height = web_doc_height(tab->doc);
            int track_x = app.width - 16;
            gui_fill_rect(app.gui, app.window, track_x, page_y, 14,
                          page_height, colors.chrome_alt);
            if (document_height > page_height) {
                int thumb_height = page_height * page_height / document_height;
                int thumb_y;
                if (thumb_height < 36) thumb_height = 36;
                thumb_y = page_y + (page_height - thumb_height) *
                          tab->scroll_y / (document_height - page_height);
                gui_round_rect(app.gui, app.window, track_x + 2, thumb_y,
                               10, thumb_height, 5, colors.muted,
                               colors.muted);
            }
        }
    }
    gui_fill_rect(app.gui, app.window, 0, app.height - STATUS_H,
                  app.width, STATUS_H, colors.chrome);
    gui_text(app.gui, app.window, 10, app.height - STATUS_H + 5, 1,
             colors.muted,
             app.hover_url[0] ? app.hover_url : app.status);
    gui_end_batch(app.gui);
    app.needs_paint = 0;
}

static void clamp_scroll(struct tab *tab) {
    int page_height = app.height - TAB_BAR_H - TOOLBAR_H - STATUS_H;
    int max_scroll = tab->doc ? web_doc_height(tab->doc) - page_height : 0;
    if (max_scroll < 0) max_scroll = 0;
    if (tab->scroll_target < 0) tab->scroll_target = 0;
    if (tab->scroll_target > max_scroll) tab->scroll_target = max_scroll;
    if (tab->scroll_y < 0) tab->scroll_y = 0;
    if (tab->scroll_y > max_scroll) tab->scroll_y = max_scroll;
}

static void go_address(void) {
    char *url = normalize_address(app.address);
    if (!url) return;
    app.address_focused = 0;
    navigate_tab(active_tab(), url, "GET", NULL, 1);
    free(url);
}

static void handle_action(struct web_action *action) {
    if (action->kind == WEB_ACTION_LINK) {
        navigate_tab(active_tab(), action->url, "GET", NULL, 1);
    } else if (action->kind == WEB_ACTION_FORM) {
        navigate_tab(active_tab(), action->url, action->method,
                     action->body, 1);
    } else if (action->kind == WEB_ACTION_CHANGED ||
               action->kind == WEB_ACTION_FOCUS) {
        if (active_tab()->doc) {
            web_doc_layout(active_tab()->doc, app.width - 18);
            clamp_scroll(active_tab());
        }
        app.needs_paint = 1;
    }
    web_action_clear(action);
}

static void handle_click(int x, int y, int button) {
    struct tab *tab = active_tab();
    int tab_width = (app.width - 56) / (app.tab_count > 0 ? app.tab_count : 1);
    if (tab_width > 210) tab_width = 210;
    if (y < TAB_BAR_H) {
        for (int i = 0; i < app.tab_count; i++) {
            int tab_x = 8 + i * (tab_width + 4);
            if (x >= tab_x && x < tab_x + tab_width) {
                if (x >= tab_x + tab_width - 26) close_tab(i);
                else switch_tab(i);
                return;
            }
        }
        if (x >= 8 + app.tab_count * (tab_width + 4) &&
            x < 44 + app.tab_count * (tab_width + 4))
            new_tab(cfg_home);
        return;
    }
    if (y < TAB_BAR_H + TOOLBAR_H) {
        if (x >= 8 && x < 46) {
            if (tab->history_pos > 0) {
                tab->history_pos--;
                navigate_tab(tab, tab->history[tab->history_pos],
                             "GET", NULL, 0);
                copy_text(app.address, sizeof(app.address), tab->url);
            }
        } else if (x >= 50 && x < 88) {
            if (tab->history_pos < tab->history_count - 1) {
                tab->history_pos++;
                navigate_tab(tab, tab->history[tab->history_pos],
                             "GET", NULL, 0);
                copy_text(app.address, sizeof(app.address), tab->url);
            }
        } else if (x >= 92 && x < 130) {
            navigate_tab(tab, tab->url, "GET", NULL, 0);
        } else if (x >= 134 && x < 172) {
            navigate_tab(tab, cfg_home, "GET", NULL, 1);
        } else if (x >= app.width - 88 && x < app.width - 50) {
            toggle_bookmark(tab->url, tab->title);
        } else if (x >= app.width - 46) {
            go_address();
        } else {
            app.address_focused = 1;
            app.address_cursor = (int)strlen(app.address);
        }
        app.needs_paint = 1;
        return;
    }
    app.address_focused = 0;
    if (x >= app.width - 18) {
        app.scrollbar_drag = 1;
        return;
    }
    if (button == GUI_MOUSE_RIGHT) {
        char hover[1024];
        if (tab->doc &&
            web_doc_hover(tab->doc, x, y - TAB_BAR_H - TOOLBAR_H +
                          tab->scroll_y, hover, sizeof(hover))) {
            gui_clipboard_set_text(app.gui, hover);
            gui_notify(app.gui, "Link copied", hover, GUI_NOTIFY_LOW);
            set_status("Link copied to clipboard");
        }
        return;
    }
    if (tab->doc) {
        struct web_action action;
        if (web_doc_click(tab->doc, x,
                          y - TAB_BAR_H - TOOLBAR_H + tab->scroll_y,
                          &action))
            handle_action(&action);
        else
            web_action_clear(&action);
    }
    app.needs_paint = 1;
}

static void handle_key(int key) {
    struct tab *tab = active_tab();
    if (app.address_focused) {
        size_t length = strlen(app.address);
        if (key == GUI_KEY_ENTER) {
            go_address();
        } else if (key == GUI_KEY_ESCAPE) {
            app.address_focused = 0;
            copy_text(app.address, sizeof(app.address), tab->url);
        } else if (key == GUI_KEY_BACKSPACE && length > 0) {
            app.address[length - 1] = 0;
        } else if (key == 22) {
            char *text = gui_clipboard_get_text(app.gui);
            if (text) {
                copy_text(app.address, sizeof(app.address), text);
                free(text);
            }
        } else if (key >= 32 && key < 127 && length < sizeof(app.address) - 1) {
            app.address[length] = (char)key;
            app.address[length + 1] = 0;
        }
        app.needs_paint = 1;
        return;
    }
    if (key == 20) {
        new_tab(cfg_home);
        return;
    }
    if (key == 23) {
        close_tab(app.active_tab);
        return;
    }
    if (key == 12) {
        app.address_focused = 1;
        app.needs_paint = 1;
        return;
    }
    if (key == 18) {
        navigate_tab(tab, tab->url, "GET", NULL, 0);
        return;
    }
    if (key == 4) {
        toggle_bookmark(tab->url, tab->title);
        app.needs_paint = 1;
        return;
    }
    if (key == 3) {
        char *text = tab->doc ? web_doc_selected_text(tab->doc) :
                                xstrdup(tab->url);
        gui_clipboard_set_text(app.gui, text);
        free(text);
        set_status("Copied to clipboard");
        return;
    }
    if (tab->doc && web_doc_has_focus(tab->doc)) {
        struct web_action action;
        if (web_doc_key(tab->doc, key, &action)) {
            handle_action(&action);
            return;
        }
        web_action_clear(&action);
    }
    if (key == GUI_KEY_PAGE_DOWN || key == ' ') {
        tab->scroll_target += app.height - TAB_BAR_H - TOOLBAR_H - STATUS_H - 60;
    } else if (key == GUI_KEY_PAGE_UP) {
        tab->scroll_target -= app.height - TAB_BAR_H - TOOLBAR_H - STATUS_H - 60;
    } else if (key == GUI_KEY_DOWN) {
        tab->scroll_target += 48;
    } else if (key == GUI_KEY_UP) {
        tab->scroll_target -= 48;
    } else if (key == GUI_KEY_HOME) {
        tab->scroll_target = 0;
    } else if (key == GUI_KEY_END) {
        tab->scroll_target = tab->doc ? web_doc_height(tab->doc) : 0;
    }
    clamp_scroll(tab);
    app.needs_paint = 1;
}

static void load_theme(void) {
    struct japos_config config;
    japos_config_defaults(&config);
    japos_config_load(NULL, &config);
    app.dark = strcmp(config.desktop_theme, "dark") == 0;
    app.font_scale = config.desktop_font_scale;
}

static void load_browser_config(void) {
    FILE *file = fopen("/etc/browser/browser.conf", "r");
    char line[1200];
    if (!file) return;
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "home=", 5) == 0 && line[5])
            copy_text(cfg_home, sizeof(cfg_home), line + 5);
        else if (strncmp(line, "search=", 7) == 0 && line[7])
            copy_text(cfg_search, sizeof(cfg_search), line + 7);
    }
    fclose(file);
}

static int dump_mode(const char *url) {
    char *normalized = normalize_address(url);
    struct web_fetch_result result;
    struct web_doc *doc;
    memset(&result, 0, sizeof(result));
    load_cookies();
    if (!normalized || host_fetch(NULL, normalized, "GET", NULL, &result) != 0) {
        fprintf(stderr, "browser: cannot load %s\n", url);
        free(normalized);
        return 1;
    }
    doc = web_doc_parse(&host, result.final_url,
                        (const char *)result.data, result.length, 0);
    if (!doc) return 1;
    web_doc_layout(doc, 942);
    printf("title: %s\nurl: %s\nstatus: %d\nheight: %d\n",
           web_doc_title(doc), web_doc_url(doc), result.status,
           web_doc_height(doc));
    web_doc_free(doc);
    free(result.data);
    free(normalized);
    return 0;
}

int main(int argc, char **argv) {
    const char *start_url = NULL;
    host.userdata = NULL;
    host.fetch = host_fetch;
    host.navigate = host_navigate;
    host.alert = host_alert;
    host.log = host_log;
    if (argc >= 2 && strcmp(argv[1], "--help") == 0) {
        printf("Usage: browser [--dump URL] [URL]\n");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
        printf("JapOS Browser 1.5 (QuickJS 2026-06-04)\n");
        return 0;
    }
    if (argc >= 3 && strcmp(argv[1], "--dump") == 0)
        return dump_mode(argv[2]);
    load_browser_config();
    if (argc >= 2) start_url = argv[1];
    if (!start_url) start_url = cfg_home;
    memset(&app, 0, sizeof(app));
    app.width = WIN_W;
    app.height = WIN_H;
    app.running = 1;
    load_theme();
    load_cookies();
    app.gui = gui_connect("browser");
    if (!app.gui) {
        fprintf(stderr, "browser: start the window manager first with ui\n");
        return 1;
    }
    app.window = gui_create_window(app.gui, "Browser", WIN_W, WIN_H,
                                   "browser");
    if (app.window < 0) {
        fprintf(stderr, "browser: cannot create window\n");
        gui_disconnect(app.gui);
        return 1;
    }
    {
        char *normalized = normalize_address(start_url);
        new_tab(normalized ? normalized : "about:home");
        free(normalized);
    }
    paint_browser();
    gui_present(app.gui, app.window);
    while (app.running) {
        struct gui_event event;
        int status = gui_poll_event(app.gui, &event, 16);
        struct tab *tab = active_tab();
        if (status > 0) {
            if (event.type == GUI_EV_CLOSE ||
                event.type == GUI_EV_DISCONNECTED) {
                app.running = 0;
            } else if (event.type == GUI_EV_MOUSE) {
                app.mouse_x = event.x;
                app.mouse_y = event.y;
                if (event.wheel != 0 &&
                    event.y >= TAB_BAR_H + TOOLBAR_H) {
                    tab->scroll_target += event.wheel * 72;
                    clamp_scroll(tab);
                    app.needs_paint = 1;
                }
                if (event.kind == GUI_MOUSE_DOWN) {
                    app.mouse_down = event.buttons;
                    app.down_x = event.x;
                    app.down_y = event.y;
                    app.drag_started = 0;
                    handle_click(event.x, event.y, event.buttons);
                } else if (event.kind == GUI_MOUSE_UP) {
                    app.mouse_down = 0;
                    app.scrollbar_drag = 0;
                } else if (event.kind == GUI_MOUSE_MOVE) {
                    if (app.scrollbar_drag && tab->doc) {
                        int page_height = app.height - TAB_BAR_H -
                                          TOOLBAR_H - STATUS_H;
                        int max_scroll = web_doc_height(tab->doc) - page_height;
                        int relative = event.y - TAB_BAR_H - TOOLBAR_H;
                        if (max_scroll > 0 && page_height > 0) {
                            tab->scroll_target = relative * max_scroll /
                                                 page_height;
                            clamp_scroll(tab);
                            app.needs_paint = 1;
                        }
                    } else if (app.mouse_down && !app.drag_started &&
                               (abs(event.x - app.down_x) > 14 ||
                                abs(event.y - app.down_y) > 14)) {
                        char hover[1024];
                        if (tab->doc &&
                            web_doc_hover(tab->doc, app.down_x,
                                          app.down_y - TAB_BAR_H - TOOLBAR_H +
                                          tab->scroll_y,
                                          hover, sizeof(hover))) {
                            gui_drag_start_text(app.gui, app.window, hover,
                                                GUI_DRAG_COPY);
                            app.drag_started = 1;
                        }
                    } else if (event.y >= TAB_BAR_H + TOOLBAR_H && tab->doc) {
                        char hover[1024];
                        if (web_doc_hover(tab->doc, event.x,
                                          event.y - TAB_BAR_H - TOOLBAR_H +
                                          tab->scroll_y,
                                          hover, sizeof(hover)))
                            copy_text(app.hover_url, sizeof(app.hover_url),
                                      hover);
                        else
                            app.hover_url[0] = 0;
                        app.needs_paint = 1;
                    }
                }
            } else if (event.type == GUI_EV_KEY) {
                handle_key(event.key);
            } else if (event.type == GUI_EV_DROP) {
                if (event.drop_data && event.drop_data[0]) {
                    char *normalized = normalize_address(event.drop_data);
                    if (normalized) {
                        navigate_tab(tab, normalized, "GET", NULL, 1);
                        free(normalized);
                    }
                }
                free(event.drop_data);
            }
        }
        if (tab->doc && web_doc_tick(tab->doc, now_ms())) {
            web_doc_layout(tab->doc, app.width - 18);
            clamp_scroll(tab);
            app.needs_paint = 1;
        }
        if (tab->scroll_y != tab->scroll_target) {
            int delta = tab->scroll_target - tab->scroll_y;
            int step = delta / 4;
            if (step == 0) step = delta > 0 ? 1 : -1;
            tab->scroll_y += step;
            app.needs_paint = 1;
        }
        if (app.needs_paint) {
            paint_browser();
            gui_present(app.gui, app.window);
        }
    }
    for (int i = 0; i < app.tab_count; i++) {
        if (app.tabs[i].doc) web_doc_free(app.tabs[i].doc);
        free(app.tabs[i].url);
        free(app.tabs[i].title);
        for (int j = 0; j < app.tabs[i].history_count; j++)
            free(app.tabs[i].history[j]);
    }
    gui_disconnect(app.gui);
    return 0;
}
