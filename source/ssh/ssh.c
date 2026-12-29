#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "mbedtls/bignum.h"
#include "mbedtls/ecdh.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#include "mbedtls/pk.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/rsa.h"
#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"
#ifndef TCP_NODELAY
#define TCP_NODELAY 1
#endif

#define SSH_VERSION "1.0.0"
#define CLIENT_BANNER "SSH-2.0-JapOS_ssh_" SSH_VERSION
#define MAX_PACKET_SIZE 1048576
#define CHANNEL_WINDOW 2097152
#define CHANNEL_MAX_PACKET 32768
#define DEFAULT_KEX "curve25519-sha256,ecdh-sha2-nistp256"
#define DEFAULT_HOSTKEY "ecdsa-sha2-nistp256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521,rsa-sha2-512,rsa-sha2-256"
#define DEFAULT_CIPHERS "aes256-gcm@openssh.com,aes128-gcm@openssh.com"
#define DEFAULT_MACS "hmac-sha2-256,hmac-sha2-512"

struct buf {
    unsigned char *data;
    size_t len;
    size_t cap;
};

struct reader {
    const unsigned char *data;
    size_t len;
    size_t pos;
};

struct options {
    char *hostname;
    char *user;
    int port;
    char *identity_files[16];
    int identity_count;
    int identity_explicit[16];
    char *strict_host_key;
    char *known_hosts;
    int connect_timeout;
    unsigned long long rekey_limit;
    int batch_mode;
    char *preferred_auth;
    char *kex_algorithms;
    char *hostkey_algorithms;
    char *ciphers;
    int server_alive_interval;
    int request_tty;
    int password_prompts;
    unsigned int set_mask;
};

enum option_bit {
    OPT_HOSTNAME = 1 << 0,
    OPT_USER = 1 << 1,
    OPT_PORT = 1 << 2,
    OPT_STRICT = 1 << 3,
    OPT_KNOWN_HOSTS = 1 << 4,
    OPT_TIMEOUT = 1 << 5,
    OPT_REKEY = 1 << 6,
    OPT_BATCH = 1 << 7,
    OPT_PREFERRED = 1 << 8,
    OPT_KEX = 1 << 9,
    OPT_HOSTKEY = 1 << 10,
    OPT_CIPHERS = 1 << 11,
    OPT_ALIVE = 1 << 12,
    OPT_TTY = 1 << 13,
    OPT_PROMPTS = 1 << 14
};

struct packet_node {
    unsigned char *data;
    size_t len;
    struct packet_node *next;
};

struct transport {
    int fd;
    int send_encrypted;
    int recv_encrypted;
    int established;
    int in_kex;
    mbedtls_gcm_context send_gcm;
    mbedtls_gcm_context recv_gcm;
    unsigned char send_iv[12];
    unsigned char recv_iv[12];
    int send_key_len;
    int recv_key_len;
    unsigned char session_id[64];
    size_t session_id_len;
    char *server_banner;
    struct buf inbuf;
    struct packet_node *queue_head;
    struct packet_node *queue_tail;
    unsigned long long bytes_since_kex;
    char negotiated_kex[128];
    char negotiated_hostkey[128];
    char negotiated_cipher[128];
};

static struct options opt;
static struct transport tr;
static int verbose_flag;
static volatile sig_atomic_t signal_received;
static struct termios saved_termios;
static int saved_termios_valid;
static int raw_terminal_active;
static char destination_host[512];
static char destination_alias[512];

static void die_oom(void) {
    fprintf(stderr, "ssh: out of memory\n");
    exit(255);
}

static void *xmalloc(size_t size) {
    void *ptr = malloc(size ? size : 1);
    if (!ptr) die_oom();
    return ptr;
}

static void *xrealloc(void *ptr, size_t size) {
    void *next = realloc(ptr, size ? size : 1);
    if (!next) die_oom();
    return next;
}

static char *xstrdup(const char *text) {
    char *copy = strdup(text ? text : "");
    if (!copy) die_oom();
    return copy;
}

static char *xstrndup(const char *text, size_t len) {
    char *copy = xmalloc(len + 1);
    memcpy(copy, text, len);
    copy[len] = 0;
    return copy;
}

static void vlog(const char *fmt, ...) {
    if (!verbose_flag) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "debug1: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
}

static int random_bytes(void *data, unsigned char *output, size_t length) {
    (void)data;
    size_t done = 0;
    while (done < length) {
        ssize_t count = getrandom(output + done, length - done, 0);
        if (count < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (count == 0) return -1;
        done += (size_t)count;
    }
    return 0;
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t length,
                          size_t *output_length) {
    if (random_bytes(data, output, length) != 0) {
        *output_length = 0;
        return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    }
    *output_length = length;
    return 0;
}

mbedtls_ms_time_t mbedtls_ms_time(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (mbedtls_ms_time_t)ts.tv_sec * 1000 +
           (mbedtls_ms_time_t)(ts.tv_nsec / 1000000);
}

static void buf_init(struct buf *buf) {
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

static void buf_free(struct buf *buf) {
    free(buf->data);
    buf_init(buf);
}

static void buf_reserve(struct buf *buf, size_t extra) {
    if (buf->len + extra <= buf->cap) return;
    size_t cap = buf->cap ? buf->cap : 256;
    while (cap < buf->len + extra) cap *= 2;
    buf->data = xrealloc(buf->data, cap);
    buf->cap = cap;
}

static void buf_append(struct buf *buf, const void *data, size_t len) {
    buf_reserve(buf, len);
    memcpy(buf->data + buf->len, data, len);
    buf->len += len;
}

static void buf_append_u8(struct buf *buf, unsigned int value) {
    unsigned char byte = (unsigned char)value;
    buf_append(buf, &byte, 1);
}

static void buf_append_u32(struct buf *buf, uint32_t value) {
    unsigned char bytes[4];
    bytes[0] = (unsigned char)(value >> 24);
    bytes[1] = (unsigned char)(value >> 16);
    bytes[2] = (unsigned char)(value >> 8);
    bytes[3] = (unsigned char)value;
    buf_append(buf, bytes, 4);
}

static void buf_append_string(struct buf *buf, const void *data, size_t len) {
    buf_append_u32(buf, (uint32_t)len);
    buf_append(buf, data, len);
}

static void buf_append_cstring(struct buf *buf, const char *text) {
    buf_append_string(buf, text, strlen(text));
}

static void buf_append_mpint_bytes(struct buf *buf, const unsigned char *data,
                                   size_t len) {
    while (len > 0 && data[0] == 0) {
        data++;
        len--;
    }
    if (len == 0) {
        buf_append_u32(buf, 0);
        return;
    }
    if (data[0] & 0x80) {
        buf_append_u32(buf, (uint32_t)len + 1);
        buf_append_u8(buf, 0);
    } else {
        buf_append_u32(buf, (uint32_t)len);
    }
    buf_append(buf, data, len);
}

static int buf_append_mpint_mpi(struct buf *buf, const mbedtls_mpi *value) {
    size_t size = mbedtls_mpi_size(value);
    unsigned char *bytes = xmalloc(size ? size : 1);
    if (size && mbedtls_mpi_write_binary(value, bytes, size) != 0) {
        free(bytes);
        return -1;
    }
    buf_append_mpint_bytes(buf, bytes, size);
    free(bytes);
    return 0;
}

static int reader_u8(struct reader *reader, unsigned int *value) {
    if (reader->pos + 1 > reader->len) return -1;
    *value = reader->data[reader->pos++];
    return 0;
}

static int reader_u32(struct reader *reader, uint32_t *value) {
    if (reader->pos + 4 > reader->len) return -1;
    const unsigned char *p = reader->data + reader->pos;
    *value = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
             ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    reader->pos += 4;
    return 0;
}

static int reader_string(struct reader *reader, const unsigned char **data,
                         size_t *len) {
    uint32_t size;
    if (reader_u32(reader, &size) != 0) return -1;
    if (reader->pos + size > reader->len) return -1;
    *data = reader->data + reader->pos;
    *len = size;
    reader->pos += size;
    return 0;
}

static int reader_cstring(struct reader *reader, char **text) {
    const unsigned char *data;
    size_t len;
    if (reader_string(reader, &data, &len) != 0) return -1;
    *text = xstrndup((const char *)data, len);
    return 0;
}

static const char base64_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *base64_encode(const unsigned char *data, size_t len, int padding) {
    size_t out_len = ((len + 2) / 3) * 4;
    char *out = xmalloc(out_len + 1);
    size_t i = 0;
    size_t j = 0;
    while (i + 3 <= len) {
        uint32_t value = ((uint32_t)data[i] << 16) |
                         ((uint32_t)data[i + 1] << 8) | data[i + 2];
        out[j++] = base64_alphabet[(value >> 18) & 63];
        out[j++] = base64_alphabet[(value >> 12) & 63];
        out[j++] = base64_alphabet[(value >> 6) & 63];
        out[j++] = base64_alphabet[value & 63];
        i += 3;
    }
    if (i < len) {
        uint32_t value = (uint32_t)data[i] << 16;
        int rest = (int)(len - i);
        if (rest == 2) value |= (uint32_t)data[i + 1] << 8;
        out[j++] = base64_alphabet[(value >> 18) & 63];
        out[j++] = base64_alphabet[(value >> 12) & 63];
        if (rest == 2) out[j++] = base64_alphabet[(value >> 6) & 63];
        else if (padding) out[j++] = '=';
        if (padding) out[j++] = '=';
    }
    out[j] = 0;
    return out;
}

static int base64_value(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int base64_decode(const char *text, unsigned char **data, size_t *len) {
    struct buf out;
    buf_init(&out);
    int values[4];
    int count = 0;
    for (const char *p = text; *p; p++) {
        if (isspace((unsigned char)*p)) continue;
        if (*p == '=') break;
        int value = base64_value((unsigned char)*p);
        if (value < 0) {
            buf_free(&out);
            return -1;
        }
        values[count++] = value;
        if (count == 4) {
            unsigned char bytes[3];
            bytes[0] = (unsigned char)((values[0] << 2) | (values[1] >> 4));
            bytes[1] = (unsigned char)((values[1] << 4) | (values[2] >> 2));
            bytes[2] = (unsigned char)((values[2] << 6) | values[3]);
            buf_append(&out, bytes, 3);
            count = 0;
        }
    }
    if (count == 1) {
        buf_free(&out);
        return -1;
    }
    if (count >= 2) {
        unsigned char byte = (unsigned char)((values[0] << 2) | (values[1] >> 4));
        buf_append(&out, &byte, 1);
    }
    if (count == 3) {
        unsigned char byte = (unsigned char)((values[1] << 4) | (values[2] >> 2));
        buf_append(&out, &byte, 1);
    }
    *data = out.data;
    *len = out.len;
    return 0;
}

static void secure_zero(void *data, size_t len) {
    volatile unsigned char *p = data;
    while (len--) *p++ = 0;
}

static char *home_dir(void) {
    const char *home = getenv("HOME");
    if (home && home[0]) return xstrdup(home);
    return xstrdup(getuid() == 0 ? "/root" : "/home/user");
}

static char *expand_home(const char *path) {
    if (path[0] == '~' && (path[1] == '/' || path[1] == 0)) {
        char *home = home_dir();
        size_t size = strlen(home) + strlen(path) + 1;
        char *out = xmalloc(size);
        snprintf(out, size, "%s%s", home, path + 1);
        free(home);
        return out;
    }
    return xstrdup(path);
}

static int mkdir_p(const char *path, int mode) {
    char *copy = xstrdup(path);
    size_t len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/') copy[--len] = 0;
    for (size_t i = 1; i < len; i++) {
        if (copy[i] == '/') {
            copy[i] = 0;
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                free(copy);
                return -1;
            }
            copy[i] = '/';
        }
    }
    int result = mkdir(copy, (mode_t)mode);
    if (result != 0 && errno == EEXIST) result = 0;
    free(copy);
    return result;
}

static void restore_terminal(void) {
    if (raw_terminal_active && saved_termios_valid) {
        tcsetattr(0, TCSANOW, &saved_termios);
        raw_terminal_active = 0;
    }
}

static void signal_handler(int signum) {
    signal_received = signum;
}

static int read_line_from_tty(const char *prompt, int echo, char *buffer,
                              size_t size) {
    int tty_fd = open("/dev/tty", O_RDWR);
    int input_fd = tty_fd >= 0 ? tty_fd : 0;
    int output_fd = tty_fd >= 0 ? tty_fd : 2;
    struct termios original;
    int have_termios = tcgetattr(input_fd, &original) == 0;
    if (prompt) {
        ssize_t ignored = write(output_fd, prompt, strlen(prompt));
        (void)ignored;
    }
    if (have_termios && !echo) {
        struct termios changed = original;
        changed.c_lflag &= ~(unsigned int)ECHO;
        tcsetattr(input_fd, TCSANOW, &changed);
    }
    size_t len = 0;
    int result = -1;
    while (len + 1 < size) {
        char c;
        ssize_t count = read(input_fd, &c, 1);
        if (count < 0) {
            if (errno == EINTR && !signal_received) continue;
            break;
        }
        if (count == 0) break;
        if (c == '\n' || c == '\r') {
            result = 0;
            break;
        }
        if (c == 3) break;
        if (c == 4 && len == 0) break;
        if (c == 127 || c == 8) {
            if (len > 0) len--;
            continue;
        }
        buffer[len++] = c;
    }
    buffer[len] = 0;
    if (have_termios && !echo) tcsetattr(input_fd, TCSANOW, &original);
    ssize_t ignored = write(output_fd, "\n", 1);
    (void)ignored;
    if (tty_fd >= 0) close(tty_fd);
    return result;
}

static char *trim(char *text) {
    while (*text && isspace((unsigned char)*text)) text++;
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1])) text[--len] = 0;
    return text;
}

static int parse_yes_no(const char *value, int *result) {
    if (strcasecmp(value, "yes") == 0 || strcasecmp(value, "true") == 0 ||
        strcmp(value, "1") == 0) {
        *result = 1;
        return 0;
    }
    if (strcasecmp(value, "no") == 0 || strcasecmp(value, "false") == 0 ||
        strcmp(value, "0") == 0) {
        *result = 0;
        return 0;
    }
    return -1;
}

static unsigned long long parse_size_value(const char *value, int *ok) {
    char *end = NULL;
    unsigned long long result = strtoull(value, &end, 10);
    *ok = 1;
    if (end == value) {
        *ok = 0;
        return 0;
    }
    if (*end) {
        unsigned long long multiplier = 0;
        if ((*end == 'K' || *end == 'k') && !end[1]) multiplier = 1024ULL;
        else if ((*end == 'M' || *end == 'm') && !end[1]) multiplier = 1024ULL * 1024ULL;
        else if ((*end == 'G' || *end == 'g') && !end[1]) multiplier = 1024ULL * 1024ULL * 1024ULL;
        else {
            *ok = 0;
            return 0;
        }
        result *= multiplier;
    }
    return result;
}

static void add_identity(struct options *options, const char *path, int explicit_flag) {
    if (options->identity_count >= 16) return;
    int index = options->identity_count++;
    options->identity_files[index] = expand_home(path);
    options->identity_explicit[index] = explicit_flag;
}

static int apply_option(struct options *options, const char *keyword,
                        const char *value, int force) {
    int yes_no;
    int ok;
    if (strcasecmp(keyword, "HostName") == 0) {
        if (!force && (options->set_mask & OPT_HOSTNAME)) return 0;
        free(options->hostname);
        options->hostname = xstrdup(value);
        options->set_mask |= OPT_HOSTNAME;
    } else if (strcasecmp(keyword, "User") == 0) {
        if (!force && (options->set_mask & OPT_USER)) return 0;
        free(options->user);
        options->user = xstrdup(value);
        options->set_mask |= OPT_USER;
    } else if (strcasecmp(keyword, "Port") == 0) {
        if (!force && (options->set_mask & OPT_PORT)) return 0;
        int port = atoi(value);
        if (port < 1 || port > 65535) return -1;
        options->port = port;
        options->set_mask |= OPT_PORT;
    } else if (strcasecmp(keyword, "IdentityFile") == 0) {
        add_identity(options, value, force);
    } else if (strcasecmp(keyword, "StrictHostKeyChecking") == 0) {
        if (!force && (options->set_mask & OPT_STRICT)) return 0;
        free(options->strict_host_key);
        options->strict_host_key = xstrdup(value);
        options->set_mask |= OPT_STRICT;
    } else if (strcasecmp(keyword, "UserKnownHostsFile") == 0) {
        if (!force && (options->set_mask & OPT_KNOWN_HOSTS)) return 0;
        free(options->known_hosts);
        options->known_hosts = expand_home(value);
        options->set_mask |= OPT_KNOWN_HOSTS;
    } else if (strcasecmp(keyword, "ConnectTimeout") == 0) {
        if (!force && (options->set_mask & OPT_TIMEOUT)) return 0;
        options->connect_timeout = atoi(value);
        if (options->connect_timeout < 0) return -1;
        options->set_mask |= OPT_TIMEOUT;
    } else if (strcasecmp(keyword, "RekeyLimit") == 0) {
        if (!force && (options->set_mask & OPT_REKEY)) return 0;
        char *copy = xstrdup(value);
        char *space = strchr(copy, ' ');
        if (space) *space = 0;
        unsigned long long limit = parse_size_value(copy, &ok);
        free(copy);
        if (!ok || limit < 1024) return -1;
        options->rekey_limit = limit;
        options->set_mask |= OPT_REKEY;
    } else if (strcasecmp(keyword, "BatchMode") == 0) {
        if (!force && (options->set_mask & OPT_BATCH)) return 0;
        if (parse_yes_no(value, &yes_no) != 0) return -1;
        options->batch_mode = yes_no;
        options->set_mask |= OPT_BATCH;
    } else if (strcasecmp(keyword, "PreferredAuthentications") == 0) {
        if (!force && (options->set_mask & OPT_PREFERRED)) return 0;
        free(options->preferred_auth);
        options->preferred_auth = xstrdup(value);
        options->set_mask |= OPT_PREFERRED;
    } else if (strcasecmp(keyword, "KexAlgorithms") == 0) {
        if (!force && (options->set_mask & OPT_KEX)) return 0;
        free(options->kex_algorithms);
        options->kex_algorithms = xstrdup(value);
        options->set_mask |= OPT_KEX;
    } else if (strcasecmp(keyword, "HostKeyAlgorithms") == 0) {
        if (!force && (options->set_mask & OPT_HOSTKEY)) return 0;
        free(options->hostkey_algorithms);
        options->hostkey_algorithms = xstrdup(value);
        options->set_mask |= OPT_HOSTKEY;
    } else if (strcasecmp(keyword, "Ciphers") == 0) {
        if (!force && (options->set_mask & OPT_CIPHERS)) return 0;
        free(options->ciphers);
        options->ciphers = xstrdup(value);
        options->set_mask |= OPT_CIPHERS;
    } else if (strcasecmp(keyword, "ServerAliveInterval") == 0) {
        if (!force && (options->set_mask & OPT_ALIVE)) return 0;
        options->server_alive_interval = atoi(value);
        if (options->server_alive_interval < 0) return -1;
        options->set_mask |= OPT_ALIVE;
    } else if (strcasecmp(keyword, "RequestTTY") == 0) {
        if (!force && (options->set_mask & OPT_TTY)) return 0;
        if (strcasecmp(value, "yes") == 0 || strcasecmp(value, "force") == 0)
            options->request_tty = 1;
        else if (strcasecmp(value, "no") == 0)
            options->request_tty = -1;
        else if (strcasecmp(value, "auto") == 0)
            options->request_tty = 0;
        else return -1;
        options->set_mask |= OPT_TTY;
    } else if (strcasecmp(keyword, "NumberOfPasswordPrompts") == 0) {
        if (!force && (options->set_mask & OPT_PROMPTS)) return 0;
        options->password_prompts = atoi(value);
        if (options->password_prompts < 1 || options->password_prompts > 10) return -1;
        options->set_mask |= OPT_PROMPTS;
    } else {
        vlog("Ignoring unknown config option %s", keyword);
    }
    return 0;
}

static int pattern_match(const char *pattern, const char *text) {
    if (*pattern == 0) return *text == 0;
    if (*pattern == '*') {
        while (*pattern == '*') pattern++;
        if (*pattern == 0) return 1;
        for (const char *p = text; ; p++) {
            if (pattern_match(pattern, p)) return 1;
            if (*p == 0) return 0;
        }
    }
    if (*text == 0) return 0;
    if (*pattern != '?' && tolower((unsigned char)*pattern) != tolower((unsigned char)*text))
        return 0;
    return pattern_match(pattern + 1, text + 1);
}

static int host_patterns_match(char *patterns, const char *alias) {
    int matched = 0;
    char *save = NULL;
    char *token = strtok_r(patterns, " \t,", &save);
    while (token) {
        int negated = token[0] == '!';
        const char *pattern = token + (negated ? 1 : 0);
        if (pattern_match(pattern, alias)) {
            if (negated) return 0;
            matched = 1;
        }
        token = strtok_r(NULL, " \t,", &save);
    }
    return matched;
}

static void read_config_file(const char *path, const char *alias) {
    FILE *file = fopen(path, "r");
    if (!file) return;
    char line[1024];
    int active = 1;
    while (fgets(line, sizeof(line), file)) {
        char *text = trim(line);
        if (!text[0] || text[0] == '#') continue;
        char *keyword = text;
        while (*text && !isspace((unsigned char)*text) && *text != '=') text++;
        char *value;
        if (*text == '=') {
            *text++ = 0;
            value = trim(text);
        } else if (*text) {
            *text++ = 0;
            value = trim(text);
            if (value[0] == '=') value = trim(value + 1);
        } else {
            value = text;
        }
        if (strcasecmp(keyword, "Host") == 0) {
            char *patterns = xstrdup(value);
            active = host_patterns_match(patterns, alias);
            free(patterns);
            continue;
        }
        if (!active) continue;
        if (apply_option(&opt, keyword, value, 0) != 0)
            fprintf(stderr, "ssh: %s: bad option %s %s\n", path, keyword, value);
    }
    fclose(file);
}

static int name_in_list(const char *list, const char *name) {
    size_t name_len = strlen(name);
    const char *p = list;
    while (*p) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len == name_len && memcmp(p, name, len) == 0) return 1;
        if (!comma) break;
        p = comma + 1;
    }
    return 0;
}

static int negotiate(const char *client_list, const char *server_list,
                     char *result, size_t result_size) {
    const char *p = client_list;
    while (*p) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        char *name = xstrndup(p, len);
        int found = name_in_list(server_list, name);
        if (found) {
            snprintf(result, result_size, "%s", name);
            free(name);
            return 0;
        }
        free(name);
        if (!comma) break;
        p = comma + 1;
    }
    return -1;
}

static int write_all_fd(int fd, const unsigned char *data, size_t len) {
    size_t done = 0;
    while (done < len) {
        ssize_t count = write(fd, data + done, len - done);
        if (count < 0) {
            if (errno == EINTR && !signal_received) continue;
            return -1;
        }
        if (count == 0) return -1;
        done += (size_t)count;
    }
    return 0;
}

static int send_all_socket(const unsigned char *data, size_t len) {
    size_t done = 0;
    while (done < len) {
        ssize_t count = send(tr.fd, data + done, len - done, MSG_NOSIGNAL);
        if (count < 0) {
            if (errno == EINTR && !signal_received) continue;
            return -1;
        }
        if (count == 0) return -1;
        done += (size_t)count;
    }
    return 0;
}

static void increment_iv(unsigned char iv[12]) {
    for (int i = 11; i >= 4; i--) {
        iv[i]++;
        if (iv[i] != 0) break;
    }
}

static int do_kex(const unsigned char *server_kexinit, size_t server_kexinit_len);

static int send_packet(const unsigned char *payload, size_t len) {
    if (tr.established && !tr.in_kex && opt.rekey_limit > 0 &&
        tr.bytes_since_kex >= opt.rekey_limit) {
        vlog("Rekeying after %llu bytes", tr.bytes_since_kex);
        if (do_kex(NULL, 0) != 0) return -1;
    }
    size_t padding;
    if (tr.send_encrypted) {
        padding = 16 - ((1 + len) % 16);
    } else {
        padding = 16 - ((4 + 1 + len) % 16);
    }
    if (padding < 4) padding += 16;
    uint32_t packet_len = (uint32_t)(1 + len + padding);
    struct buf wire;
    buf_init(&wire);
    buf_append_u32(&wire, packet_len);
    size_t body_offset = wire.len;
    buf_append_u8(&wire, (unsigned int)padding);
    buf_append(&wire, payload, len);
    unsigned char pad[32];
    if (random_bytes(NULL, pad, padding) != 0) {
        buf_free(&wire);
        fprintf(stderr, "ssh: cannot read random bytes\n");
        return -1;
    }
    buf_append(&wire, pad, padding);
    if (tr.send_encrypted) {
        unsigned char tag[16];
        struct buf encrypted;
        buf_init(&encrypted);
        buf_reserve(&encrypted, packet_len);
        encrypted.len = packet_len;
        int ret = mbedtls_gcm_crypt_and_tag(&tr.send_gcm, MBEDTLS_GCM_ENCRYPT,
                                            packet_len, tr.send_iv, 12,
                                            wire.data, 4,
                                            wire.data + body_offset,
                                            encrypted.data, 16, tag);
        if (ret != 0) {
            buf_free(&wire);
            buf_free(&encrypted);
            fprintf(stderr, "ssh: encryption failed\n");
            return -1;
        }
        increment_iv(tr.send_iv);
        memcpy(wire.data + body_offset, encrypted.data, packet_len);
        buf_append(&wire, tag, 16);
        buf_free(&encrypted);
    }
    int result = send_all_socket(wire.data, wire.len);
    tr.bytes_since_kex += wire.len;
    buf_free(&wire);
    if (result != 0)
        fprintf(stderr, "ssh: write to %s failed: %s\n", destination_host,
                strerror(errno));
    return result;
}

static int queue_packet(const unsigned char *data, size_t len) {
    struct packet_node *node = xmalloc(sizeof(*node));
    node->data = xmalloc(len ? len : 1);
    memcpy(node->data, data, len);
    node->len = len;
    node->next = NULL;
    if (tr.queue_tail) tr.queue_tail->next = node;
    else tr.queue_head = node;
    tr.queue_tail = node;
    return 0;
}

static int fill_input(void) {
    unsigned char buffer[16384];
    ssize_t count = recv(tr.fd, buffer, sizeof(buffer), 0);
    if (count < 0) {
        if (errno == EINTR) return -2;
        fprintf(stderr, "ssh: read from %s failed: %s\n", destination_host,
                strerror(errno));
        return -1;
    }
    if (count == 0) {
        fprintf(stderr, "ssh: connection to %s closed by remote host\n",
                destination_host);
        return -1;
    }
    buf_append(&tr.inbuf, buffer, (size_t)count);
    tr.bytes_since_kex += (unsigned long long)count;
    return 0;
}

static int try_extract_packet(unsigned char **payload, size_t *len) {
    if (tr.inbuf.len < 4) return 0;
    uint32_t packet_len = ((uint32_t)tr.inbuf.data[0] << 24) |
                          ((uint32_t)tr.inbuf.data[1] << 16) |
                          ((uint32_t)tr.inbuf.data[2] << 8) |
                          (uint32_t)tr.inbuf.data[3];
    if (packet_len < 1 || packet_len > MAX_PACKET_SIZE) {
        fprintf(stderr, "ssh: invalid packet length %u from %s\n", packet_len,
                destination_host);
        return -1;
    }
    size_t total = 4 + packet_len + (tr.recv_encrypted ? 16 : 0);
    if (tr.inbuf.len < total) return 0;
    unsigned char *body = xmalloc(packet_len);
    if (tr.recv_encrypted) {
        int ret = mbedtls_gcm_auth_decrypt(&tr.recv_gcm, packet_len,
                                           tr.recv_iv, 12, tr.inbuf.data, 4,
                                           tr.inbuf.data + 4 + packet_len, 16,
                                           tr.inbuf.data + 4, body);
        if (ret != 0) {
            free(body);
            fprintf(stderr, "ssh: packet authentication failed from %s\n",
                    destination_host);
            return -1;
        }
        increment_iv(tr.recv_iv);
    } else {
        memcpy(body, tr.inbuf.data + 4, packet_len);
    }
    unsigned int padding = body[0];
    if (padding + 1 > packet_len) {
        free(body);
        fprintf(stderr, "ssh: invalid packet padding from %s\n", destination_host);
        return -1;
    }
    size_t payload_len = packet_len - 1 - padding;
    *payload = xmalloc(payload_len ? payload_len : 1);
    memcpy(*payload, body + 1, payload_len);
    *len = payload_len;
    free(body);
    size_t rest = tr.inbuf.len - total;
    if (rest) memmove(tr.inbuf.data, tr.inbuf.data + total, rest);
    tr.inbuf.len = rest;
    return 1;
}

static int read_wire_packet(unsigned char **payload, size_t *len) {
    for (;;) {
        int extracted = try_extract_packet(payload, len);
        if (extracted != 0) return extracted > 0 ? 0 : -1;
        if (signal_received) return -1;
        struct pollfd pfd;
        pfd.fd = tr.fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int ready = poll(&pfd, 1, -1);
        if (ready < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "ssh: poll failed: %s\n", strerror(errno));
            return -1;
        }
        if (fill_input() == -1) return -1;
    }
}

static int read_raw_packet(unsigned char **payload, size_t *len) {
    if (tr.queue_head) {
        struct packet_node *node = tr.queue_head;
        tr.queue_head = node->next;
        if (!tr.queue_head) tr.queue_tail = NULL;
        *payload = node->data;
        *len = node->len;
        free(node);
        return 0;
    }
    return read_wire_packet(payload, len);
}

static int handle_transport_packet(const unsigned char *payload, size_t len,
                                   int *handled) {
    *handled = 0;
    if (len < 1) return -1;
    unsigned int type = payload[0];
    if (type == 1) {
        struct reader reader = {payload, len, 1};
        uint32_t reason;
        char *message = NULL;
        char *language = NULL;
        if (reader_u32(&reader, &reason) == 0 &&
            reader_cstring(&reader, &message) == 0) {
            fprintf(stderr, "ssh: disconnected from %s: %s\n", destination_host,
                    message);
        } else {
            fprintf(stderr, "ssh: disconnected from %s\n", destination_host);
        }
        free(message);
        free(language);
        return -1;
    }
    if (type == 2 || type == 4 || type == 7) {
        *handled = 1;
        return 0;
    }
    if (type == 80) {
        struct reader reader = {payload, len, 1};
        char *name = NULL;
        unsigned int want_reply = 0;
        if (reader_cstring(&reader, &name) != 0 ||
            reader_u8(&reader, &want_reply) != 0) {
            free(name);
            return -1;
        }
        vlog("Global request %s", name);
        free(name);
        if (want_reply) {
            unsigned char reply = 82;
            if (send_packet(&reply, 1) != 0) return -1;
        }
        *handled = 1;
        return 0;
    }
    if (type == 20 && tr.established && !tr.in_kex) {
        if (do_kex(payload, len) != 0) return -1;
        *handled = 1;
        return 0;
    }
    return 0;
}

static int read_packet(unsigned char **payload, size_t *len) {
    for (;;) {
        if (read_raw_packet(payload, len) != 0) return -1;
        int handled = 0;
        if (handle_transport_packet(*payload, *len, &handled) != 0) {
            free(*payload);
            *payload = NULL;
            return -1;
        }
        if (!handled) return 0;
        free(*payload);
        *payload = NULL;
    }
}

static void hash_sha256(const unsigned char *data, size_t len, unsigned char out[32]) {
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, data, len);
    mbedtls_sha256_finish(&ctx, out);
    mbedtls_sha256_free(&ctx);
}

static void hash_sha512(const unsigned char *data, size_t len, unsigned char out[64]) {
    mbedtls_sha512_context ctx;
    mbedtls_sha512_init(&ctx);
    mbedtls_sha512_starts(&ctx, 0);
    mbedtls_sha512_update(&ctx, data, len);
    mbedtls_sha512_finish(&ctx, out);
    mbedtls_sha512_free(&ctx);
}

static char *host_key_fingerprint(const unsigned char *blob, size_t len) {
    unsigned char digest[32];
    hash_sha256(blob, len, digest);
    char *encoded = base64_encode(digest, 32, 0);
    size_t size = strlen(encoded) + 8;
    char *out = xmalloc(size);
    snprintf(out, size, "SHA256:%s", encoded);
    free(encoded);
    return out;
}

static const char *host_key_type_name(const char *algorithm) {
    if (strncmp(algorithm, "rsa-sha2-", 9) == 0) return "ssh-rsa";
    return algorithm;
}

static const char *host_key_display_name(const char *algorithm) {
    if (strncmp(algorithm, "ecdsa-", 6) == 0) return "ECDSA";
    if (strncmp(algorithm, "rsa-", 4) == 0 || strcmp(algorithm, "ssh-rsa") == 0)
        return "RSA";
    return algorithm;
}

static void known_hosts_host(char *buffer, size_t size) {
    if (opt.port == 22) snprintf(buffer, size, "%s", destination_host);
    else snprintf(buffer, size, "[%s]:%d", destination_host, opt.port);
}

static int check_known_hosts(const char *algorithm, const unsigned char *blob,
                             size_t blob_len) {
    const char *path = opt.known_hosts;
    char host_field[600];
    known_hosts_host(host_field, sizeof(host_field));
    char *fingerprint = host_key_fingerprint(blob, blob_len);
    const char *key_type = host_key_type_name(algorithm);
    int host_seen = 0;
    int match = 0;
    int conflict = 0;
    if (strcmp(path, "/dev/null") != 0) {
        FILE *file = fopen(path, "r");
        if (file) {
            char line[8192];
            while (fgets(line, sizeof(line), file)) {
                char *text = trim(line);
                if (!text[0] || text[0] == '#') continue;
                char *save = NULL;
                char *hosts = strtok_r(text, " \t", &save);
                char *type = strtok_r(NULL, " \t", &save);
                char *encoded = strtok_r(NULL, " \t", &save);
                if (!hosts || !type || !encoded) continue;
                if (hosts[0] == '|') continue;
                char *hosts_copy = xstrdup(hosts);
                int this_host = host_patterns_match(hosts_copy, host_field);
                free(hosts_copy);
                if (!this_host) continue;
                host_seen = 1;
                if (strcmp(type, key_type) != 0) continue;
                unsigned char *stored = NULL;
                size_t stored_len = 0;
                if (base64_decode(encoded, &stored, &stored_len) != 0) continue;
                if (stored_len == blob_len && memcmp(stored, blob, blob_len) == 0)
                    match = 1;
                else
                    conflict = 1;
                free(stored);
            }
            fclose(file);
        }
    }
    if (match) {
        vlog("Host %s key is known and matches %s", host_field, fingerprint);
        free(fingerprint);
        return 0;
    }
    if (conflict) {
        fprintf(stderr, "@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@\n");
        fprintf(stderr, "@    WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED!     @\n");
        fprintf(stderr, "@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@\n");
        fprintf(stderr, "IT IS POSSIBLE THAT SOMEONE IS DOING SOMETHING NASTY!\n");
        fprintf(stderr, "Someone could be eavesdropping on you right now (man-in-the-middle attack)!\n");
        fprintf(stderr, "It is also possible that a host key has just been changed.\n");
        fprintf(stderr, "The fingerprint for the %s key sent by the remote host is\n%s.\n",
                host_key_display_name(algorithm), fingerprint);
        fprintf(stderr, "Please contact your system administrator.\n");
        fprintf(stderr, "Add correct host key in %s to get rid of this message.\n", path);
        fprintf(stderr, "Host key verification failed.\n");
        free(fingerprint);
        return -1;
    }
    const char *mode = opt.strict_host_key ? opt.strict_host_key : "ask";
    int accept = 0;
    if (strcasecmp(mode, "accept-new") == 0 || strcasecmp(mode, "no") == 0 ||
        strcasecmp(mode, "off") == 0) {
        accept = 1;
    } else if (strcasecmp(mode, "yes") == 0) {
        fprintf(stderr, "No %s host key is known for %s and you have requested strict checking.\n",
                host_key_display_name(algorithm), host_field);
        fprintf(stderr, "Host key verification failed.\n");
        free(fingerprint);
        return -1;
    } else if (strcasecmp(mode, "ask") == 0) {
        if (opt.batch_mode || !isatty(0)) {
            fprintf(stderr, "Host key verification failed for %s (%s).\n",
                    host_field, fingerprint);
            free(fingerprint);
            return -1;
        }
        fprintf(stderr, "The authenticity of host '%s' can't be established.\n",
                host_field);
        fprintf(stderr, "%s key fingerprint is %s.\n",
                host_key_display_name(algorithm), fingerprint);
        char answer[256];
        if (read_line_from_tty("Are you sure you want to continue connecting (yes/no/[fingerprint])? ",
                               1, answer, sizeof(answer)) != 0) {
            fprintf(stderr, "Host key verification failed.\n");
            free(fingerprint);
            return -1;
        }
        char *trimmed = trim(answer);
        if (strcasecmp(trimmed, "yes") == 0 || strcmp(trimmed, fingerprint) == 0)
            accept = 1;
        if (!accept) {
            fprintf(stderr, "Host key verification failed.\n");
            free(fingerprint);
            return -1;
        }
    } else {
        fprintf(stderr, "ssh: unsupported StrictHostKeyChecking value %s\n", mode);
        free(fingerprint);
        return -1;
    }
    (void)host_seen;
    if (strcmp(path, "/dev/null") == 0) {
        fprintf(stderr, "Warning: Permanently added '%s' (%s) to the list of known hosts.\n",
                host_field, host_key_display_name(algorithm));
        free(fingerprint);
        return 0;
    }
    char *path_copy = xstrdup(path);
    char *slash = strrchr(path_copy, '/');
    if (slash && slash != path_copy) {
        *slash = 0;
        mkdir_p(path_copy, 0700);
        chmod(path_copy, 0700);
    }
    free(path_copy);
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd < 0) {
        fprintf(stderr, "ssh: cannot write known hosts file %s: %s\n", path,
                strerror(errno));
        free(fingerprint);
        return -1;
    }
    char *encoded = base64_encode(blob, blob_len, 1);
    size_t line_size = strlen(host_field) + strlen(key_type) + strlen(encoded) + 4;
    char *line = xmalloc(line_size);
    snprintf(line, line_size, "%s %s %s\n", host_field, key_type, encoded);
    int write_result = write_all_fd(fd, (unsigned char *)line, strlen(line));
    close(fd);
    chmod(path, 0600);
    free(line);
    free(encoded);
    if (write_result != 0) {
        fprintf(stderr, "ssh: cannot write known hosts file %s: %s\n", path,
                strerror(errno));
        free(fingerprint);
        return -1;
    }
    fprintf(stderr, "Warning: Permanently added '%s' (%s) to the list of known hosts.\n",
            host_field, host_key_display_name(algorithm));
    free(fingerprint);
    return 0;
}

static int verify_host_signature(const char *algorithm,
                                 const unsigned char *blob, size_t blob_len,
                                 const unsigned char *signature_blob,
                                 size_t signature_len,
                                 const unsigned char *hash, size_t hash_len) {
    struct reader blob_reader = {blob, blob_len, 0};
    char *blob_type = NULL;
    if (reader_cstring(&blob_reader, &blob_type) != 0) return -1;
    struct reader sig_reader = {signature_blob, signature_len, 0};
    char *sig_algorithm = NULL;
    const unsigned char *signature = NULL;
    size_t signature_size = 0;
    if (reader_cstring(&sig_reader, &sig_algorithm) != 0 ||
        reader_string(&sig_reader, &signature, &signature_size) != 0) {
        free(blob_type);
        free(sig_algorithm);
        return -1;
    }
    int result = -1;
    if (strcmp(sig_algorithm, algorithm) != 0) {
        fprintf(stderr, "ssh: host key signature algorithm %s does not match %s\n",
                sig_algorithm, algorithm);
        goto done;
    }
    if (strncmp(algorithm, "ecdsa-sha2-", 11) == 0) {
        const char *curve_name = algorithm + 11;
        mbedtls_ecp_group_id group_id;
        mbedtls_md_type_t md_type;
        if (strcmp(curve_name, "nistp256") == 0) {
            group_id = MBEDTLS_ECP_DP_SECP256R1;
            md_type = MBEDTLS_MD_SHA256;
        } else if (strcmp(curve_name, "nistp384") == 0) {
            group_id = MBEDTLS_ECP_DP_SECP384R1;
            md_type = MBEDTLS_MD_SHA384;
        } else if (strcmp(curve_name, "nistp521") == 0) {
            group_id = MBEDTLS_ECP_DP_SECP521R1;
            md_type = MBEDTLS_MD_SHA512;
        } else {
            goto done;
        }
        char *blob_curve = NULL;
        const unsigned char *point = NULL;
        size_t point_len = 0;
        if (reader_cstring(&blob_reader, &blob_curve) != 0 ||
            reader_string(&blob_reader, &point, &point_len) != 0 ||
            strcmp(blob_curve, curve_name) != 0 ||
            strcmp(blob_type, algorithm) != 0) {
            free(blob_curve);
            goto done;
        }
        free(blob_curve);
        struct reader inner = {signature, signature_size, 0};
        const unsigned char *r_bytes = NULL;
        const unsigned char *s_bytes = NULL;
        size_t r_len = 0;
        size_t s_len = 0;
        if (reader_string(&inner, &r_bytes, &r_len) != 0 ||
            reader_string(&inner, &s_bytes, &s_len) != 0) goto done;
        mbedtls_ecp_group group;
        mbedtls_ecp_point q;
        mbedtls_mpi r;
        mbedtls_mpi s;
        mbedtls_ecp_group_init(&group);
        mbedtls_ecp_point_init(&q);
        mbedtls_mpi_init(&r);
        mbedtls_mpi_init(&s);
        if (mbedtls_ecp_group_load(&group, group_id) == 0 &&
            mbedtls_ecp_point_read_binary(&group, &q, point, point_len) == 0 &&
            mbedtls_mpi_read_binary(&r, r_bytes, r_len) == 0 &&
            mbedtls_mpi_read_binary(&s, s_bytes, s_len) == 0) {
            unsigned char digest[64];
            size_t digest_len;
            if (md_type == MBEDTLS_MD_SHA256) {
                hash_sha256(hash, hash_len, digest);
                digest_len = 32;
            } else if (md_type == MBEDTLS_MD_SHA512) {
                hash_sha512(hash, hash_len, digest);
                digest_len = 64;
            } else {
                mbedtls_sha512_context ctx;
                mbedtls_sha512_init(&ctx);
                mbedtls_sha512_starts(&ctx, 1);
                mbedtls_sha512_update(&ctx, hash, hash_len);
                mbedtls_sha512_finish(&ctx, digest);
                mbedtls_sha512_free(&ctx);
                digest_len = 48;
            }
            if (mbedtls_ecdsa_verify(&group, digest, digest_len, &q, &r, &s) == 0)
                result = 0;
        }
        mbedtls_mpi_free(&r);
        mbedtls_mpi_free(&s);
        mbedtls_ecp_point_free(&q);
        mbedtls_ecp_group_free(&group);
    } else if (strcmp(algorithm, "rsa-sha2-256") == 0 ||
               strcmp(algorithm, "rsa-sha2-512") == 0) {
        if (strcmp(blob_type, "ssh-rsa") != 0) goto done;
        const unsigned char *e_bytes = NULL;
        const unsigned char *n_bytes = NULL;
        size_t e_len = 0;
        size_t n_len = 0;
        if (reader_string(&blob_reader, &e_bytes, &e_len) != 0 ||
            reader_string(&blob_reader, &n_bytes, &n_len) != 0) goto done;
        mbedtls_rsa_context rsa;
        mbedtls_rsa_init(&rsa);
        mbedtls_mpi e;
        mbedtls_mpi n;
        mbedtls_mpi_init(&e);
        mbedtls_mpi_init(&n);
        mbedtls_md_type_t md_type = strcmp(algorithm, "rsa-sha2-256") == 0
                                        ? MBEDTLS_MD_SHA256
                                        : MBEDTLS_MD_SHA512;
        unsigned char digest[64];
        size_t digest_len;
        if (md_type == MBEDTLS_MD_SHA256) {
            hash_sha256(hash, hash_len, digest);
            digest_len = 32;
        } else {
            hash_sha512(hash, hash_len, digest);
            digest_len = 64;
        }
        if (mbedtls_mpi_read_binary(&e, e_bytes, e_len) == 0 &&
            mbedtls_mpi_read_binary(&n, n_bytes, n_len) == 0 &&
            mbedtls_rsa_import(&rsa, &n, NULL, NULL, NULL, &e) == 0 &&
            mbedtls_rsa_complete(&rsa) == 0 &&
            mbedtls_rsa_check_pubkey(&rsa) == 0 &&
            mbedtls_rsa_pkcs1_verify(&rsa, md_type, (unsigned int)digest_len,
                                     digest, signature) == 0)
            result = 0;
        mbedtls_mpi_free(&e);
        mbedtls_mpi_free(&n);
        mbedtls_rsa_free(&rsa);
    } else {
        fprintf(stderr, "ssh: unsupported host key algorithm %s\n", algorithm);
    }
done:
    free(blob_type);
    free(sig_algorithm);
    if (result != 0)
        fprintf(stderr, "ssh: host key signature verification failed for %s\n",
                destination_host);
    return result;
}

static void build_kexinit(struct buf *payload) {
    buf_append_u8(payload, 20);
    unsigned char cookie[16];
    random_bytes(NULL, cookie, sizeof(cookie));
    buf_append(payload, cookie, sizeof(cookie));
    buf_append_cstring(payload, opt.kex_algorithms);
    buf_append_cstring(payload, opt.hostkey_algorithms);
    buf_append_cstring(payload, opt.ciphers);
    buf_append_cstring(payload, opt.ciphers);
    buf_append_cstring(payload, DEFAULT_MACS);
    buf_append_cstring(payload, DEFAULT_MACS);
    buf_append_cstring(payload, "none");
    buf_append_cstring(payload, "none");
    buf_append_cstring(payload, "");
    buf_append_cstring(payload, "");
    buf_append_u8(payload, 0);
    buf_append_u32(payload, 0);
}

static int parse_kexinit(const unsigned char *payload, size_t len,
                         char lists[10][1024]) {
    struct reader reader = {payload, len, 0};
    unsigned int type;
    if (reader_u8(&reader, &type) != 0 || type != 20) return -1;
    if (reader.pos + 16 > reader.len) return -1;
    reader.pos += 16;
    for (int i = 0; i < 10; i++) {
        char *text = NULL;
        if (reader_cstring(&reader, &text) != 0) return -1;
        snprintf(lists[i], 1024, "%s", text);
        free(text);
    }
    return 0;
}

static int cipher_key_len(const char *cipher) {
    if (strcmp(cipher, "aes256-gcm@openssh.com") == 0) return 32;
    if (strcmp(cipher, "aes128-gcm@openssh.com") == 0) return 16;
    return -1;
}

static void derive_key(const struct buf *shared_mpint,
                       const unsigned char *hash, size_t hash_len,
                       char letter, const unsigned char *session_id,
                       size_t session_id_len, unsigned char *out, size_t out_len) {
    size_t done = 0;
    unsigned char previous[32];
    size_t previous_len = 0;
    while (done < out_len) {
        mbedtls_sha256_context ctx;
        mbedtls_sha256_init(&ctx);
        mbedtls_sha256_starts(&ctx, 0);
        mbedtls_sha256_update(&ctx, shared_mpint->data, shared_mpint->len);
        mbedtls_sha256_update(&ctx, hash, hash_len);
        if (previous_len == 0) {
            mbedtls_sha256_update(&ctx, (unsigned char *)&letter, 1);
            mbedtls_sha256_update(&ctx, session_id, session_id_len);
        } else {
            mbedtls_sha256_update(&ctx, previous, previous_len);
        }
        mbedtls_sha256_finish(&ctx, previous);
        mbedtls_sha256_free(&ctx);
        previous_len = 32;
        size_t take = out_len - done;
        if (take > 32) take = 32;
        memcpy(out + done, previous, take);
        done += take;
    }
}

static int do_kex(const unsigned char *server_kexinit, size_t server_kexinit_len) {
    int was_established = tr.established;
    tr.in_kex = 1;
    struct buf client_kexinit;
    buf_init(&client_kexinit);
    build_kexinit(&client_kexinit);
    unsigned char *server_payload = NULL;
    size_t server_payload_len = 0;
    if (server_kexinit) {
        server_payload = xmalloc(server_kexinit_len);
        memcpy(server_payload, server_kexinit, server_kexinit_len);
        server_payload_len = server_kexinit_len;
    }
    int result = -1;
    char server_lists[10][1024];
    char kex_alg[128];
    char hostkey_alg[128];
    char cipher_c2s[128];
    char cipher_s2c[128];
    char mac_alg[128];
    char compression[128];
    mbedtls_ecp_group group;
    mbedtls_mpi private_key;
    mbedtls_ecp_point public_key;
    mbedtls_ecp_point peer_key;
    mbedtls_mpi shared;
    mbedtls_mpi shared_k;
    int group_ready = 0;
    struct buf public_bytes;
    struct buf shared_mpint;
    buf_init(&public_bytes);
    buf_init(&shared_mpint);
    mbedtls_ecp_group_init(&group);
    mbedtls_mpi_init(&private_key);
    mbedtls_ecp_point_init(&public_key);
    mbedtls_ecp_point_init(&peer_key);
    mbedtls_mpi_init(&shared);
    mbedtls_mpi_init(&shared_k);
    if (send_packet(client_kexinit.data, client_kexinit.len) != 0) goto done;
    while (!server_payload) {
        unsigned char *packet = NULL;
        size_t packet_len = 0;
        if (read_wire_packet(&packet, &packet_len) != 0) goto done;
        if (packet_len >= 1 && packet[0] == 20) {
            server_payload = packet;
            server_payload_len = packet_len;
        } else if (packet_len >= 1 && (packet[0] == 2 || packet[0] == 4)) {
            free(packet);
        } else if (packet_len >= 1 && packet[0] == 1) {
            int handled = 0;
            handle_transport_packet(packet, packet_len, &handled);
            free(packet);
            goto done;
        } else {
            queue_packet(packet, packet_len);
            free(packet);
        }
    }
    if (parse_kexinit(server_payload, server_payload_len, server_lists) != 0) {
        fprintf(stderr, "ssh: invalid KEXINIT from %s\n", destination_host);
        goto done;
    }
    if (negotiate(opt.kex_algorithms, server_lists[0], kex_alg, sizeof(kex_alg)) != 0 ||
        negotiate(opt.hostkey_algorithms, server_lists[1], hostkey_alg, sizeof(hostkey_alg)) != 0 ||
        negotiate(opt.ciphers, server_lists[2], cipher_c2s, sizeof(cipher_c2s)) != 0 ||
        negotiate(opt.ciphers, server_lists[3], cipher_s2c, sizeof(cipher_s2c)) != 0 ||
        negotiate(DEFAULT_MACS, server_lists[4], mac_alg, sizeof(mac_alg)) != 0 ||
        negotiate("none", server_lists[6], compression, sizeof(compression)) != 0) {
        fprintf(stderr, "ssh: no matching key exchange method found. Their offer: %s %s %s\n",
                server_lists[0], server_lists[1], server_lists[2]);
        goto done;
    }
    vlog("kex: algorithm: %s", kex_alg);
    vlog("kex: host key algorithm: %s", hostkey_alg);
    vlog("kex: ciphers c2s: %s MAC: %s compression: none", cipher_c2s, mac_alg);
    vlog("kex: ciphers s2c: %s MAC: %s compression: none", cipher_s2c, mac_alg);
    mbedtls_ecp_group_id group_id;
    int is_curve25519 = strcmp(kex_alg, "curve25519-sha256") == 0;
    if (is_curve25519) group_id = MBEDTLS_ECP_DP_CURVE25519;
    else if (strcmp(kex_alg, "ecdh-sha2-nistp256") == 0) group_id = MBEDTLS_ECP_DP_SECP256R1;
    else {
        fprintf(stderr, "ssh: unsupported key exchange algorithm %s\n", kex_alg);
        goto done;
    }
    if (mbedtls_ecp_group_load(&group, group_id) != 0) goto done;
    group_ready = 1;
    if (mbedtls_ecdh_gen_public(&group, &private_key, &public_key,
                                random_bytes, NULL) != 0) {
        fprintf(stderr, "ssh: cannot generate ephemeral key\n");
        goto done;
    }
    unsigned char point_buffer[256];
    size_t point_len = 0;
    if (mbedtls_ecp_point_write_binary(&group, &public_key,
                                       MBEDTLS_ECP_PF_UNCOMPRESSED,
                                       &point_len, point_buffer,
                                       sizeof(point_buffer)) != 0) goto done;
    buf_append(&public_bytes, point_buffer, point_len);
    struct buf init_packet;
    buf_init(&init_packet);
    buf_append_u8(&init_packet, 30);
    buf_append_string(&init_packet, public_bytes.data, public_bytes.len);
    int init_sent = send_packet(init_packet.data, init_packet.len);
    buf_free(&init_packet);
    if (init_sent != 0) goto done;
    unsigned char *reply = NULL;
    size_t reply_len = 0;
    while (!reply) {
        unsigned char *packet = NULL;
        size_t packet_len = 0;
        if (read_wire_packet(&packet, &packet_len) != 0) goto done;
        if (packet_len >= 1 && packet[0] == 31) {
            reply = packet;
            reply_len = packet_len;
        } else if (packet_len >= 1 && (packet[0] == 2 || packet[0] == 4)) {
            free(packet);
        } else if (packet_len >= 1 && packet[0] == 1) {
            int handled = 0;
            handle_transport_packet(packet, packet_len, &handled);
            free(packet);
            goto done;
        } else {
            queue_packet(packet, packet_len);
            free(packet);
        }
    }
    struct reader reply_reader = {reply, reply_len, 1};
    const unsigned char *host_blob = NULL;
    const unsigned char *peer_bytes = NULL;
    const unsigned char *signature_blob = NULL;
    size_t host_blob_len = 0;
    size_t peer_len = 0;
    size_t signature_len = 0;
    if (reader_string(&reply_reader, &host_blob, &host_blob_len) != 0 ||
        reader_string(&reply_reader, &peer_bytes, &peer_len) != 0 ||
        reader_string(&reply_reader, &signature_blob, &signature_len) != 0) {
        fprintf(stderr, "ssh: invalid key exchange reply from %s\n", destination_host);
        free(reply);
        goto done;
    }
    if (mbedtls_ecp_point_read_binary(&group, &peer_key, peer_bytes, peer_len) != 0 ||
        mbedtls_ecdh_compute_shared(&group, &shared, &peer_key, &private_key,
                                    random_bytes, NULL) != 0 ||
        mbedtls_mpi_cmp_int(&shared, 0) == 0) {
        fprintf(stderr, "ssh: key exchange failed with %s\n", destination_host);
        free(reply);
        goto done;
    }
    if (is_curve25519) {
        unsigned char shared_le[32];
        if (mbedtls_mpi_write_binary_le(&shared, shared_le, sizeof(shared_le)) != 0 ||
            mbedtls_mpi_read_binary(&shared_k, shared_le, sizeof(shared_le)) != 0) {
            free(reply);
            goto done;
        }
        secure_zero(shared_le, sizeof(shared_le));
    } else {
        if (mbedtls_mpi_copy(&shared_k, &shared) != 0) {
            free(reply);
            goto done;
        }
    }
    if (buf_append_mpint_mpi(&shared_mpint, &shared_k) != 0) {
        free(reply);
        goto done;
    }
    struct buf exchange;
    buf_init(&exchange);
    buf_append_cstring(&exchange, CLIENT_BANNER);
    buf_append_cstring(&exchange, tr.server_banner);
    buf_append_string(&exchange, client_kexinit.data, client_kexinit.len);
    buf_append_string(&exchange, server_payload, server_payload_len);
    buf_append_string(&exchange, host_blob, host_blob_len);
    buf_append_string(&exchange, public_bytes.data, public_bytes.len);
    buf_append_string(&exchange, peer_bytes, peer_len);
    buf_append(&exchange, shared_mpint.data, shared_mpint.len);
    unsigned char hash[32];
    hash_sha256(exchange.data, exchange.len, hash);
    buf_free(&exchange);
    if (verify_host_signature(hostkey_alg, host_blob, host_blob_len,
                              signature_blob, signature_len, hash, 32) != 0) {
        free(reply);
        goto done;
    }
    if (check_known_hosts(hostkey_alg, host_blob, host_blob_len) != 0) {
        free(reply);
        goto done;
    }
    free(reply);
    if (!was_established) {
        memcpy(tr.session_id, hash, 32);
        tr.session_id_len = 32;
    }
    int send_key_len = cipher_key_len(cipher_c2s);
    int recv_key_len = cipher_key_len(cipher_s2c);
    if (send_key_len < 0 || recv_key_len < 0) goto done;
    unsigned char send_iv[12];
    unsigned char recv_iv[12];
    unsigned char send_key[32];
    unsigned char recv_key[32];
    derive_key(&shared_mpint, hash, 32, 'A', tr.session_id, tr.session_id_len,
               send_iv, sizeof(send_iv));
    derive_key(&shared_mpint, hash, 32, 'B', tr.session_id, tr.session_id_len,
               recv_iv, sizeof(recv_iv));
    derive_key(&shared_mpint, hash, 32, 'C', tr.session_id, tr.session_id_len,
               send_key, (size_t)send_key_len);
    derive_key(&shared_mpint, hash, 32, 'D', tr.session_id, tr.session_id_len,
               recv_key, (size_t)recv_key_len);
    unsigned char newkeys = 21;
    if (send_packet(&newkeys, 1) != 0) goto done;
    mbedtls_gcm_free(&tr.send_gcm);
    mbedtls_gcm_init(&tr.send_gcm);
    if (mbedtls_gcm_setkey(&tr.send_gcm, MBEDTLS_CIPHER_ID_AES, send_key,
                           (unsigned int)send_key_len * 8) != 0) goto done;
    memcpy(tr.send_iv, send_iv, 12);
    tr.send_key_len = send_key_len;
    tr.send_encrypted = 1;
    int got_newkeys = 0;
    while (!got_newkeys) {
        unsigned char *packet = NULL;
        size_t packet_len = 0;
        if (read_wire_packet(&packet, &packet_len) != 0) goto done;
        if (packet_len >= 1 && packet[0] == 21) {
            got_newkeys = 1;
            free(packet);
        } else if (packet_len >= 1 && (packet[0] == 2 || packet[0] == 4)) {
            free(packet);
        } else {
            queue_packet(packet, packet_len);
            free(packet);
        }
    }
    mbedtls_gcm_free(&tr.recv_gcm);
    mbedtls_gcm_init(&tr.recv_gcm);
    if (mbedtls_gcm_setkey(&tr.recv_gcm, MBEDTLS_CIPHER_ID_AES, recv_key,
                           (unsigned int)recv_key_len * 8) != 0) goto done;
    memcpy(tr.recv_iv, recv_iv, 12);
    tr.recv_key_len = recv_key_len;
    tr.recv_encrypted = 1;
    secure_zero(send_key, sizeof(send_key));
    secure_zero(recv_key, sizeof(recv_key));
    snprintf(tr.negotiated_kex, sizeof(tr.negotiated_kex), "%s", kex_alg);
    snprintf(tr.negotiated_hostkey, sizeof(tr.negotiated_hostkey), "%s", hostkey_alg);
    snprintf(tr.negotiated_cipher, sizeof(tr.negotiated_cipher), "%s", cipher_c2s);
    tr.established = 1;
    tr.bytes_since_kex = tr.inbuf.len;
    for (struct packet_node *node = tr.queue_head; node; node = node->next)
        tr.bytes_since_kex += node->len;
    if (was_established) vlog("Rekey complete: %s %s %s", kex_alg, hostkey_alg, cipher_c2s);
    result = 0;
done:
    buf_free(&client_kexinit);
    buf_free(&public_bytes);
    buf_free(&shared_mpint);
    free(server_payload);
    if (group_ready || 1) mbedtls_ecp_group_free(&group);
    mbedtls_mpi_free(&private_key);
    mbedtls_ecp_point_free(&public_key);
    mbedtls_ecp_point_free(&peer_key);
    mbedtls_mpi_free(&shared);
    mbedtls_mpi_free(&shared_k);
    tr.in_kex = 0;
    return result;
}

struct identity {
    mbedtls_pk_context pk;
    char *path;
    char algorithm[64];
    struct buf blob;
    int loaded;
};

static int read_whole_file(const char *path, unsigned char **data, size_t *len) {
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    struct buf out;
    buf_init(&out);
    unsigned char chunk[4096];
    size_t count;
    while ((count = fread(chunk, 1, sizeof(chunk), file)) > 0)
        buf_append(&out, chunk, count);
    fclose(file);
    buf_append_u8(&out, 0);
    out.len--;
    *data = out.data;
    *len = out.len;
    return 0;
}

static int build_identity_blob(struct identity *identity) {
    mbedtls_pk_type_t type = mbedtls_pk_get_type(&identity->pk);
    if (type == MBEDTLS_PK_ECKEY || type == MBEDTLS_PK_ECDSA) {
        mbedtls_ecp_keypair *ec = mbedtls_pk_ec(identity->pk);
        const char *curve = NULL;
        mbedtls_ecp_group_id group_id = mbedtls_ecp_keypair_get_group_id(ec);
        if (group_id == MBEDTLS_ECP_DP_SECP256R1) curve = "nistp256";
        else if (group_id == MBEDTLS_ECP_DP_SECP384R1) curve = "nistp384";
        else if (group_id == MBEDTLS_ECP_DP_SECP521R1) curve = "nistp521";
        else return -1;
        snprintf(identity->algorithm, sizeof(identity->algorithm),
                 "ecdsa-sha2-%s", curve);
        mbedtls_ecp_group group;
        mbedtls_ecp_point public_point;
        mbedtls_ecp_group_init(&group);
        mbedtls_ecp_point_init(&public_point);
        unsigned char point[256];
        size_t point_len = 0;
        int export_result = mbedtls_ecp_export(ec, &group, NULL, &public_point);
        if (export_result == 0)
            export_result = mbedtls_ecp_point_write_binary(
                &group, &public_point, MBEDTLS_ECP_PF_UNCOMPRESSED,
                &point_len, point, sizeof(point));
        mbedtls_ecp_point_free(&public_point);
        mbedtls_ecp_group_free(&group);
        if (export_result != 0) return -1;
        buf_append_cstring(&identity->blob, identity->algorithm);
        buf_append_cstring(&identity->blob, curve);
        buf_append_string(&identity->blob, point, point_len);
        return 0;
    }
    if (type == MBEDTLS_PK_RSA) {
        mbedtls_rsa_context *rsa = mbedtls_pk_rsa(identity->pk);
        mbedtls_mpi n;
        mbedtls_mpi e;
        mbedtls_mpi_init(&n);
        mbedtls_mpi_init(&e);
        int ret = mbedtls_rsa_export(rsa, &n, NULL, NULL, NULL, &e);
        if (ret == 0) {
            snprintf(identity->algorithm, sizeof(identity->algorithm), "rsa-sha2-512");
            buf_append_cstring(&identity->blob, "ssh-rsa");
            if (buf_append_mpint_mpi(&identity->blob, &e) != 0 ||
                buf_append_mpint_mpi(&identity->blob, &n) != 0) ret = -1;
        }
        mbedtls_mpi_free(&n);
        mbedtls_mpi_free(&e);
        return ret;
    }
    return -1;
}

static int load_openssh_identity(struct identity *identity,
                                 const unsigned char *file_data, size_t file_len) {
    const char *begin = strstr((const char *)file_data, "-----BEGIN OPENSSH PRIVATE KEY-----");
    if (!begin) return -2;
    const char *body = begin + strlen("-----BEGIN OPENSSH PRIVATE KEY-----");
    const char *end = strstr(body, "-----END OPENSSH PRIVATE KEY-----");
    if (!end) return -1;
    char *encoded = xstrndup(body, (size_t)(end - body));
    unsigned char *decoded = NULL;
    size_t decoded_len = 0;
    int decode_result = base64_decode(encoded, &decoded, &decoded_len);
    free(encoded);
    if (decode_result != 0) return -1;
    int result = -1;
    struct reader reader = {decoded, decoded_len, 0};
    static const char magic[] = "openssh-key-v1";
    if (decoded_len < sizeof(magic) ||
        memcmp(decoded, magic, sizeof(magic)) != 0) goto done;
    reader.pos = sizeof(magic);
    char *cipher = NULL;
    char *kdf = NULL;
    const unsigned char *kdf_options = NULL;
    size_t kdf_options_len = 0;
    uint32_t key_count = 0;
    const unsigned char *public_blob = NULL;
    size_t public_blob_len = 0;
    const unsigned char *private_section = NULL;
    size_t private_len = 0;
    if (reader_cstring(&reader, &cipher) != 0 ||
        reader_cstring(&reader, &kdf) != 0 ||
        reader_string(&reader, &kdf_options, &kdf_options_len) != 0 ||
        reader_u32(&reader, &key_count) != 0 || key_count != 1 ||
        reader_string(&reader, &public_blob, &public_blob_len) != 0 ||
        reader_string(&reader, &private_section, &private_len) != 0) {
        free(cipher);
        free(kdf);
        goto done;
    }
    if (strcmp(cipher, "none") != 0 || strcmp(kdf, "none") != 0) {
        fprintf(stderr, "ssh: encrypted OpenSSH private keys are not supported: %s\n",
                identity->path);
        free(cipher);
        free(kdf);
        goto done;
    }
    free(cipher);
    free(kdf);
    struct reader priv = {private_section, private_len, 0};
    uint32_t check1 = 0;
    uint32_t check2 = 0;
    char *key_type = NULL;
    if (reader_u32(&priv, &check1) != 0 || reader_u32(&priv, &check2) != 0 ||
        check1 != check2 || reader_cstring(&priv, &key_type) != 0) {
        free(key_type);
        goto done;
    }
    if (strcmp(key_type, "ssh-rsa") == 0) {
        const unsigned char *fields[6];
        size_t field_lens[6];
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            if (reader_string(&priv, &fields[i], &field_lens[i]) != 0) ok = 0;
        }
        if (ok && mbedtls_pk_setup(&identity->pk,
                                   mbedtls_pk_info_from_type(MBEDTLS_PK_RSA)) == 0) {
            mbedtls_rsa_context *rsa = mbedtls_pk_rsa(identity->pk);
            mbedtls_mpi n, e, d, iqmp, p, q;
            mbedtls_mpi_init(&n);
            mbedtls_mpi_init(&e);
            mbedtls_mpi_init(&d);
            mbedtls_mpi_init(&iqmp);
            mbedtls_mpi_init(&p);
            mbedtls_mpi_init(&q);
            if (mbedtls_mpi_read_binary(&n, fields[0], field_lens[0]) == 0 &&
                mbedtls_mpi_read_binary(&e, fields[1], field_lens[1]) == 0 &&
                mbedtls_mpi_read_binary(&d, fields[2], field_lens[2]) == 0 &&
                mbedtls_mpi_read_binary(&p, fields[4], field_lens[4]) == 0 &&
                mbedtls_mpi_read_binary(&q, fields[5], field_lens[5]) == 0 &&
                mbedtls_rsa_import(rsa, &n, &p, &q, &d, &e) == 0 &&
                mbedtls_rsa_complete(rsa) == 0 &&
                mbedtls_rsa_check_privkey(rsa) == 0) result = 0;
            mbedtls_mpi_free(&n);
            mbedtls_mpi_free(&e);
            mbedtls_mpi_free(&d);
            mbedtls_mpi_free(&iqmp);
            mbedtls_mpi_free(&p);
            mbedtls_mpi_free(&q);
        }
    } else if (strncmp(key_type, "ecdsa-sha2-", 11) == 0) {
        char *curve = NULL;
        const unsigned char *point = NULL;
        const unsigned char *private_bytes = NULL;
        size_t point_len = 0;
        size_t private_bytes_len = 0;
        if (reader_cstring(&priv, &curve) == 0 &&
            reader_string(&priv, &point, &point_len) == 0 &&
            reader_string(&priv, &private_bytes, &private_bytes_len) == 0 &&
            mbedtls_pk_setup(&identity->pk,
                             mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) == 0) {
            mbedtls_ecp_keypair *ec = mbedtls_pk_ec(identity->pk);
            mbedtls_ecp_group_id group_id;
            if (strcmp(curve, "nistp256") == 0) group_id = MBEDTLS_ECP_DP_SECP256R1;
            else if (strcmp(curve, "nistp384") == 0) group_id = MBEDTLS_ECP_DP_SECP384R1;
            else if (strcmp(curve, "nistp521") == 0) group_id = MBEDTLS_ECP_DP_SECP521R1;
            else group_id = MBEDTLS_ECP_DP_NONE;
            mbedtls_ecp_group group;
            mbedtls_ecp_point public_point;
            mbedtls_ecp_group_init(&group);
            mbedtls_ecp_point_init(&public_point);
            if (group_id != MBEDTLS_ECP_DP_NONE &&
                mbedtls_ecp_group_load(&group, group_id) == 0 &&
                mbedtls_ecp_point_read_binary(&group, &public_point, point, point_len) == 0 &&
                mbedtls_ecp_read_key(group_id, ec, private_bytes, private_bytes_len) == 0 &&
                mbedtls_ecp_set_public_key(group_id, ec, &public_point) == 0 &&
                mbedtls_ecp_check_pub_priv(ec, ec, random_bytes, NULL) == 0) result = 0;
            mbedtls_ecp_point_free(&public_point);
            mbedtls_ecp_group_free(&group);
        }
        free(curve);
    } else {
        fprintf(stderr, "ssh: unsupported identity key type %s in %s\n",
                key_type, identity->path);
    }
    free(key_type);
    (void)file_len;
    (void)public_blob;
    (void)public_blob_len;
done:
    if (decoded) {
        secure_zero(decoded, decoded_len);
        free(decoded);
    }
    return result;
}

static int load_identity(struct identity *identity, const char *path, int explicit_flag) {
    memset(identity, 0, sizeof(*identity));
    mbedtls_pk_init(&identity->pk);
    buf_init(&identity->blob);
    identity->path = xstrdup(path);
    unsigned char *data = NULL;
    size_t len = 0;
    if (read_whole_file(path, &data, &len) != 0) {
        if (explicit_flag)
            fprintf(stderr, "Warning: Identity file %s not accessible: %s.\n",
                    path, strerror(errno));
        return -1;
    }
    int result = load_openssh_identity(identity, data, len);
    if (result == -2) {
        result = mbedtls_pk_parse_key(&identity->pk, data, len + 1, NULL, 0,
                                      random_bytes, NULL);
        if (result != 0 && !opt.batch_mode && isatty(0)) {
            char prompt[600];
            snprintf(prompt, sizeof(prompt), "Enter passphrase for key '%s': ", path);
            char passphrase[512];
            if (read_line_from_tty(prompt, 0, passphrase, sizeof(passphrase)) == 0) {
                mbedtls_pk_free(&identity->pk);
                mbedtls_pk_init(&identity->pk);
                result = mbedtls_pk_parse_key(&identity->pk, data, len + 1,
                                              (unsigned char *)passphrase,
                                              strlen(passphrase), random_bytes, NULL);
                secure_zero(passphrase, sizeof(passphrase));
            }
        }
        if (result != 0) {
            if (explicit_flag)
                fprintf(stderr, "ssh: cannot load identity file %s\n", path);
            result = -1;
        }
    }
    secure_zero(data, len);
    free(data);
    if (result != 0) return -1;
    if (build_identity_blob(identity) != 0) {
        fprintf(stderr, "ssh: unsupported identity key in %s\n", path);
        return -1;
    }
    identity->loaded = 1;
    vlog("Offering public key: %s %s", path, identity->algorithm);
    return 0;
}

static void free_identity(struct identity *identity) {
    mbedtls_pk_free(&identity->pk);
    buf_free(&identity->blob);
    free(identity->path);
}

static int send_auth_packet(struct buf *payload) {
    return send_packet(payload->data, payload->len);
}

static int auth_result_packet(unsigned char **packet, size_t *len,
                              char **methods) {
    for (;;) {
        if (read_packet(packet, len) != 0) return -1;
        if (*len >= 1 && (*packet)[0] == 53) {
            struct reader reader = {*packet, *len, 1};
            char *message = NULL;
            char *language = NULL;
            if (reader_cstring(&reader, &message) == 0) {
                fprintf(stderr, "%s", message);
                size_t message_len = strlen(message);
                if (message_len == 0 || message[message_len - 1] != '\n')
                    fprintf(stderr, "\n");
            }
            reader_cstring(&reader, &language);
            free(message);
            free(language);
            free(*packet);
            *packet = NULL;
            continue;
        }
        if (*len >= 1 && (*packet)[0] == 51 && methods) {
            struct reader reader = {*packet, *len, 1};
            char *list = NULL;
            if (reader_cstring(&reader, &list) == 0) {
                free(*methods);
                *methods = list;
            }
        }
        return 0;
    }
}

static int try_publickey_auth(struct identity *identity, const char *user,
                              char **methods) {
    struct buf query;
    buf_init(&query);
    buf_append_u8(&query, 50);
    buf_append_cstring(&query, user);
    buf_append_cstring(&query, "ssh-connection");
    buf_append_cstring(&query, "publickey");
    buf_append_u8(&query, 0);
    buf_append_cstring(&query, identity->algorithm);
    buf_append_string(&query, identity->blob.data, identity->blob.len);
    int sent = send_auth_packet(&query);
    buf_free(&query);
    if (sent != 0) return -1;
    unsigned char *packet = NULL;
    size_t len = 0;
    if (auth_result_packet(&packet, &len, methods) != 0) return -1;
    if (len >= 1 && packet[0] == 52) {
        free(packet);
        return 1;
    }
    if (!(len >= 1 && packet[0] == 60)) {
        vlog("Server refused public key %s", identity->path);
        free(packet);
        return 0;
    }
    free(packet);
    struct buf signed_data;
    buf_init(&signed_data);
    buf_append_string(&signed_data, tr.session_id, tr.session_id_len);
    buf_append_u8(&signed_data, 50);
    buf_append_cstring(&signed_data, user);
    buf_append_cstring(&signed_data, "ssh-connection");
    buf_append_cstring(&signed_data, "publickey");
    buf_append_u8(&signed_data, 1);
    buf_append_cstring(&signed_data, identity->algorithm);
    buf_append_string(&signed_data, identity->blob.data, identity->blob.len);
    mbedtls_md_type_t md_type;
    unsigned char digest[64];
    size_t digest_len;
    if (strcmp(identity->algorithm, "ecdsa-sha2-nistp256") == 0 ||
        strcmp(identity->algorithm, "rsa-sha2-256") == 0) {
        md_type = MBEDTLS_MD_SHA256;
        hash_sha256(signed_data.data, signed_data.len, digest);
        digest_len = 32;
    } else if (strcmp(identity->algorithm, "ecdsa-sha2-nistp384") == 0) {
        md_type = MBEDTLS_MD_SHA384;
        mbedtls_sha512_context ctx;
        mbedtls_sha512_init(&ctx);
        mbedtls_sha512_starts(&ctx, 1);
        mbedtls_sha512_update(&ctx, signed_data.data, signed_data.len);
        mbedtls_sha512_finish(&ctx, digest);
        mbedtls_sha512_free(&ctx);
        digest_len = 48;
    } else {
        md_type = MBEDTLS_MD_SHA512;
        hash_sha512(signed_data.data, signed_data.len, digest);
        digest_len = 64;
    }
    buf_free(&signed_data);
    unsigned char signature[1024];
    size_t signature_len = 0;
    int sign_result;
    if (strncmp(identity->algorithm, "ecdsa-", 6) == 0) {
        mbedtls_ecp_keypair *ec = mbedtls_pk_ec(identity->pk);
        mbedtls_ecp_group group;
        mbedtls_mpi private_value;
        mbedtls_mpi r;
        mbedtls_mpi s;
        mbedtls_ecp_group_init(&group);
        mbedtls_mpi_init(&private_value);
        mbedtls_mpi_init(&r);
        mbedtls_mpi_init(&s);
        sign_result = mbedtls_ecp_export(ec, &group, &private_value, NULL);
        if (sign_result == 0)
            sign_result = mbedtls_ecdsa_sign(&group, &r, &s, &private_value,
                                             digest, digest_len,
                                             random_bytes, NULL);
        if (sign_result == 0) {
            struct buf inner;
            buf_init(&inner);
            if (buf_append_mpint_mpi(&inner, &r) != 0 ||
                buf_append_mpint_mpi(&inner, &s) != 0 ||
                inner.len > sizeof(signature)) {
                sign_result = -1;
            } else {
                memcpy(signature, inner.data, inner.len);
                signature_len = inner.len;
            }
            buf_free(&inner);
        }
        mbedtls_mpi_free(&r);
        mbedtls_mpi_free(&s);
        mbedtls_mpi_free(&private_value);
        mbedtls_ecp_group_free(&group);
    } else {
        sign_result = mbedtls_pk_sign(&identity->pk, md_type, digest, digest_len,
                                      signature, sizeof(signature),
                                      &signature_len, random_bytes, NULL);
    }
    if (sign_result != 0) {
        fprintf(stderr, "ssh: cannot sign with identity %s\n", identity->path);
        return 0;
    }
    struct buf signature_blob;
    buf_init(&signature_blob);
    buf_append_cstring(&signature_blob, identity->algorithm);
    buf_append_string(&signature_blob, signature, signature_len);
    struct buf request;
    buf_init(&request);
    buf_append_u8(&request, 50);
    buf_append_cstring(&request, user);
    buf_append_cstring(&request, "ssh-connection");
    buf_append_cstring(&request, "publickey");
    buf_append_u8(&request, 1);
    buf_append_cstring(&request, identity->algorithm);
    buf_append_string(&request, identity->blob.data, identity->blob.len);
    buf_append_string(&request, signature_blob.data, signature_blob.len);
    buf_free(&signature_blob);
    sent = send_auth_packet(&request);
    buf_free(&request);
    if (sent != 0) return -1;
    packet = NULL;
    if (auth_result_packet(&packet, &len, methods) != 0) return -1;
    int accepted = len >= 1 && packet[0] == 52;
    free(packet);
    if (accepted) vlog("Authentication succeeded (publickey).");
    return accepted ? 1 : 0;
}

static int try_password_auth(const char *user, char **methods) {
    if (opt.batch_mode) return 0;
    for (int attempt = 0; attempt < opt.password_prompts; attempt++) {
        char prompt[700];
        snprintf(prompt, sizeof(prompt), "%s@%s's password: ", user,
                 destination_host);
        char password[512];
        if (read_line_from_tty(prompt, 0, password, sizeof(password)) != 0) {
            secure_zero(password, sizeof(password));
            return -1;
        }
        struct buf request;
        buf_init(&request);
        buf_append_u8(&request, 50);
        buf_append_cstring(&request, user);
        buf_append_cstring(&request, "ssh-connection");
        buf_append_cstring(&request, "password");
        buf_append_u8(&request, 0);
        buf_append_cstring(&request, password);
        secure_zero(password, sizeof(password));
        int sent = send_auth_packet(&request);
        buf_free(&request);
        if (sent != 0) return -1;
        unsigned char *packet = NULL;
        size_t len = 0;
        if (auth_result_packet(&packet, &len, methods) != 0) return -1;
        if (len >= 1 && packet[0] == 52) {
            free(packet);
            vlog("Authentication succeeded (password).");
            return 1;
        }
        if (len >= 1 && packet[0] == 60) {
            fprintf(stderr, "ssh: password change required by server is not supported\n");
            free(packet);
            return -1;
        }
        free(packet);
        if (attempt + 1 < opt.password_prompts)
            fprintf(stderr, "Permission denied, please try again.\n");
    }
    return 0;
}

static int try_keyboard_interactive_auth(const char *user, char **methods) {
    if (opt.batch_mode) return 0;
    for (int attempt = 0; attempt < opt.password_prompts; attempt++) {
        struct buf request;
        buf_init(&request);
        buf_append_u8(&request, 50);
        buf_append_cstring(&request, user);
        buf_append_cstring(&request, "ssh-connection");
        buf_append_cstring(&request, "keyboard-interactive");
        buf_append_cstring(&request, "");
        buf_append_cstring(&request, "");
        int sent = send_auth_packet(&request);
        buf_free(&request);
        if (sent != 0) return -1;
        int finished = 0;
        int accepted = 0;
        while (!finished) {
            unsigned char *packet = NULL;
            size_t len = 0;
            if (auth_result_packet(&packet, &len, methods) != 0) return -1;
            if (len >= 1 && packet[0] == 52) {
                accepted = 1;
                finished = 1;
            } else if (len >= 1 && packet[0] == 51) {
                finished = 1;
            } else if (len >= 1 && packet[0] == 60) {
                struct reader reader = {packet, len, 1};
                char *name = NULL;
                char *instruction = NULL;
                char *language = NULL;
                uint32_t prompt_count = 0;
                if (reader_cstring(&reader, &name) != 0 ||
                    reader_cstring(&reader, &instruction) != 0 ||
                    reader_cstring(&reader, &language) != 0 ||
                    reader_u32(&reader, &prompt_count) != 0 ||
                    prompt_count > 16) {
                    free(name);
                    free(instruction);
                    free(language);
                    free(packet);
                    return -1;
                }
                vlog("Keyboard-interactive info request: %u prompts", prompt_count);
                if (name && name[0]) fprintf(stderr, "%s\n", name);
                if (instruction && instruction[0])
                    fprintf(stderr, "%s\n", instruction);
                free(name);
                free(instruction);
                free(language);
                struct buf response;
                buf_init(&response);
                buf_append_u8(&response, 61);
                buf_append_u32(&response, prompt_count);
                int prompt_failed = 0;
                for (uint32_t i = 0; i < prompt_count; i++) {
                    char *prompt = NULL;
                    unsigned int echo = 1;
                    if (reader_cstring(&reader, &prompt) != 0 ||
                        reader_u8(&reader, &echo) != 0) {
                        free(prompt);
                        prompt_failed = 1;
                        break;
                    }
                    char answer[512];
                    if (read_line_from_tty(prompt, echo, answer, sizeof(answer)) != 0) {
                        free(prompt);
                        secure_zero(answer, sizeof(answer));
                        prompt_failed = 1;
                        break;
                    }
                    buf_append_cstring(&response, answer);
                    secure_zero(answer, sizeof(answer));
                    free(prompt);
                }
                free(packet);
                if (prompt_failed) {
                    buf_free(&response);
                    return -1;
                }
                sent = send_packet(response.data, response.len);
                buf_free(&response);
                if (sent != 0) return -1;
                continue;
            } else {
                vlog("Unexpected keyboard-interactive packet type %u",
                     len >= 1 ? packet[0] : 0);
                free(packet);
                return -1;
            }
            free(packet);
        }
        if (accepted) {
            vlog("Authentication succeeded (keyboard-interactive).");
            return 1;
        }
        if (attempt + 1 < opt.password_prompts)
            fprintf(stderr, "Permission denied, please try again.\n");
    }
    return 0;
}

static int authenticate(const char *user) {
    struct buf service;
    buf_init(&service);
    buf_append_u8(&service, 5);
    buf_append_cstring(&service, "ssh-userauth");
    int sent = send_packet(service.data, service.len);
    buf_free(&service);
    if (sent != 0) return -1;
    unsigned char *packet = NULL;
    size_t len = 0;
    if (read_packet(&packet, &len) != 0) return -1;
    if (!(len >= 1 && packet[0] == 6)) {
        fprintf(stderr, "ssh: server refused userauth service\n");
        free(packet);
        return -1;
    }
    free(packet);
    struct buf none_request;
    buf_init(&none_request);
    buf_append_u8(&none_request, 50);
    buf_append_cstring(&none_request, user);
    buf_append_cstring(&none_request, "ssh-connection");
    buf_append_cstring(&none_request, "none");
    sent = send_packet(none_request.data, none_request.len);
    buf_free(&none_request);
    if (sent != 0) return -1;
    char *methods = NULL;
    packet = NULL;
    if (auth_result_packet(&packet, &len, &methods) != 0) {
        free(methods);
        return -1;
    }
    if (len >= 1 && packet[0] == 52) {
        free(packet);
        free(methods);
        vlog("Authentication succeeded (none).");
        return 0;
    }
    free(packet);
    vlog("Authentications that can continue: %s", methods ? methods : "");
    const char *preferred = opt.preferred_auth
                                ? opt.preferred_auth
                                : "publickey,password,keyboard-interactive";
    char *preferred_copy = xstrdup(preferred);
    int result = 0;
    int tried_password = 0;
    int tried_keyboard = 0;
    char *save = NULL;
    char *method = strtok_r(preferred_copy, ",", &save);
    while (method && result == 0) {
        char *name = trim(method);
        if (strcmp(name, "publickey") == 0) {
            if (!methods || name_in_list(methods, "publickey")) {
                for (int i = 0; i < opt.identity_count && result == 0; i++) {
                    struct identity identity;
                    if (load_identity(&identity, opt.identity_files[i],
                                      opt.identity_explicit[i]) != 0) {
                        free_identity(&identity);
                        continue;
                    }
                    result = try_publickey_auth(&identity, user, &methods);
                    free_identity(&identity);
                }
            }
        } else if (strcmp(name, "password") == 0) {
            tried_password = 1;
            if (!methods || name_in_list(methods, "password"))
                result = try_password_auth(user, &methods);
        } else if (strcmp(name, "keyboard-interactive") == 0) {
            tried_keyboard = 1;
            if (!methods || name_in_list(methods, "keyboard-interactive"))
                result = try_keyboard_interactive_auth(user, &methods);
        }
        method = strtok_r(NULL, ",", &save);
    }
    free(preferred_copy);
    (void)tried_password;
    (void)tried_keyboard;
    if (result == 1) {
        free(methods);
        return 0;
    }
    if (result < 0) {
        free(methods);
        return -1;
    }
    fprintf(stderr, "%s@%s: Permission denied", user, destination_host);
    if (methods) fprintf(stderr, " (%s)", methods);
    fprintf(stderr, ".\n");
    free(methods);
    return -1;
}

struct channel {
    uint32_t remote_id;
    uint32_t remote_window;
    uint32_t remote_max_packet;
    unsigned long long consumed_since_adjust;
    int exit_code;
    int have_exit_code;
    int eof_received;
    int close_received;
    int close_sent;
    int eof_sent;
};

static struct channel channel;

static int send_channel_request(const char *type, int want_reply,
                                const struct buf *extra) {
    struct buf request;
    buf_init(&request);
    buf_append_u8(&request, 98);
    buf_append_u32(&request, channel.remote_id);
    buf_append_cstring(&request, type);
    buf_append_u8(&request, want_reply ? 1 : 0);
    if (extra) buf_append(&request, extra->data, extra->len);
    int result = send_packet(request.data, request.len);
    buf_free(&request);
    return result;
}

static int signal_number(const char *name) {
    struct {
        const char *name;
        int number;
    } signals[] = {
        {"HUP", 1}, {"INT", 2}, {"QUIT", 3}, {"ILL", 4}, {"TRAP", 5},
        {"ABRT", 6}, {"BUS", 7}, {"FPE", 8}, {"KILL", 9}, {"USR1", 10},
        {"SEGV", 11}, {"USR2", 12}, {"PIPE", 13}, {"ALRM", 14}, {"TERM", 15},
        {NULL, 0}
    };
    for (int i = 0; signals[i].name; i++) {
        if (strcmp(name, signals[i].name) == 0) return signals[i].number;
    }
    return 0;
}

static int dispatch_channel_packet(const unsigned char *packet, size_t len,
                                   int *request_result) {
    if (len < 1) return -1;
    unsigned int type = packet[0];
    if (request_result && (type == 99 || type == 100)) {
        *request_result = type == 99 ? 1 : -1;
        return 0;
    }
    if (type == 93) {
        struct reader reader = {packet, len, 1};
        uint32_t recipient;
        uint32_t added;
        if (reader_u32(&reader, &recipient) != 0 ||
            reader_u32(&reader, &added) != 0) return -1;
        channel.remote_window += added;
        return 0;
    }
    if (type == 94 || type == 95) {
        struct reader reader = {packet, len, 1};
        uint32_t recipient;
        uint32_t extended_type = 0;
        const unsigned char *data = NULL;
        size_t data_len = 0;
        if (reader_u32(&reader, &recipient) != 0) return -1;
        if (type == 95 && reader_u32(&reader, &extended_type) != 0) return -1;
        if (reader_string(&reader, &data, &data_len) != 0) return -1;
        int output_fd = type == 95 && extended_type == 1 ? 2 : 1;
        if (write_all_fd(output_fd, data, data_len) != 0) return -1;
        channel.consumed_since_adjust += data_len;
        if (channel.consumed_since_adjust >= CHANNEL_WINDOW / 2) {
            struct buf adjust;
            buf_init(&adjust);
            buf_append_u8(&adjust, 93);
            buf_append_u32(&adjust, channel.remote_id);
            buf_append_u32(&adjust, (uint32_t)channel.consumed_since_adjust);
            int result = send_packet(adjust.data, adjust.len);
            buf_free(&adjust);
            channel.consumed_since_adjust = 0;
            if (result != 0) return -1;
        }
        return 0;
    }
    if (type == 96) {
        channel.eof_received = 1;
        return 0;
    }
    if (type == 97) {
        channel.close_received = 1;
        if (!channel.close_sent) {
            struct buf close_packet;
            buf_init(&close_packet);
            buf_append_u8(&close_packet, 97);
            buf_append_u32(&close_packet, channel.remote_id);
            send_packet(close_packet.data, close_packet.len);
            buf_free(&close_packet);
            channel.close_sent = 1;
        }
        return 0;
    }
    if (type == 98) {
        struct reader reader = {packet, len, 1};
        uint32_t recipient;
        char *request_type = NULL;
        unsigned int want_reply = 0;
        if (reader_u32(&reader, &recipient) != 0 ||
            reader_cstring(&reader, &request_type) != 0 ||
            reader_u8(&reader, &want_reply) != 0) {
            free(request_type);
            return -1;
        }
        if (strcmp(request_type, "exit-status") == 0) {
            uint32_t code;
            if (reader_u32(&reader, &code) == 0) {
                channel.exit_code = (int)code;
                channel.have_exit_code = 1;
            }
        } else if (strcmp(request_type, "exit-signal") == 0) {
            char *signal_name = NULL;
            if (reader_cstring(&reader, &signal_name) == 0) {
                int number = signal_number(signal_name);
                channel.exit_code = 128 + (number ? number : 1);
                channel.have_exit_code = 1;
                fprintf(stderr, "ssh: remote command terminated by signal %s\n",
                        signal_name);
            }
            free(signal_name);
        } else if (want_reply) {
            struct buf failure;
            buf_init(&failure);
            buf_append_u8(&failure, 100);
            buf_append_u32(&failure, channel.remote_id);
            send_packet(failure.data, failure.len);
            buf_free(&failure);
        }
        free(request_type);
        return 0;
    }
    if (type == 99 || type == 100) return 0;
    vlog("Ignoring unexpected packet type %u", type);
    return 0;
}

static int wait_channel_request(void) {
    for (;;) {
        unsigned char *packet = NULL;
        size_t len = 0;
        if (read_packet(&packet, &len) != 0) return -1;
        int request_result = 0;
        int result = dispatch_channel_packet(packet, len, &request_result);
        free(packet);
        if (result != 0) return -1;
        if (request_result != 0) return request_result > 0 ? 0 : -1;
        if (channel.close_received) return -1;
    }
}

static int open_channel(void) {
    struct buf request;
    buf_init(&request);
    buf_append_u8(&request, 90);
    buf_append_cstring(&request, "session");
    buf_append_u32(&request, 0);
    buf_append_u32(&request, CHANNEL_WINDOW);
    buf_append_u32(&request, CHANNEL_MAX_PACKET);
    int sent = send_packet(request.data, request.len);
    buf_free(&request);
    if (sent != 0) return -1;
    for (;;) {
        unsigned char *packet = NULL;
        size_t len = 0;
        if (read_packet(&packet, &len) != 0) return -1;
        if (len >= 1 && packet[0] == 91) {
            struct reader reader = {packet, len, 1};
            uint32_t recipient;
            if (reader_u32(&reader, &recipient) != 0 ||
                reader_u32(&reader, &channel.remote_id) != 0 ||
                reader_u32(&reader, &channel.remote_window) != 0 ||
                reader_u32(&reader, &channel.remote_max_packet) != 0) {
                free(packet);
                fprintf(stderr, "ssh: invalid channel confirmation\n");
                return -1;
            }
            free(packet);
            vlog("Channel open: remote id %u window %u max packet %u",
                 channel.remote_id, channel.remote_window,
                 channel.remote_max_packet);
            return 0;
        }
        if (len >= 1 && packet[0] == 92) {
            struct reader reader = {packet, len, 1};
            uint32_t recipient;
            uint32_t reason;
            char *description = NULL;
            if (reader_u32(&reader, &recipient) == 0 &&
                reader_u32(&reader, &reason) == 0 &&
                reader_cstring(&reader, &description) == 0) {
                fprintf(stderr, "ssh: channel open failed: %s\n", description);
            } else {
                fprintf(stderr, "ssh: channel open failed\n");
            }
            free(description);
            free(packet);
            return -1;
        }
        int result = dispatch_channel_packet(packet, len, NULL);
        free(packet);
        if (result != 0) return -1;
    }
}

static void current_window_size(unsigned int *cols, unsigned int *rows) {
    *cols = 80;
    *rows = 24;
    struct winsize size;
    memset(&size, 0, sizeof(size));
    if (ioctl(1, TIOCGWINSZ, &size) == 0 || ioctl(0, TIOCGWINSZ, &size) == 0) {
        if (size.ws_col > 0) *cols = size.ws_col;
        if (size.ws_row > 0) *rows = size.ws_row;
    }
    const char *columns = getenv("COLUMNS");
    const char *lines = getenv("LINES");
    if (columns && atoi(columns) > 0) *cols = (unsigned int)atoi(columns);
    if (lines && atoi(lines) > 0) *rows = (unsigned int)atoi(lines);
}

static int request_pty(void) {
    unsigned int cols;
    unsigned int rows;
    current_window_size(&cols, &rows);
    const char *term = getenv("TERM");
    if (!term || !term[0]) term = "xterm";
    struct buf extra;
    buf_init(&extra);
    buf_append_cstring(&extra, term);
    buf_append_u32(&extra, cols);
    buf_append_u32(&extra, rows);
    buf_append_u32(&extra, 0);
    buf_append_u32(&extra, 0);
    struct buf modes;
    buf_init(&modes);
    static const struct {
        unsigned char opcode;
        uint32_t value;
    } mode_list[] = {
        {1, 3}, {2, 28}, {3, 127}, {4, 21}, {5, 4}, {8, 17}, {9, 19},
        {10, 26}, {12, 18}, {13, 23}, {14, 22}, {36, 1}, {42, 1}, {50, 1},
        {53, 1}, {54, 1}, {57, 1}, {58, 1}, {59, 1}, {61, 0}, {70, 1},
        {128, 38400}, {129, 38400}, {0, 0}
    };
    for (int i = 0; mode_list[i].opcode; i++) {
        buf_append_u8(&modes, mode_list[i].opcode);
        buf_append_u32(&modes, mode_list[i].value);
    }
    buf_append_u8(&modes, 0);
    buf_append_string(&extra, modes.data, modes.len);
    buf_free(&modes);
    int sent = send_channel_request("pty-req", 1, &extra);
    buf_free(&extra);
    if (sent != 0) return -1;
    return wait_channel_request();
}

static int send_env_request(void) {
    const char *lang = getenv("LANG");
    if (!lang || !lang[0]) return 0;
    struct buf extra;
    buf_init(&extra);
    buf_append_cstring(&extra, "LANG");
    buf_append_cstring(&extra, lang);
    int result = send_channel_request("env", 0, &extra);
    buf_free(&extra);
    return result;
}

static int send_window_change(unsigned int cols, unsigned int rows) {
    struct buf extra;
    buf_init(&extra);
    buf_append_u32(&extra, cols);
    buf_append_u32(&extra, rows);
    buf_append_u32(&extra, 0);
    buf_append_u32(&extra, 0);
    int result = send_channel_request("window-change", 0, &extra);
    buf_free(&extra);
    return result;
}

static int send_channel_data(const unsigned char *data, size_t len) {
    while (len > 0) {
        if (channel.remote_window == 0) return -2;
        size_t chunk = len;
        size_t max_chunk = channel.remote_max_packet > 64
                               ? channel.remote_max_packet - 64
                               : 1024;
        if (chunk > max_chunk) chunk = max_chunk;
        if (chunk > channel.remote_window) chunk = channel.remote_window;
        struct buf packet;
        buf_init(&packet);
        buf_append_u8(&packet, 94);
        buf_append_u32(&packet, channel.remote_id);
        buf_append_string(&packet, data, chunk);
        int result = send_packet(packet.data, packet.len);
        buf_free(&packet);
        if (result != 0) return -1;
        channel.remote_window -= (uint32_t)chunk;
        data += chunk;
        len -= chunk;
    }
    return 0;
}

static int run_session(int want_pty) {
    if (want_pty && isatty(0) && tcgetattr(0, &saved_termios) == 0) {
        saved_termios_valid = 1;
        struct termios raw = saved_termios;
        raw.c_lflag &= ~(unsigned int)(ICANON | ECHO | ISIG);
#ifdef IEXTEN
        raw.c_lflag &= ~(unsigned int)IEXTEN;
#endif
#ifdef IXON
        raw.c_iflag &= ~(unsigned int)(IXON | ICRNL);
#endif
#ifdef OPOST
        raw.c_oflag &= ~(unsigned int)OPOST;
#endif
#ifdef VMIN
        raw.c_cc[VMIN] = 1;
#endif
#ifdef VTIME
        raw.c_cc[VTIME] = 0;
#endif
        if (tcsetattr(0, TCSANOW, &raw) == 0) raw_terminal_active = 1;
    }
    int stdin_open = 1;
    int escape_pending = 0;
    int at_line_start = 1;
    unsigned int last_cols;
    unsigned int last_rows;
    current_window_size(&last_cols, &last_rows);
    time_t last_alive = time(NULL);
    int result = 255;
    while (!channel.close_received) {
        if (signal_received) {
            fprintf(stderr, "ssh: terminated by signal %d\n", signal_received);
            result = 128 + signal_received;
            break;
        }
        if (opt.rekey_limit > 0 && tr.bytes_since_kex >= opt.rekey_limit) {
            vlog("Rekeying after %llu bytes", tr.bytes_since_kex);
            if (do_kex(NULL, 0) != 0) break;
        }
        unsigned char *queued = NULL;
        size_t queued_len = 0;
        int extracted = 0;
        if (tr.queue_head) {
            if (read_raw_packet(&queued, &queued_len) != 0) break;
            extracted = 1;
        } else {
            extracted = try_extract_packet(&queued, &queued_len);
            if (extracted < 0) break;
        }
        if (extracted > 0) {
            int handled = 0;
            if (handle_transport_packet(queued, queued_len, &handled) != 0) {
                free(queued);
                break;
            }
            if (!handled && dispatch_channel_packet(queued, queued_len, NULL) != 0) {
                free(queued);
                break;
            }
            free(queued);
            continue;
        }
        struct pollfd fds[2];
        fds[0].fd = tr.fd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = 0;
        fds[1].events = stdin_open && channel.remote_window > 0 ? POLLIN : 0;
        fds[1].revents = 0;
        int ready = poll(fds, stdin_open ? 2 : 1, 250);
        if (ready < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "ssh: poll failed: %s\n", strerror(errno));
            break;
        }
        if (want_pty) {
            unsigned int cols;
            unsigned int rows;
            current_window_size(&cols, &rows);
            if (cols != last_cols || rows != last_rows) {
                last_cols = cols;
                last_rows = rows;
                if (send_window_change(cols, rows) != 0) break;
            }
        }
        if (opt.server_alive_interval > 0 &&
            time(NULL) - last_alive >= opt.server_alive_interval) {
            last_alive = time(NULL);
            struct buf keepalive;
            buf_init(&keepalive);
            buf_append_u8(&keepalive, 80);
            buf_append_cstring(&keepalive, "keepalive@openssh.com");
            buf_append_u8(&keepalive, 1);
            int sent = send_packet(keepalive.data, keepalive.len);
            buf_free(&keepalive);
            if (sent != 0) break;
        }
        if (ready == 0) continue;
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            if (fill_input() != 0) break;
            continue;
        }
        if (stdin_open && (fds[1].revents & (POLLIN | POLLHUP | POLLERR))) {
            unsigned char buffer[16384];
            ssize_t count = read(0, buffer, sizeof(buffer));
            if (count < 0) {
                if (errno == EINTR) continue;
                count = 0;
            }
            if (count == 0) {
                stdin_open = 0;
                if (!channel.eof_sent) {
                    struct buf eof_packet;
                    buf_init(&eof_packet);
                    buf_append_u8(&eof_packet, 96);
                    buf_append_u32(&eof_packet, channel.remote_id);
                    send_packet(eof_packet.data, eof_packet.len);
                    buf_free(&eof_packet);
                    channel.eof_sent = 1;
                }
                continue;
            }
            if (want_pty) {
                struct buf filtered;
                buf_init(&filtered);
                int disconnect = 0;
                for (ssize_t i = 0; i < count; i++) {
                    unsigned char c = buffer[i];
                    if (escape_pending) {
                        escape_pending = 0;
                        if (c == '.') {
                            disconnect = 1;
                            break;
                        }
                        if (c != '~') buf_append_u8(&filtered, '~');
                        buf_append_u8(&filtered, c);
                        at_line_start = c == '\n' || c == '\r';
                    } else if (at_line_start && c == '~') {
                        escape_pending = 1;
                    } else {
                        buf_append_u8(&filtered, c);
                        at_line_start = c == '\n' || c == '\r';
                    }
                }
                if (filtered.len > 0) {
                    int sent = send_channel_data(filtered.data, filtered.len);
                    if (sent == -1) {
                        buf_free(&filtered);
                        break;
                    }
                }
                buf_free(&filtered);
                if (disconnect) {
                    result = channel.have_exit_code ? channel.exit_code : 0;
                    break;
                }
            } else {
                int sent = send_channel_data(buffer, (size_t)count);
                if (sent == -1) break;
            }
        }
    }
    restore_terminal();
    if (channel.close_received)
        result = channel.have_exit_code ? channel.exit_code : 0;
    if (!channel.close_sent && !channel.close_received) {
        struct buf close_packet;
        buf_init(&close_packet);
        buf_append_u8(&close_packet, 97);
        buf_append_u32(&close_packet, channel.remote_id);
        send_packet(close_packet.data, close_packet.len);
        buf_free(&close_packet);
        channel.close_sent = 1;
    }
    return result;
}

static int connect_tcp(const char *host, int port) {
    struct hostent *entry = gethostbyname(host);
    if (!entry || !entry->h_addr) {
        fprintf(stderr, "ssh: Could not resolve hostname %s: %s\n", host,
                gai_strerror(h_errno));
        return -1;
    }
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);
    memcpy(&address.sin_addr, entry->h_addr, sizeof(address.sin_addr));
    char *address_text = inet_ntoa(address.sin_addr);
    vlog("Connecting to %s [%s] port %d", host, address_text, port);
    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        fprintf(stderr, "ssh: socket: %s\n", strerror(errno));
        return -1;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int connect_result = connect(fd, (struct sockaddr *)&address, sizeof(address));
    if (connect_result != 0 && errno == EINPROGRESS) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        int timeout_ms = opt.connect_timeout > 0 ? opt.connect_timeout * 1000 : -1;
        int ready;
        do {
            ready = poll(&pfd, 1, timeout_ms);
        } while (ready < 0 && errno == EINTR && !signal_received);
        if (ready == 0) {
            fprintf(stderr, "ssh: connect to host %s port %d: Connection timed out\n",
                    host, port);
            close(fd);
            return -1;
        }
        if (ready < 0) {
            fprintf(stderr, "ssh: connect to host %s port %d: %s\n", host, port,
                    strerror(errno));
            close(fd);
            return -1;
        }
        int socket_error = 0;
        socklen_t error_len = sizeof(socket_error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &error_len) != 0 ||
            socket_error != 0) {
            fprintf(stderr, "ssh: connect to host %s port %d: %s\n", host, port,
                    strerror(socket_error ? socket_error : errno));
            close(fd);
            return -1;
        }
    } else if (connect_result != 0) {
        fprintf(stderr, "ssh: connect to host %s port %d: %s\n", host, port,
                strerror(errno));
        close(fd);
        return -1;
    }
    if (flags >= 0) fcntl(fd, F_SETFL, flags);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    vlog("Connection established.");
    return fd;
}

static int exchange_banner(void) {
    char banner_line[300];
    snprintf(banner_line, sizeof(banner_line), "%s\r\n", CLIENT_BANNER);
    if (send_all_socket((unsigned char *)banner_line, strlen(banner_line)) != 0) {
        fprintf(stderr, "ssh: cannot send banner to %s: %s\n", destination_host,
                strerror(errno));
        return -1;
    }
    struct buf line;
    buf_init(&line);
    for (int lines = 0; lines < 50; lines++) {
        line.len = 0;
        for (;;) {
            unsigned char c;
            ssize_t count = recv(tr.fd, &c, 1, 0);
            if (count < 0) {
                if (errno == EINTR && !signal_received) continue;
                fprintf(stderr, "ssh: read from %s failed: %s\n", destination_host,
                        strerror(errno));
                buf_free(&line);
                return -1;
            }
            if (count == 0) {
                fprintf(stderr, "ssh: connection closed by %s port %d\n",
                        destination_host, opt.port);
                buf_free(&line);
                return -1;
            }
            if (c == '\n') break;
            if (line.len < 1024) buf_append(&line, &c, 1);
        }
        while (line.len > 0 && line.data[line.len - 1] == '\r') line.len--;
        buf_append_u8(&line, 0);
        line.len--;
        if (strncmp((char *)line.data, "SSH-", 4) == 0) {
            if (strncmp((char *)line.data, "SSH-2.0-", 8) != 0 &&
                strncmp((char *)line.data, "SSH-1.99-", 9) != 0) {
                fprintf(stderr, "ssh: protocol major versions differ: %s\n",
                        line.data);
                buf_free(&line);
                return -1;
            }
            tr.server_banner = xstrdup((char *)line.data);
            vlog("Remote protocol version 2.0, remote software version %s",
                 tr.server_banner + 8);
            buf_free(&line);
            return 0;
        }
        if (line.len > 0) fprintf(stderr, "%s\n", line.data);
    }
    fprintf(stderr, "ssh: no SSH banner from %s\n", destination_host);
    buf_free(&line);
    return -1;
}

static void usage(void) {
    fprintf(stderr,
            "usage: ssh [-v] [-t] [-T] [-p port] [-l user] [-i identity]\n"
            "           [-F config] [-o option] [user@]host [command ...]\n"
            "       ssh -V\n");
}

static void print_version(void) {
    fprintf(stderr, "JapOS ssh %s, Mbed TLS 3.6.8\n", SSH_VERSION);
}

int main(int argc, char **argv) {
    memset(&opt, 0, sizeof(opt));
    memset(&tr, 0, sizeof(tr));
    memset(&channel, 0, sizeof(channel));
    tr.fd = -1;
    opt.port = 22;
    opt.connect_timeout = 30;
    opt.rekey_limit = 1024ULL * 1024ULL * 1024ULL;
    opt.password_prompts = 3;
    opt.kex_algorithms = xstrdup(DEFAULT_KEX);
    opt.hostkey_algorithms = xstrdup(DEFAULT_HOSTKEY);
    opt.ciphers = xstrdup(DEFAULT_CIPHERS);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGHUP, signal_handler);
    atexit(restore_terminal);
    char *config_file = NULL;
    char *cli_user = NULL;
    int cli_port = 0;
    int cli_tty = 0;
    struct options cli_options;
    memset(&cli_options, 0, sizeof(cli_options));
    cli_options.port = 22;
    cli_options.connect_timeout = 30;
    cli_options.rekey_limit = opt.rekey_limit;
    cli_options.password_prompts = 3;
    cli_options.kex_algorithms = xstrdup(DEFAULT_KEX);
    cli_options.hostkey_algorithms = xstrdup(DEFAULT_HOSTKEY);
    cli_options.ciphers = xstrdup(DEFAULT_CIPHERS);
    int index = 1;
    for (; index < argc; index++) {
        const char *arg = argv[index];
        if (strcmp(arg, "--") == 0) {
            index++;
            break;
        }
        if (arg[0] != '-' || arg[1] == 0) break;
        if (strcmp(arg, "--version") == 0) {
            print_version();
            return 0;
        }
        if (strcmp(arg, "--help") == 0) {
            usage();
            return 0;
        }
        int consumed_next = 0;
        for (size_t pos = 1; arg[pos]; pos++) {
            char flag = arg[pos];
            const char *value = NULL;
            if (flag == 'p' || flag == 'l' || flag == 'i' || flag == 'F' ||
                flag == 'o') {
                if (arg[pos + 1]) value = arg + pos + 1;
                else if (index + 1 < argc) {
                    value = argv[index + 1];
                    consumed_next = 1;
                } else {
                    fprintf(stderr, "ssh: option requires an argument -- %c\n", flag);
                    usage();
                    return 255;
                }
            }
            if (flag == 'v') {
                verbose_flag = 1;
            } else if (flag == 'q') {
                verbose_flag = 0;
            } else if (flag == 't') {
                cli_tty = 1;
            } else if (flag == 'T') {
                cli_tty = -1;
            } else if (flag == 'V') {
                print_version();
                return 0;
            } else if (flag == 'h') {
                usage();
                return 0;
            } else if (flag == '4') {
            } else if (flag == 'p') {
                cli_port = atoi(value);
                if (cli_port < 1 || cli_port > 65535) {
                    fprintf(stderr, "ssh: bad port '%s'\n", value);
                    return 255;
                }
                break;
            } else if (flag == 'l') {
                free(cli_user);
                cli_user = xstrdup(value);
                break;
            } else if (flag == 'i') {
                add_identity(&cli_options, value, 1);
                break;
            } else if (flag == 'F') {
                free(config_file);
                config_file = expand_home(value);
                break;
            } else if (flag == 'o') {
                char *copy = xstrdup(value);
                char *equals = strchr(copy, '=');
                char *keyword = copy;
                char *option_value;
                if (equals) {
                    *equals = 0;
                    option_value = equals + 1;
                } else {
                    option_value = copy + strlen(copy);
                    while (*option_value && isspace((unsigned char)*option_value))
                        option_value++;
                }
                if (!option_value[0] &&
                    !(strcasecmp(keyword, "BatchMode") == 0)) {
                    char *space = keyword;
                    while (*space && !isspace((unsigned char)*space)) space++;
                    if (*space) {
                        *space = 0;
                        option_value = trim(space + 1);
                    }
                }
                if (apply_option(&cli_options, keyword, option_value, 1) != 0) {
                    fprintf(stderr, "ssh: bad option %s\n", value);
                    free(copy);
                    return 255;
                }
                free(copy);
                break;
            } else {
                fprintf(stderr, "ssh: unknown option -- %c\n", flag);
                usage();
                return 255;
            }
        }
        if (consumed_next) index++;
    }
    if (index >= argc) {
        usage();
        return 255;
    }
    const char *destination = argv[index++];
    const char *at = strrchr(destination, '@');
    char *destination_user = NULL;
    const char *host_part = destination;
    if (at && at != destination) {
        destination_user = xstrndup(destination, (size_t)(at - destination));
        host_part = at + 1;
    }
    if (!host_part[0]) {
        usage();
        return 255;
    }
    snprintf(destination_alias, sizeof(destination_alias), "%s", host_part);
    if (config_file) {
        read_config_file(config_file, destination_alias);
    } else {
        char *home = home_dir();
        char user_config[700];
        snprintf(user_config, sizeof(user_config), "%s/.ssh/config", home);
        free(home);
        read_config_file(user_config, destination_alias);
        read_config_file("/etc/ssh/ssh.conf", destination_alias);
    }
    if (cli_options.set_mask & OPT_HOSTNAME) {
        free(opt.hostname);
        opt.hostname = cli_options.hostname;
    }
    if (cli_options.set_mask & OPT_USER) {
        free(opt.user);
        opt.user = cli_options.user;
    }
    if (cli_options.set_mask & OPT_PORT) opt.port = cli_options.port;
    if (cli_options.set_mask & OPT_STRICT) {
        free(opt.strict_host_key);
        opt.strict_host_key = cli_options.strict_host_key;
    }
    if (cli_options.set_mask & OPT_KNOWN_HOSTS) {
        free(opt.known_hosts);
        opt.known_hosts = cli_options.known_hosts;
    }
    if (cli_options.set_mask & OPT_TIMEOUT)
        opt.connect_timeout = cli_options.connect_timeout;
    if (cli_options.set_mask & OPT_REKEY) opt.rekey_limit = cli_options.rekey_limit;
    if (cli_options.set_mask & OPT_BATCH) opt.batch_mode = cli_options.batch_mode;
    if (cli_options.set_mask & OPT_PREFERRED) {
        free(opt.preferred_auth);
        opt.preferred_auth = cli_options.preferred_auth;
    }
    if (cli_options.set_mask & OPT_KEX) {
        free(opt.kex_algorithms);
        opt.kex_algorithms = cli_options.kex_algorithms;
    }
    if (cli_options.set_mask & OPT_HOSTKEY) {
        free(opt.hostkey_algorithms);
        opt.hostkey_algorithms = cli_options.hostkey_algorithms;
    }
    if (cli_options.set_mask & OPT_CIPHERS) {
        free(opt.ciphers);
        opt.ciphers = cli_options.ciphers;
    }
    if (cli_options.set_mask & OPT_ALIVE)
        opt.server_alive_interval = cli_options.server_alive_interval;
    if (cli_options.set_mask & OPT_TTY) opt.request_tty = cli_options.request_tty;
    if (cli_options.set_mask & OPT_PROMPTS)
        opt.password_prompts = cli_options.password_prompts;
    for (int i = 0; i < cli_options.identity_count; i++)
        add_identity(&opt, cli_options.identity_files[i], 1);
    if (cli_port) opt.port = cli_port;
    if (cli_tty) opt.request_tty = cli_tty;
    snprintf(destination_host, sizeof(destination_host), "%s",
             opt.hostname ? opt.hostname : host_part);
    const char *user = cli_user ? cli_user
                       : destination_user ? destination_user
                       : opt.user ? opt.user
                       : getenv("USER");
    if (!user || !user[0]) user = getuid() == 0 ? "root" : "user";
    char *user_copy = xstrdup(user);
    if (!opt.known_hosts) {
        char *home = home_dir();
        size_t size = strlen(home) + 32;
        opt.known_hosts = xmalloc(size);
        snprintf(opt.known_hosts, size, "%s/.ssh/known_hosts", home);
        free(home);
    }
    if (opt.identity_count == 0) {
        char *home = home_dir();
        char path[700];
        const char *names[] = {"id_ecdsa", "id_rsa", NULL};
        for (int i = 0; names[i]; i++) {
            snprintf(path, sizeof(path), "%s/.ssh/%s", home, names[i]);
            if (access(path, R_OK) == 0) add_identity(&opt, path, 0);
        }
        free(home);
    }
    struct buf command;
    buf_init(&command);
    for (int i = index; i < argc; i++) {
        if (i > index) buf_append(&command, " ", 1);
        buf_append(&command, argv[i], strlen(argv[i]));
    }
    buf_append_u8(&command, 0);
    command.len--;
    int have_command = index < argc;
    int want_pty;
    if (opt.request_tty > 0) want_pty = 1;
    else if (opt.request_tty < 0) want_pty = 0;
    else want_pty = !have_command && isatty(0);
    mbedtls_gcm_init(&tr.send_gcm);
    mbedtls_gcm_init(&tr.recv_gcm);
    buf_init(&tr.inbuf);
    tr.fd = connect_tcp(destination_host, opt.port);
    if (tr.fd < 0) return 255;
    if (exchange_banner() != 0) {
        close(tr.fd);
        return 255;
    }
    if (do_kex(NULL, 0) != 0) {
        close(tr.fd);
        return 255;
    }
    vlog("SSH2_MSG_NEWKEYS received");
    vlog("SSH2_MSG_NEWKEYS sent");
    if (authenticate(user_copy) != 0) {
        close(tr.fd);
        return 255;
    }
    if (open_channel() != 0) {
        close(tr.fd);
        return 255;
    }
    send_env_request();
    if (want_pty && request_pty() != 0) {
        fprintf(stderr, "ssh: pty request failed\n");
        close(tr.fd);
        return 255;
    }
    if (have_command) {
        struct buf extra;
        buf_init(&extra);
        buf_append_string(&extra, command.data, command.len);
        int sent = send_channel_request("exec", 1, &extra);
        buf_free(&extra);
        if (sent != 0 || wait_channel_request() != 0) {
            fprintf(stderr, "ssh: remote command request failed\n");
            close(tr.fd);
            return 255;
        }
    } else {
        if (send_channel_request("shell", 1, NULL) != 0 ||
            wait_channel_request() != 0) {
            fprintf(stderr, "ssh: shell request failed\n");
            close(tr.fd);
            return 255;
        }
    }
    int result = run_session(want_pty);
    restore_terminal();
    struct buf disconnect;
    buf_init(&disconnect);
    buf_append_u8(&disconnect, 1);
    buf_append_u32(&disconnect, 11);
    buf_append_cstring(&disconnect, "Bye");
    buf_append_cstring(&disconnect, "");
    send_packet(disconnect.data, disconnect.len);
    buf_free(&disconnect);
    close(tr.fd);
    buf_free(&command);
    free(user_copy);
    return result;
}
