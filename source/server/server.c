#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SERVER_VERSION "1.0.0"
#define DEFAULT_CONFIG "/etc/server/server.conf"
#define MAX_PATH_LEN 4096
#define MAX_HEADER_LEN 16384
#define MAX_MIME_TYPES 64
#define MAX_CHILDREN 64
#define MAX_REQUEST_BODY 1048576

struct mime_entry {
    char extension[32];
    char type[128];
};

struct config {
    int port;
    char address[64];
    char root[MAX_PATH_LEN];
    char canonical_root[MAX_PATH_LEN];
    char index[256];
    int directory_listing;
    int logging;
    int keep_alive;
    int timeout;
    struct mime_entry mime[MAX_MIME_TYPES];
    int mime_count;
};

struct overrides {
    const char *config_path;
    int config_explicit;
    int has_port;
    int port;
    const char *address;
    const char *root;
    const char *index;
    int has_listing;
    int listing;
    int has_logging;
    int logging;
};

struct connection {
    int fd;
    char peer[16];
    char buffer[MAX_HEADER_LEN];
    size_t start;
    size_t end;
};

struct response_info {
    int status;
    unsigned long long body_bytes;
    int keep_alive;
    long long request_body;
};

struct strbuf {
    char *data;
    size_t length;
    size_t capacity;
};

static struct config cfg;
static volatile sig_atomic_t stop_requested;
static volatile sig_atomic_t child_exited;

static int copy_string(char *destination, size_t size, const char *source) {
    size_t length = strlen(source);
    if (length + 1 > size) return -1;
    memcpy(destination, source, length + 1);
    return 0;
}

static char *trim(char *text) {
    while (*text && isspace((unsigned char)*text)) text++;
    size_t length = strlen(text);
    while (length > 0 && isspace((unsigned char)text[length - 1])) {
        text[--length] = '\0';
    }
    return text;
}

static int parse_bool(const char *text, int *value) {
    if (strcasecmp(text, "on") == 0 || strcasecmp(text, "true") == 0 ||
        strcasecmp(text, "yes") == 0 || strcmp(text, "1") == 0) {
        *value = 1;
        return 0;
    }
    if (strcasecmp(text, "off") == 0 || strcasecmp(text, "false") == 0 ||
        strcasecmp(text, "no") == 0 || strcmp(text, "0") == 0) {
        *value = 0;
        return 0;
    }
    return -1;
}

static int parse_int_range(const char *text, int minimum, int maximum, int *value) {
    if (!*text) return -1;
    char *end = NULL;
    errno = 0;
    long parsed = strtol(text, &end, 10);
    if (errno != 0 || !end || *end != '\0' || parsed < minimum || parsed > maximum) {
        return -1;
    }
    *value = (int)parsed;
    return 0;
}

static int set_mime_type(const char *extension, const char *type) {
    if (extension[0] == '.') extension++;
    size_t extension_length = strlen(extension);
    if (extension_length == 0 || extension_length >= sizeof(cfg.mime[0].extension)) {
        return -1;
    }
    for (size_t i = 0; i < extension_length; i++) {
        unsigned char c = (unsigned char)extension[i];
        if (!isalnum(c) && c != '-' && c != '+' && c != '_') return -1;
    }
    size_t type_length = strlen(type);
    if (type_length == 0 || type_length >= sizeof(cfg.mime[0].type)) return -1;
    for (size_t i = 0; i < type_length; i++) {
        unsigned char c = (unsigned char)type[i];
        if (c < 0x20 || c == 0x7f) return -1;
    }
    for (int i = 0; i < cfg.mime_count; i++) {
        if (strcasecmp(cfg.mime[i].extension, extension) == 0) {
            return copy_string(cfg.mime[i].type, sizeof(cfg.mime[i].type), type);
        }
    }
    if (cfg.mime_count >= MAX_MIME_TYPES) return -1;
    if (copy_string(cfg.mime[cfg.mime_count].extension,
                    sizeof(cfg.mime[cfg.mime_count].extension), extension) != 0 ||
        copy_string(cfg.mime[cfg.mime_count].type,
                    sizeof(cfg.mime[cfg.mime_count].type), type) != 0) {
        return -1;
    }
    cfg.mime_count++;
    return 0;
}

static void config_defaults(void) {
    static const char *defaults[][2] = {
        {"html", "text/html; charset=utf-8"},
        {"htm", "text/html; charset=utf-8"},
        {"css", "text/css; charset=utf-8"},
        {"js", "text/javascript; charset=utf-8"},
        {"mjs", "text/javascript; charset=utf-8"},
        {"json", "application/json"},
        {"txt", "text/plain; charset=utf-8"},
        {"md", "text/markdown; charset=utf-8"},
        {"xml", "application/xml"},
        {"png", "image/png"},
        {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},
        {"gif", "image/gif"},
        {"svg", "image/svg+xml"},
        {"ico", "image/x-icon"},
        {"webp", "image/webp"},
        {"pdf", "application/pdf"},
        {"tar", "application/x-tar"},
        {"gz", "application/gzip"},
        {"zip", "application/zip"},
        {"wasm", "application/wasm"},
        {"mp3", "audio/mpeg"},
        {"mp4", "video/mp4"},
        {"wav", "audio/wav"},
        {"ogg", "audio/ogg"},
    };
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = 8080;
    copy_string(cfg.address, sizeof(cfg.address), "0.0.0.0");
    copy_string(cfg.root, sizeof(cfg.root), "/usr/share/server/www");
    copy_string(cfg.index, sizeof(cfg.index), "index.html");
    cfg.directory_listing = 0;
    cfg.logging = 1;
    cfg.keep_alive = 1;
    cfg.timeout = 10;
    for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) {
        set_mime_type(defaults[i][0], defaults[i][1]);
    }
}

static const char *mime_type_for(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(path, '.');
    if (!dot || (slash && dot < slash) || dot[1] == '\0') {
        return "application/octet-stream";
    }
    for (int i = 0; i < cfg.mime_count; i++) {
        if (strcasecmp(cfg.mime[i].extension, dot + 1) == 0) {
            return cfg.mime[i].type;
        }
    }
    return "application/octet-stream";
}

static int valid_index_name(const char *name) {
    if (!*name || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 0;
    if (strchr(name, '/') || strchr(name, '\\')) return 0;
    return 1;
}

static int apply_config_value(const char *path, int line_number,
                              char *key, char *value) {
    if (strcasecmp(key, "port") == 0) {
        if (parse_int_range(value, 0, 65535, &cfg.port) != 0) goto invalid;
    } else if (strcasecmp(key, "address") == 0 || strcasecmp(key, "bind") == 0) {
        struct in_addr address;
        if (strcasecmp(value, "localhost") == 0) {
            copy_string(cfg.address, sizeof(cfg.address), "127.0.0.1");
        } else if (inet_pton(AF_INET, value, &address) == 1) {
            if (copy_string(cfg.address, sizeof(cfg.address), value) != 0) goto invalid;
        } else {
            goto invalid;
        }
    } else if (strcasecmp(key, "document_root") == 0 || strcasecmp(key, "root") == 0) {
        if (!*value || copy_string(cfg.root, sizeof(cfg.root), value) != 0) goto invalid;
    } else if (strcasecmp(key, "index") == 0 || strcasecmp(key, "index_file") == 0) {
        if (!valid_index_name(value) ||
            copy_string(cfg.index, sizeof(cfg.index), value) != 0) goto invalid;
    } else if (strcasecmp(key, "directory_listing") == 0 ||
               strcasecmp(key, "listing") == 0) {
        if (parse_bool(value, &cfg.directory_listing) != 0) goto invalid;
    } else if (strcasecmp(key, "logging") == 0 || strcasecmp(key, "log") == 0) {
        if (parse_bool(value, &cfg.logging) != 0) goto invalid;
    } else if (strcasecmp(key, "keep_alive") == 0) {
        if (parse_bool(value, &cfg.keep_alive) != 0) goto invalid;
    } else if (strcasecmp(key, "timeout") == 0 ||
               strcasecmp(key, "timeout_seconds") == 0) {
        if (parse_int_range(value, 1, 300, &cfg.timeout) != 0) goto invalid;
    } else if (strncasecmp(key, "mime.", 5) == 0) {
        if (set_mime_type(key + 5, value) != 0) goto invalid;
    } else {
        fprintf(stderr, "server: %s:%d: unknown configuration key '%s'\n",
                path, line_number, key);
        return -1;
    }
    return 0;
invalid:
    fprintf(stderr, "server: %s:%d: invalid value for '%s': '%s'\n",
            path, line_number, key, value);
    return -1;
}

static int load_config(const char *path, int required) {
    FILE *file = fopen(path, "r");
    if (!file) {
        if (!required && errno == ENOENT) return 0;
        fprintf(stderr, "server: cannot open config %s: %s\n", path, strerror(errno));
        return -1;
    }
    char line[8192];
    int line_number = 0;
    while (fgets(line, sizeof(line), file)) {
        line_number++;
        size_t length = strlen(line);
        if (length > 0 && line[length - 1] != '\n' && !feof(file)) {
            fprintf(stderr, "server: %s:%d: line too long\n", path, line_number);
            fclose(file);
            return -1;
        }
        char *text = trim(line);
        if (!*text || *text == '#' || *text == ';') continue;
        char *equals = strchr(text, '=');
        if (!equals) {
            fprintf(stderr, "server: %s:%d: expected key=value\n", path, line_number);
            fclose(file);
            return -1;
        }
        *equals = '\0';
        char *key = trim(text);
        char *value = trim(equals + 1);
        size_t value_length = strlen(value);
        if (value_length >= 2 &&
            ((value[0] == '"' && value[value_length - 1] == '"') ||
             (value[0] == '\'' && value[value_length - 1] == '\''))) {
            value[value_length - 1] = '\0';
            value++;
        }
        if (!*key || apply_config_value(path, line_number, key, value) != 0) {
            fclose(file);
            return -1;
        }
    }
    fclose(file);
    return 0;
}

static int append_component(char *path, size_t size, const char *component) {
    size_t length = strlen(path);
    size_t component_length = strlen(component);
    size_t separator = length == 0 || path[length - 1] != '/' ? 1 : 0;
    if (length + separator + component_length + 1 > size) return -1;
    if (separator) path[length++] = '/';
    memcpy(path + length, component, component_length + 1);
    return 0;
}

static void pop_component(char *path) {
    char *slash = strrchr(path, '/');
    if (!slash || slash == path) {
        path[0] = '\0';
    } else {
        *slash = '\0';
    }
}

static int canonicalize_path(const char *path, char *output, size_t output_size) {
    char resolved[MAX_PATH_LEN] = "";
    char remaining[MAX_PATH_LEN];
    if (path[0] != '/' || copy_string(remaining, sizeof(remaining), path) != 0) {
        errno = EINVAL;
        return -1;
    }
    int links = 0;
    while (remaining[0] != '\0') {
        char *cursor = remaining;
        while (*cursor == '/') cursor++;
        if (*cursor == '\0') break;
        char *slash = strchr(cursor, '/');
        char component[512];
        char rest[MAX_PATH_LEN] = "";
        size_t component_length = slash ? (size_t)(slash - cursor) : strlen(cursor);
        if (component_length >= sizeof(component)) {
            errno = ENAMETOOLONG;
            return -1;
        }
        memcpy(component, cursor, component_length);
        component[component_length] = '\0';
        if (slash && copy_string(rest, sizeof(rest), slash + 1) != 0) {
            errno = ENAMETOOLONG;
            return -1;
        }
        if (strcmp(component, ".") == 0) {
            copy_string(remaining, sizeof(remaining), rest);
            continue;
        }
        if (strcmp(component, "..") == 0) {
            pop_component(resolved);
            copy_string(remaining, sizeof(remaining), rest);
            continue;
        }
        char candidate[MAX_PATH_LEN];
        copy_string(candidate, sizeof(candidate), resolved);
        if (append_component(candidate, sizeof(candidate), component) != 0) {
            errno = ENAMETOOLONG;
            return -1;
        }
        struct stat info;
        if (lstat(candidate, &info) != 0) {
            if (errno != ENOENT && errno != ENOTDIR) return -1;
            copy_string(resolved, sizeof(resolved), candidate);
            copy_string(remaining, sizeof(remaining), rest);
            continue;
        }
        if (S_ISLNK(info.st_mode)) {
            if (++links > 40) {
                errno = ELOOP;
                return -1;
            }
            char target[MAX_PATH_LEN];
            ssize_t count = readlink(candidate, target, sizeof(target) - 1);
            if (count < 0) return -1;
            target[count] = '\0';
            if (target[0] == '/') resolved[0] = '\0';
            int written = snprintf(remaining, sizeof(remaining), "%s/%s", target, rest);
            if (written < 0 || (size_t)written >= sizeof(remaining)) {
                errno = ENAMETOOLONG;
                return -1;
            }
            continue;
        }
        copy_string(resolved, sizeof(resolved), candidate);
        copy_string(remaining, sizeof(remaining), rest);
    }
    if (resolved[0] == '\0') copy_string(resolved, sizeof(resolved), "/");
    return copy_string(output, output_size, resolved);
}

static int inside_root(const char *path) {
    if (strcmp(cfg.canonical_root, "/") == 0) return path[0] == '/';
    size_t root_length = strlen(cfg.canonical_root);
    return strcmp(path, cfg.canonical_root) == 0 ||
           (strncmp(path, cfg.canonical_root, root_length) == 0 &&
            path[root_length] == '/');
}

static int make_absolute(const char *path, char *output, size_t size) {
    if (path[0] == '/') return copy_string(output, size, path);
    char cwd[MAX_PATH_LEN];
    if (!getcwd(cwd, sizeof(cwd))) return -1;
    int written = snprintf(output, size, "%s/%s", cwd, path);
    return written >= 0 && (size_t)written < size ? 0 : -1;
}

static void format_http_date(time_t value, char *output, size_t size) {
    static const char *weekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    struct tm broken;
    if (!gmtime_r(&value, &broken)) {
        value = 0;
        gmtime_r(&value, &broken);
    }
    int weekday = broken.tm_wday >= 0 && broken.tm_wday < 7 ? broken.tm_wday : 0;
    int month = broken.tm_mon >= 0 && broken.tm_mon < 12 ? broken.tm_mon : 0;
    snprintf(output, size, "%s, %02d %s %04d %02d:%02d:%02d GMT",
             weekdays[weekday], broken.tm_mday, months[month],
             broken.tm_year + 1900, broken.tm_hour, broken.tm_min, broken.tm_sec);
}

static int send_all(int fd, const void *data, size_t length) {
    const char *cursor = data;
    while (length > 0) {
        ssize_t sent = send(fd, cursor, length, MSG_NOSIGNAL);
        if (sent < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (sent == 0) return -1;
        cursor += sent;
        length -= (size_t)sent;
    }
    return 0;
}

static const char *status_reason(int status) {
    switch (status) {
        case 200: return "OK";
        case 301: return "Moved Permanently";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 414: return "URI Too Long";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        case 505: return "HTTP Version Not Supported";
        default: return "Error";
    }
}

static int send_headers(struct connection *connection, int status,
                        const char *content_type, unsigned long long content_length,
                        int keep_alive, const char *extra_headers,
                        const struct stat *file_info) {
    char date[64];
    char modified[64] = "";
    format_http_date(time(NULL), date, sizeof(date));
    if (file_info) {
        format_http_date((time_t)file_info->st_mtime, modified, sizeof(modified));
    }
    char headers[4096];
    int written = snprintf(headers, sizeof(headers),
                           "HTTP/1.1 %d %s\r\n"
                           "Date: %s\r\n"
                           "Server: JapOS server/%s\r\n"
                           "Content-Type: %s\r\n"
                           "Content-Length: %llu\r\n"
                           "Connection: %s\r\n"
                           "%s%s%s%s"
                           "\r\n",
                           status, status_reason(status), date, SERVER_VERSION,
                           content_type, content_length,
                           keep_alive ? "keep-alive" : "close",
                           file_info ? "Last-Modified: " : "",
                           file_info ? modified : "",
                           file_info ? "\r\n" : "",
                           extra_headers ? extra_headers : "");
    if (written < 0 || (size_t)written >= sizeof(headers)) return -1;
    return send_all(connection->fd, headers, (size_t)written);
}

static int send_error(struct connection *connection, int status, int head_only,
                      int keep_alive, struct response_info *info) {
    char body[1024];
    int written = snprintf(body, sizeof(body),
                           "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n"
                           "<meta charset=\"utf-8\">\n<title>%d %s</title>\n"
                           "</head>\n<body>\n<h1>%d %s</h1>\n"
                           "<p>The requested resource could not be served.</p>\n"
                           "</body>\n</html>\n",
                           status, status_reason(status), status, status_reason(status));
    if (written < 0 || (size_t)written >= sizeof(body)) return -1;
    const char *extra = status == 405 ? "Allow: GET, HEAD\r\n" : "";
    if (send_headers(connection, status, "text/html; charset=utf-8",
                     (unsigned long long)written, keep_alive, extra, NULL) != 0) {
        return -1;
    }
    info->status = status;
    info->body_bytes = 0;
    if (!head_only) {
        if (send_all(connection->fd, body, (size_t)written) != 0) return -1;
        info->body_bytes = (unsigned long long)written;
    }
    return 0;
}

static int strbuf_append(struct strbuf *buffer, const char *text, size_t length) {
    if (buffer->length + length + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 4096;
        while (capacity < buffer->length + length + 1) capacity *= 2;
        char *grown = realloc(buffer->data, capacity);
        if (!grown) return -1;
        buffer->data = grown;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->length, text, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    return 0;
}

static int strbuf_append_text(struct strbuf *buffer, const char *text) {
    return strbuf_append(buffer, text, strlen(text));
}

static int strbuf_append_escaped(struct strbuf *buffer, const char *text) {
    for (const char *cursor = text; *cursor; cursor++) {
        const char *replacement = NULL;
        switch (*cursor) {
            case '&': replacement = "&amp;"; break;
            case '<': replacement = "&lt;"; break;
            case '>': replacement = "&gt;"; break;
            case '"': replacement = "&quot;"; break;
            case '\'': replacement = "&#39;"; break;
            default: break;
        }
        if (replacement) {
            if (strbuf_append_text(buffer, replacement) != 0) return -1;
        } else if (strbuf_append(buffer, cursor, 1) != 0) {
            return -1;
        }
    }
    return 0;
}

static int percent_encode(const char *text, char *output, size_t size, int keep_slash) {
    static const char hex[] = "0123456789ABCDEF";
    size_t used = 0;
    for (const unsigned char *cursor = (const unsigned char *)text; *cursor; cursor++) {
        unsigned char c = *cursor;
        int plain = isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~' ||
                    (keep_slash && c == '/');
        if (plain) {
            if (used + 2 > size) return -1;
            output[used++] = (char)c;
        } else {
            if (used + 4 > size) return -1;
            output[used++] = '%';
            output[used++] = hex[c >> 4];
            output[used++] = hex[c & 15];
        }
    }
    output[used] = '\0';
    return 0;
}

static int compare_names(const void *left, const void *right) {
    return strcmp(*(char *const *)left, *(char *const *)right);
}

static int send_listing(struct connection *connection, const char *directory,
                        const char *relative, int head_only, int keep_alive,
                        struct response_info *info) {
    DIR *dir = opendir(directory);
    if (!dir) {
        return send_error(connection, errno == EACCES ? 403 : 500,
                          head_only, keep_alive, info);
    }
    char **names = NULL;
    size_t count = 0;
    size_t capacity = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (count == capacity) {
            capacity = capacity ? capacity * 2 : 32;
            char **grown = realloc(names, capacity * sizeof(*names));
            if (!grown) {
                closedir(dir);
                for (size_t i = 0; i < count; i++) free(names[i]);
                free(names);
                return send_error(connection, 500, head_only, keep_alive, info);
            }
            names = grown;
        }
        names[count] = strdup(entry->d_name);
        if (!names[count]) {
            closedir(dir);
            for (size_t i = 0; i < count; i++) free(names[i]);
            free(names);
            return send_error(connection, 500, head_only, keep_alive, info);
        }
        count++;
    }
    closedir(dir);
    qsort(names, count, sizeof(*names), compare_names);
    struct strbuf body = {NULL, 0, 0};
    char display[MAX_PATH_LEN];
    snprintf(display, sizeof(display), "%s/", relative[0] ? relative : "");
    int failed = 0;
    failed |= strbuf_append_text(&body,
        "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n<title>Index of ") != 0;
    failed |= strbuf_append_escaped(&body, display) != 0;
    failed |= strbuf_append_text(&body, "</title>\n</head>\n<body>\n<h1>Index of ") != 0;
    failed |= strbuf_append_escaped(&body, display) != 0;
    failed |= strbuf_append_text(&body, "</h1>\n<ul>\n") != 0;
    if (relative[0]) {
        failed |= strbuf_append_text(&body, "<li><a href=\"../\">../</a></li>\n") != 0;
    }
    for (size_t i = 0; i < count && !failed; i++) {
        char child[MAX_PATH_LEN];
        struct stat child_info;
        int is_directory = 0;
        if (snprintf(child, sizeof(child), "%s/%s", directory, names[i]) <
                (int)sizeof(child) &&
            stat(child, &child_info) == 0 && S_ISDIR(child_info.st_mode)) {
            is_directory = 1;
        }
        char encoded[1024];
        if (percent_encode(names[i], encoded, sizeof(encoded), 0) != 0) {
            failed = 1;
            break;
        }
        failed |= strbuf_append_text(&body, "<li><a href=\"") != 0;
        failed |= strbuf_append_text(&body, encoded) != 0;
        if (is_directory) failed |= strbuf_append_text(&body, "/") != 0;
        failed |= strbuf_append_text(&body, "\">") != 0;
        failed |= strbuf_append_escaped(&body, names[i]) != 0;
        if (is_directory) failed |= strbuf_append_text(&body, "/") != 0;
        failed |= strbuf_append_text(&body, "</a></li>\n") != 0;
    }
    failed |= strbuf_append_text(&body, "</ul>\n</body>\n</html>\n") != 0;
    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);
    if (failed) {
        free(body.data);
        return send_error(connection, 500, head_only, keep_alive, info);
    }
    int result = send_headers(connection, 200, "text/html; charset=utf-8",
                              (unsigned long long)body.length, keep_alive, "", NULL);
    info->status = 200;
    info->body_bytes = 0;
    if (result == 0 && !head_only) {
        result = send_all(connection->fd, body.data, body.length);
        if (result == 0) info->body_bytes = (unsigned long long)body.length;
    }
    free(body.data);
    return result;
}

static int send_file(struct connection *connection, const char *path,
                     int head_only, int keep_alive, struct response_info *info) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        int status = errno == ENOENT || errno == ENOTDIR ? 404 :
                     errno == EACCES ? 403 : 500;
        return send_error(connection, status, head_only, keep_alive, info);
    }
    struct stat file_info;
    if (fstat(fd, &file_info) != 0 || !S_ISREG(file_info.st_mode)) {
        close(fd);
        return send_error(connection, 403, head_only, keep_alive, info);
    }
    unsigned long long length = (unsigned long long)file_info.st_size;
    if (send_headers(connection, 200, mime_type_for(path), length,
                     keep_alive, "", &file_info) != 0) {
        close(fd);
        return -1;
    }
    info->status = 200;
    info->body_bytes = 0;
    if (head_only) {
        close(fd);
        return 0;
    }
    char buffer[8192];
    unsigned long long remaining = length;
    while (remaining > 0) {
        size_t wanted = remaining < sizeof(buffer) ? (size_t)remaining : sizeof(buffer);
        ssize_t count = read(fd, buffer, wanted);
        if (count < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        if (count == 0) break;
        if (send_all(connection->fd, buffer, (size_t)count) != 0) {
            close(fd);
            return -1;
        }
        info->body_bytes += (unsigned long long)count;
        remaining -= (unsigned long long)count;
    }
    close(fd);
    return remaining == 0 ? 0 : -1;
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int decode_path(const char *path, char *relative, size_t relative_size,
                       int *trailing_slash) {
    char decoded[MAX_PATH_LEN];
    size_t used = 0;
    for (size_t i = 0; path[i]; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c == '%') {
            int high = hex_value(path[i + 1]);
            int low = path[i + 1] ? hex_value(path[i + 2]) : -1;
            if (high < 0 || low < 0) return 400;
            c = (unsigned char)(high * 16 + low);
            i += 2;
        }
        if (c < 0x20 || c == 0x7f) return 400;
        if (used + 1 >= sizeof(decoded)) return 414;
        decoded[used++] = (char)c;
    }
    decoded[used] = '\0';
    *trailing_slash = used == 0 || decoded[used - 1] == '/';
    relative[0] = '\0';
    char *cursor = decoded;
    while (*cursor) {
        while (*cursor == '/') cursor++;
        if (!*cursor) break;
        char *slash = strchr(cursor, '/');
        if (slash) *slash = '\0';
        if (strcmp(cursor, "..") == 0) return 403;
        if (strcmp(cursor, ".") != 0) {
            size_t relative_length = strlen(relative);
            size_t component_length = strlen(cursor);
            if (relative_length + 1 + component_length + 1 > relative_size) return 414;
            relative[relative_length] = '/';
            memcpy(relative + relative_length + 1, cursor, component_length + 1);
        } else if (!slash) {
            *trailing_slash = 1;
        }
        if (!slash) break;
        cursor = slash + 1;
    }
    return 0;
}

static int connection_fill(struct connection *connection) {
    if (connection->start > 0) {
        memmove(connection->buffer, connection->buffer + connection->start,
                connection->end - connection->start);
        connection->end -= connection->start;
        connection->start = 0;
    }
    if (connection->end >= sizeof(connection->buffer)) return -2;
    struct pollfd poll_fd;
    poll_fd.fd = connection->fd;
    poll_fd.events = POLLIN;
    poll_fd.revents = 0;
    int ready;
    do {
        ready = poll(&poll_fd, 1, cfg.timeout * 1000);
    } while (ready < 0 && errno == EINTR && !stop_requested);
    if (ready <= 0) return ready == 0 ? 0 : -1;
    ssize_t count = recv(connection->fd, connection->buffer + connection->end,
                         sizeof(connection->buffer) - connection->end, 0);
    if (count <= 0) return count == 0 ? 0 : -1;
    connection->end += (size_t)count;
    return 1;
}

static int read_request_headers(struct connection *connection, char *output,
                                size_t output_size) {
    for (;;) {
        size_t available = connection->end - connection->start;
        const char *data = connection->buffer + connection->start;
        size_t header_length = 0;
        for (size_t i = 0; i < available; i++) {
            if (i + 3 < available && data[i] == '\r' && data[i + 1] == '\n' &&
                data[i + 2] == '\r' && data[i + 3] == '\n') {
                header_length = i + 4;
                break;
            }
            if (i + 1 < available && data[i] == '\n' && data[i + 1] == '\n') {
                header_length = i + 2;
                break;
            }
            if (i + 2 < available && data[i] == '\n' && data[i + 1] == '\r' &&
                data[i + 2] == '\n') {
                header_length = i + 3;
                break;
            }
        }
        if (header_length > 0) {
            if (header_length >= output_size) return -2;
            memcpy(output, data, header_length);
            output[header_length] = '\0';
            connection->start += header_length;
            if (connection->start == connection->end) {
                connection->start = 0;
                connection->end = 0;
            }
            return 1;
        }
        if (available >= sizeof(connection->buffer)) return -2;
        int filled = connection_fill(connection);
        if (filled <= 0) return filled;
    }
}

static int discard_request_body(struct connection *connection, long long length) {
    while (length > 0) {
        size_t available = connection->end - connection->start;
        if (available > 0) {
            size_t consume = available < (size_t)length ? available : (size_t)length;
            connection->start += consume;
            length -= (long long)consume;
            if (connection->start == connection->end) {
                connection->start = 0;
                connection->end = 0;
            }
            continue;
        }
        int filled = connection_fill(connection);
        if (filled <= 0) return -1;
    }
    return 0;
}

static int contains_token(const char *text, const char *token) {
    size_t token_length = strlen(token);
    for (const char *cursor = text; *cursor; cursor++) {
        if (strncasecmp(cursor, token, token_length) == 0) return 1;
    }
    return 0;
}

static void sanitize_log_text(const char *input, char *output, size_t size) {
    size_t used = 0;
    for (size_t i = 0; input[i] && used + 1 < size; i++) {
        unsigned char c = (unsigned char)input[i];
        output[used++] = c >= 0x20 && c < 0x7f && c != '"' ? (char)c : '?';
    }
    output[used] = '\0';
}

static void access_log(struct connection *connection, const char *method,
                       const char *target, const char *version,
                       struct response_info *info) {
    if (!cfg.logging) return;
    char safe_method[32];
    char safe_target[1024];
    char safe_version[32];
    sanitize_log_text(method, safe_method, sizeof(safe_method));
    sanitize_log_text(target, safe_target, sizeof(safe_target));
    sanitize_log_text(version, safe_version, sizeof(safe_version));
    char line[1400];
    int written = snprintf(line, sizeof(line), "server: %s \"%s %s %s\" %d %llu\n",
                           connection->peer, safe_method, safe_target, safe_version,
                           info->status, info->body_bytes);
    if (written > 0) {
        if ((size_t)written >= sizeof(line)) written = (int)sizeof(line) - 1;
        ssize_t ignored = write(STDOUT_FILENO, line, (size_t)written);
        (void)ignored;
    }
}

static int handle_request(struct connection *connection, char *headers,
                          struct response_info *info) {
    char *line_end = strchr(headers, '\n');
    if (!line_end) {
        info->keep_alive = 0;
        return send_error(connection, 400, 0, 0, info);
    }
    *line_end = '\0';
    size_t line_length = strlen(headers);
    if (line_length > 0 && headers[line_length - 1] == '\r') {
        headers[line_length - 1] = '\0';
    }
    char method[32];
    char target[MAX_PATH_LEN];
    char version[32];
    char extra[8];
    int fields = sscanf(headers, "%31s %4095s %31s %7s",
                        method, target, version, extra);
    if (fields != 3) {
        info->keep_alive = 0;
        access_log(connection, "-", "-", "-", info);
        return send_error(connection, 400, 0, 0, info);
    }
    int http_11;
    if (strcmp(version, "HTTP/1.1") == 0) http_11 = 1;
    else if (strcmp(version, "HTTP/1.0") == 0) http_11 = 0;
    else {
        info->keep_alive = 0;
        int result = send_error(connection, 505, 0, 0, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    int connection_close = 0;
    int connection_keep_alive = 0;
    long long content_length = 0;
    int has_content_length = 0;
    int bad_headers = 0;
    char *cursor = line_end + 1;
    while (*cursor) {
        char *next = strchr(cursor, '\n');
        if (next) *next = '\0';
        size_t length = strlen(cursor);
        if (length > 0 && cursor[length - 1] == '\r') cursor[length - 1] = '\0';
        if (cursor[0] == '\0') break;
        char *colon = strchr(cursor, ':');
        if (!colon) {
            bad_headers = 1;
            break;
        }
        *colon = '\0';
        char *name = trim(cursor);
        char *value = trim(colon + 1);
        if (strcasecmp(name, "Connection") == 0) {
            if (contains_token(value, "close")) connection_close = 1;
            if (contains_token(value, "keep-alive")) connection_keep_alive = 1;
        } else if (strcasecmp(name, "Content-Length") == 0) {
            char *end = NULL;
            errno = 0;
            long long parsed = strtoll(value, &end, 10);
            if (errno != 0 || !end || *end != '\0' || parsed < 0 ||
                (has_content_length && parsed != content_length)) {
                bad_headers = 1;
                break;
            }
            has_content_length = 1;
            content_length = parsed;
        } else if (strcasecmp(name, "Transfer-Encoding") == 0) {
            bad_headers = 1;
            break;
        }
        if (!next) break;
        cursor = next + 1;
    }
    int head_only = strcmp(method, "HEAD") == 0;
    int keep_alive = cfg.keep_alive &&
                     (http_11 ? !connection_close : connection_keep_alive);
    if (content_length > MAX_REQUEST_BODY) keep_alive = 0;
    info->keep_alive = keep_alive;
    info->request_body = content_length;
    if (bad_headers) {
        info->keep_alive = 0;
        int result = send_error(connection, 400, head_only, 0, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    if (strcmp(method, "GET") != 0 && !head_only) {
        int result = send_error(connection, 405, 0, keep_alive, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    char *path = target;
    if (strncasecmp(path, "http://", 7) == 0 || strncasecmp(path, "https://", 8) == 0) {
        char *authority = strstr(path, "://") + 3;
        char *slash = strchr(authority, '/');
        path = slash ? slash : (char *)"/";
    }
    if (path[0] != '/') {
        info->keep_alive = 0;
        int result = send_error(connection, 400, head_only, 0, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    char query[MAX_PATH_LEN] = "";
    char *query_mark = strchr(path, '?');
    if (query_mark) {
        copy_string(query, sizeof(query), query_mark + 1);
        *query_mark = '\0';
    }
    char *fragment = strchr(path, '#');
    if (fragment) *fragment = '\0';
    char relative[MAX_PATH_LEN];
    int trailing_slash = 0;
    int decode_status = decode_path(path, relative, sizeof(relative), &trailing_slash);
    if (decode_status != 0) {
        int result = send_error(connection, decode_status, head_only, keep_alive, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    char filesystem_path[MAX_PATH_LEN];
    int written = snprintf(filesystem_path, sizeof(filesystem_path), "%s%s",
                           cfg.canonical_root, relative);
    if (written < 0 || (size_t)written >= sizeof(filesystem_path)) {
        int result = send_error(connection, 414, head_only, keep_alive, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    char canonical[MAX_PATH_LEN];
    if (canonicalize_path(filesystem_path, canonical, sizeof(canonical)) != 0) {
        int status = errno == ELOOP || errno == EACCES ? 403 : 500;
        int result = send_error(connection, status, head_only, keep_alive, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    if (!inside_root(canonical)) {
        int result = send_error(connection, 403, head_only, keep_alive, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    struct stat info_stat;
    if (stat(canonical, &info_stat) != 0) {
        int status = errno == ENOENT || errno == ENOTDIR ? 404 :
                     errno == EACCES ? 403 : 500;
        int result = send_error(connection, status, head_only, keep_alive, info);
        access_log(connection, method, target, version, info);
        return result;
    }
    int result;
    if (S_ISDIR(info_stat.st_mode)) {
        if (!trailing_slash && relative[0] != '\0') {
            char encoded[MAX_PATH_LEN];
            char location[MAX_PATH_LEN + 512];
            if (percent_encode(relative, encoded, sizeof(encoded), 1) != 0) {
                result = send_error(connection, 414, head_only, keep_alive, info);
            } else {
                snprintf(location, sizeof(location), "Location: %s/%s%s\r\n",
                         encoded, query[0] ? "?" : "", query);
                char body[512];
                int body_length = snprintf(body, sizeof(body),
                    "<!DOCTYPE html>\n<html lang=\"en\"><body>"
                    "<h1>301 Moved Permanently</h1></body></html>\n");
                result = send_headers(connection, 301, "text/html; charset=utf-8",
                                      (unsigned long long)body_length, keep_alive,
                                      location, NULL);
                info->status = 301;
                info->body_bytes = 0;
                if (result == 0 && !head_only) {
                    result = send_all(connection->fd, body, (size_t)body_length);
                    if (result == 0) {
                        info->body_bytes = (unsigned long long)body_length;
                    }
                }
            }
        } else {
            char index_path[MAX_PATH_LEN];
            written = snprintf(index_path, sizeof(index_path), "%s/%s",
                               canonical, cfg.index);
            struct stat index_info;
            char canonical_index[MAX_PATH_LEN];
            if (written < 0 || (size_t)written >= sizeof(index_path)) {
                result = send_error(connection, 414, head_only, keep_alive, info);
            } else if (canonicalize_path(index_path, canonical_index,
                                          sizeof(canonical_index)) != 0) {
                result = send_error(connection, errno == ELOOP ? 403 : 500,
                                    head_only, keep_alive, info);
            } else if (!inside_root(canonical_index)) {
                result = send_error(connection, 403, head_only, keep_alive, info);
            } else if (stat(canonical_index, &index_info) == 0 &&
                       S_ISREG(index_info.st_mode)) {
                result = send_file(connection, canonical_index, head_only,
                                   keep_alive, info);
            } else if (cfg.directory_listing) {
                result = send_listing(connection, canonical, relative, head_only,
                                      keep_alive, info);
            } else {
                result = send_error(connection, 403, head_only, keep_alive, info);
            }
        }
    } else if (S_ISREG(info_stat.st_mode)) {
        result = send_file(connection, canonical, head_only, keep_alive, info);
    } else {
        result = send_error(connection, 403, head_only, keep_alive, info);
    }
    access_log(connection, method, target, version, info);
    return result;
}

static void serve_connection(int fd, const char *peer) {
    struct connection connection;
    memset(&connection, 0, sizeof(connection));
    connection.fd = fd;
    copy_string(connection.peer, sizeof(connection.peer), peer);
    for (;;) {
        char headers[MAX_HEADER_LEN];
        int read_result = read_request_headers(&connection, headers, sizeof(headers));
        if (read_result == 0) return;
        if (read_result < 0) {
            struct response_info info = {0, 0, 0, 0};
            send_error(&connection, read_result == -2 ? 431 : 400, 0, 0, &info);
            return;
        }
        struct response_info info = {0, 0, 0, 0};
        if (handle_request(&connection, headers, &info) != 0) return;
        if (!info.keep_alive) return;
        if (info.request_body > 0 &&
            discard_request_body(&connection, info.request_body) != 0) {
            return;
        }
    }
}

static void handle_stop_signal(int signal_number) {
    (void)signal_number;
    stop_requested = 1;
}

static void handle_child_signal(int signal_number) {
    (void)signal_number;
    child_exited = 1;
}

static void print_usage(FILE *stream) {
    fprintf(stream,
        "Usage: server [-c config] [-p port] [-a address] [-r document-root]\n"
        "              [--index file] [--listing on|off] [--logging on|off]\n"
        "              [--help] [--version]\n"
        "\n"
        "Static HTTP/1.1 file server. Without -c it reads %s when present;\n"
        "otherwise it uses the built-in defaults below. Command-line options\n"
        "override configuration file values.\n"
        "\n"
        "Defaults: address=0.0.0.0 port=8080 document_root=/usr/share/server/www\n"
        "          index=index.html directory_listing=off logging=on\n"
        "          keep_alive=on timeout=10\n"
        "\n"
        "Configuration keys: port, address, document_root, index,\n"
        "directory_listing, logging, keep_alive, timeout and mime.<extension>.\n"
        "See /usr/share/server/README.txt for an example.\n",
        DEFAULT_CONFIG);
}

static int parse_cli(int argc, char **argv, struct overrides *options) {
    memset(options, 0, sizeof(*options));
    options->config_path = DEFAULT_CONFIG;
    for (int i = 1; i < argc; i++) {
        const char *argument = argv[i];
        if (strcmp(argument, "--help") == 0 || strcmp(argument, "-h") == 0) {
            print_usage(stdout);
            exit(0);
        } else if (strcmp(argument, "--version") == 0) {
            printf("JapOS server %s\n", SERVER_VERSION);
            exit(0);
        } else if ((strcmp(argument, "-c") == 0 || strcmp(argument, "--config") == 0) &&
                   i + 1 < argc) {
            options->config_path = argv[++i];
            options->config_explicit = 1;
        } else if (strncmp(argument, "--config=", 9) == 0) {
            options->config_path = argument + 9;
            options->config_explicit = 1;
        } else if ((strcmp(argument, "-p") == 0 || strcmp(argument, "--port") == 0) &&
                   i + 1 < argc) {
            if (parse_int_range(argv[++i], 0, 65535, &options->port) != 0) goto invalid;
            options->has_port = 1;
        } else if (strncmp(argument, "--port=", 7) == 0) {
            if (parse_int_range(argument + 7, 0, 65535, &options->port) != 0) goto invalid;
            options->has_port = 1;
        } else if ((strcmp(argument, "-a") == 0 || strcmp(argument, "--address") == 0) &&
                   i + 1 < argc) {
            options->address = argv[++i];
        } else if (strncmp(argument, "--address=", 10) == 0) {
            options->address = argument + 10;
        } else if ((strcmp(argument, "-r") == 0 || strcmp(argument, "--root") == 0 ||
                    strcmp(argument, "--document-root") == 0) && i + 1 < argc) {
            options->root = argv[++i];
        } else if (strncmp(argument, "--root=", 7) == 0) {
            options->root = argument + 7;
        } else if (strncmp(argument, "--document-root=", 16) == 0) {
            options->root = argument + 16;
        } else if (strcmp(argument, "--index") == 0 && i + 1 < argc) {
            options->index = argv[++i];
        } else if (strncmp(argument, "--index=", 8) == 0) {
            options->index = argument + 8;
        } else if (strcmp(argument, "--listing") == 0 && i + 1 < argc) {
            if (parse_bool(argv[++i], &options->listing) != 0) goto invalid;
            options->has_listing = 1;
        } else if (strncmp(argument, "--listing=", 10) == 0) {
            if (parse_bool(argument + 10, &options->listing) != 0) goto invalid;
            options->has_listing = 1;
        } else if (strcmp(argument, "--logging") == 0 && i + 1 < argc) {
            if (parse_bool(argv[++i], &options->logging) != 0) goto invalid;
            options->has_logging = 1;
        } else if (strncmp(argument, "--logging=", 10) == 0) {
            if (parse_bool(argument + 10, &options->logging) != 0) goto invalid;
            options->has_logging = 1;
        } else {
            goto invalid;
        }
    }
    return 0;
invalid:
    print_usage(stderr);
    return -1;
}

static int apply_overrides(struct overrides *options) {
    if (options->has_port) cfg.port = options->port;
    if (options->address) {
        struct in_addr address;
        if (strcasecmp(options->address, "localhost") == 0) {
            copy_string(cfg.address, sizeof(cfg.address), "127.0.0.1");
        } else if (inet_pton(AF_INET, options->address, &address) == 1) {
            if (copy_string(cfg.address, sizeof(cfg.address), options->address) != 0) {
                return -1;
            }
        } else {
            fprintf(stderr, "server: invalid address '%s'\n", options->address);
            return -1;
        }
    }
    if (options->root &&
        copy_string(cfg.root, sizeof(cfg.root), options->root) != 0) return -1;
    if (options->index) {
        if (!valid_index_name(options->index) ||
            copy_string(cfg.index, sizeof(cfg.index), options->index) != 0) {
            fprintf(stderr, "server: invalid index file '%s'\n", options->index);
            return -1;
        }
    }
    if (options->has_listing) cfg.directory_listing = options->listing;
    if (options->has_logging) cfg.logging = options->logging;
    return 0;
}

int main(int argc, char **argv) {
    struct overrides options;
    if (parse_cli(argc, argv, &options) != 0) return 2;
    config_defaults();
    if (load_config(options.config_path, options.config_explicit) != 0) return 1;
    if (apply_overrides(&options) != 0) return 2;
    char absolute_root[MAX_PATH_LEN];
    if (make_absolute(cfg.root, absolute_root, sizeof(absolute_root)) != 0 ||
        canonicalize_path(absolute_root, cfg.canonical_root,
                          sizeof(cfg.canonical_root)) != 0) {
        fprintf(stderr, "server: invalid document root %s: %s\n",
                cfg.root, strerror(errno));
        return 1;
    }
    struct stat root_info;
    if (stat(cfg.canonical_root, &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
        fprintf(stderr, "server: document root is not a directory: %s\n", cfg.root);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_stop_signal);
    signal(SIGTERM, handle_stop_signal);
    signal(SIGCHLD, handle_child_signal);
    int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0) {
        fprintf(stderr, "server: socket: %s\n", strerror(errno));
        return 1;
    }
    int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)cfg.port);
    if (inet_pton(AF_INET, cfg.address, &address.sin_addr) != 1) {
        fprintf(stderr, "server: invalid address '%s'\n", cfg.address);
        close(listener);
        return 1;
    }
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0) {
        fprintf(stderr, "server: bind %s:%d: %s\n",
                cfg.address, cfg.port, strerror(errno));
        close(listener);
        return 1;
    }
    if (listen(listener, 64) != 0) {
        fprintf(stderr, "server: listen: %s\n", strerror(errno));
        close(listener);
        return 1;
    }
    struct sockaddr_in bound;
    socklen_t bound_length = sizeof(bound);
    int actual_port = cfg.port;
    if (getsockname(listener, (struct sockaddr *)&bound, &bound_length) == 0) {
        actual_port = ntohs(bound.sin_port);
    }
    printf("server: listening on %s:%d root=%s index=%s listing=%s config=%s\n",
           cfg.address, actual_port, cfg.canonical_root, cfg.index,
           cfg.directory_listing ? "on" : "off", options.config_path);
    fflush(stdout);
    int children = 0;
    while (!stop_requested) {
        if (child_exited) {
            child_exited = 0;
            int status;
            pid_t pid;
            while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
                if (children > 0) children--;
            }
        }
        struct pollfd poll_fd;
        poll_fd.fd = listener;
        poll_fd.events = POLLIN;
        poll_fd.revents = 0;
        int ready = poll(&poll_fd, 1, 250);
        if (ready < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "server: poll: %s\n", strerror(errno));
            break;
        }
        if (ready == 0) continue;
        struct sockaddr_in peer_address;
        socklen_t peer_length = sizeof(peer_address);
        int client = accept(listener, (struct sockaddr *)&peer_address, &peer_length);
        if (client < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            if (!stop_requested) {
                fprintf(stderr, "server: accept: %s\n", strerror(errno));
            }
            continue;
        }
        char peer[16] = "unknown";
        inet_ntop(AF_INET, &peer_address.sin_addr, peer, sizeof(peer));
        if (children >= MAX_CHILDREN) {
            struct connection rejected;
            memset(&rejected, 0, sizeof(rejected));
            rejected.fd = client;
            copy_string(rejected.peer, sizeof(rejected.peer), peer);
            struct response_info info = {0, 0, 0, 0};
            send_error(&rejected, 503, 0, 0, &info);
            close(client);
            continue;
        }
        pid_t pid = fork();
        if (pid == 0) {
            close(listener);
            signal(SIGINT, SIG_DFL);
            signal(SIGTERM, SIG_DFL);
            signal(SIGCHLD, SIG_DFL);
            signal(SIGPIPE, SIG_IGN);
            serve_connection(client, peer);
            close(client);
            _exit(0);
        }
        close(client);
        if (pid < 0) {
            fprintf(stderr, "server: fork: %s\n", strerror(errno));
        } else {
            children++;
        }
    }
    close(listener);
    printf("server: stopped\n");
    fflush(stdout);
    return 0;
}
