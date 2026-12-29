#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include "tg.h"
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define TG_MAX_WIDTH 200
#define TG_MAX_HEIGHT 64

typedef struct {
    char ch;
    unsigned char fg;
    unsigned char bg;
} TgCell;

static TgCell screen_cells[TG_MAX_HEIGHT][TG_MAX_WIDTH];
static TgCell shown_cells[TG_MAX_HEIGHT][TG_MAX_WIDTH];
static int screen_width = 128;
static int screen_height = 48;
static int shown_valid;
static struct termios original_termios;
static int have_termios;
static int terminal_active;
static unsigned int rng_state;

static void write_all(const char *text, int length)
{
    while (length > 0) {
        ssize_t written = write(1, text, (size_t)length);
        if (written <= 0)
            return;
        text += written;
        length -= (int)written;
    }
}

static void write_text(const char *text)
{
    write_all(text, (int)strlen(text));
}

void tg_shutdown(void)
{
    if (!terminal_active)
        return;
    terminal_active = 0;
    write_text("\033[0m\033[?25h\033[2J\033[H");
    if (have_termios)
        tcsetattr(0, TCSANOW, &original_termios);
}

static void signal_handler(int signal_number)
{
    (void)signal_number;
    tg_shutdown();
    _exit(0);
}

int tg_init(void)
{
    struct winsize ws;
    unsigned int seed = 0;
    if (terminal_active)
        return 0;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col >= 40 && ws.ws_row >= 20) {
        screen_width = ws.ws_col;
        screen_height = ws.ws_row;
    }
    if (screen_width > TG_MAX_WIDTH)
        screen_width = TG_MAX_WIDTH;
    if (screen_height > TG_MAX_HEIGHT)
        screen_height = TG_MAX_HEIGHT;
    have_termios = tcgetattr(0, &original_termios) == 0;
    if (have_termios) {
        struct termios raw = original_termios;
        raw.c_lflag &= ~(unsigned int)(ICANON | ECHO | ISIG);
#ifdef IEXTEN
        raw.c_lflag &= ~(unsigned int)IEXTEN;
#endif
#ifdef IXON
        raw.c_iflag &= ~(unsigned int)IXON;
#endif
        tcsetattr(0, TCSANOW, &raw);
    }
    if (getrandom(&seed, sizeof(seed), 0) != (ssize_t)sizeof(seed) || seed == 0)
        seed = (unsigned int)(tg_now_ms() ^ (getpid() << 16) ^ 0x9e3779b9u);
    rng_state = seed;
    terminal_active = 1;
    shown_valid = 0;
    atexit(tg_shutdown);
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGHUP, signal_handler);
    write_text("\033[0m\033[2J\033[H\033[?25l");
    tg_clear(TG_WHITE, TG_BLACK);
    tg_present();
    return 0;
}

int tg_width(void)
{
    return screen_width;
}

int tg_height(void)
{
    return screen_height;
}

void tg_clear(int fg, int bg)
{
    int x;
    int y;
    for (y = 0; y < screen_height; y++) {
        for (x = 0; x < screen_width; x++) {
            screen_cells[y][x].ch = ' ';
            screen_cells[y][x].fg = (unsigned char)fg;
            screen_cells[y][x].bg = (unsigned char)bg;
        }
    }
}

void tg_put(int x, int y, char ch, int fg, int bg)
{
    if (x < 0 || y < 0 || x >= screen_width || y >= screen_height)
        return;
    if (ch < 32 || ch > 126)
        ch = '?';
    screen_cells[y][x].ch = ch;
    screen_cells[y][x].fg = (unsigned char)fg;
    screen_cells[y][x].bg = (unsigned char)bg;
}

void tg_text(int x, int y, const char *text, int fg, int bg)
{
    int i;
    for (i = 0; text[i] != '\0'; i++)
        tg_put(x + i, y, text[i], fg, bg);
}

void tg_textf(int x, int y, int fg, int bg, const char *format, ...)
{
    char buffer[256];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    tg_text(x, y, buffer, fg, bg);
}

void tg_center(int y, const char *text, int fg, int bg)
{
    int x = (screen_width - (int)strlen(text)) / 2;
    if (x < 0)
        x = 0;
    tg_text(x, y, text, fg, bg);
}

void tg_fill(int x, int y, int width, int height, char ch, int fg, int bg)
{
    int i;
    int j;
    for (j = 0; j < height; j++)
        for (i = 0; i < width; i++)
            tg_put(x + i, y + j, ch, fg, bg);
}

void tg_box(int x, int y, int width, int height, int fg, int bg, const char *title)
{
    int i;
    if (width < 2 || height < 2)
        return;
    tg_put(x, y, '+', fg, bg);
    tg_put(x + width - 1, y, '+', fg, bg);
    tg_put(x, y + height - 1, '+', fg, bg);
    tg_put(x + width - 1, y + height - 1, '+', fg, bg);
    for (i = 1; i < width - 1; i++) {
        tg_put(x + i, y, '-', fg, bg);
        tg_put(x + i, y + height - 1, '-', fg, bg);
    }
    for (i = 1; i < height - 1; i++) {
        tg_put(x, y + i, '|', fg, bg);
        tg_put(x + width - 1, y + i, '|', fg, bg);
    }
    if (title != NULL && title[0] != '\0') {
        tg_put(x + 2, y, ' ', fg, bg);
        tg_text(x + 3, y, title, fg, bg);
        tg_put(x + 3 + (int)strlen(title), y, ' ', fg, bg);
    }
}

static int fg_code(int color)
{
    if (color >= 8)
        return 90 + (color - 8);
    return 30 + color;
}

static int bg_code(int color)
{
    if (color >= 8)
        return 100 + (color - 8);
    return 40 + color;
}

void tg_present(void)
{
    static char output[TG_MAX_WIDTH * TG_MAX_HEIGHT * 4 + 4096];
    int length = 0;
    int x;
    int y;
    int current_fg = -1;
    int current_bg = -1;
    int cursor_x = -1;
    int cursor_y = -1;
    for (y = 0; y < screen_height; y++) {
        for (x = 0; x < screen_width; x++) {
            TgCell cell = screen_cells[y][x];
            if (x == screen_width - 1 && y == screen_height - 1)
                continue;
            if (shown_valid && shown_cells[y][x].ch == cell.ch &&
                shown_cells[y][x].fg == cell.fg && shown_cells[y][x].bg == cell.bg)
                continue;
            if (cursor_x != x || cursor_y != y) {
                length += snprintf(output + length, sizeof(output) - (size_t)length,
                                   "\033[%d;%dH", y + 1, x + 1);
            }
            if (current_fg != cell.fg || current_bg != cell.bg) {
                length += snprintf(output + length, sizeof(output) - (size_t)length,
                                   "\033[0;%d;%dm", fg_code(cell.fg), bg_code(cell.bg));
                current_fg = cell.fg;
                current_bg = cell.bg;
            }
            output[length++] = cell.ch;
            cursor_x = x + 1;
            cursor_y = y;
            if (cursor_x >= screen_width) {
                cursor_x = -1;
                cursor_y = -1;
            }
        }
    }
    if (length > 0)
        write_all(output, length);
    memcpy(shown_cells, screen_cells, sizeof(screen_cells));
    shown_valid = 1;
}

static int read_byte(int timeout_ms)
{
    struct pollfd pfd;
    unsigned char c;
    int ready;
    pfd.fd = 0;
    pfd.events = POLLIN;
    pfd.revents = 0;
    ready = poll(&pfd, 1, timeout_ms);
    if (ready <= 0)
        return -1;
    if (read(0, &c, 1) != 1)
        return -2;
    return c;
}

int tg_read_key(int timeout_ms)
{
    int c = read_byte(timeout_ms);
    int second;
    int third;
    if (c == -1)
        return TG_KEY_NONE;
    if (c == -2)
        return TG_KEY_CTRL_C;
    if (c == '\n')
        return TG_KEY_ENTER;
    if (c != 27)
        return c;
    second = read_byte(30);
    if (second == -1)
        return TG_KEY_ESC;
    if (second == 'O') {
        third = read_byte(30);
        if (third == 'P')
            return TG_KEY_F1;
        if (third == 'H')
            return TG_KEY_HOME;
        if (third == 'F')
            return TG_KEY_END;
        return TG_KEY_ESC;
    }
    if (second != '[')
        return TG_KEY_ESC;
    third = read_byte(30);
    if (third == 'A')
        return TG_KEY_UP;
    if (third == 'B')
        return TG_KEY_DOWN;
    if (third == 'C')
        return TG_KEY_RIGHT;
    if (third == 'D')
        return TG_KEY_LEFT;
    if (third == 'H')
        return TG_KEY_HOME;
    if (third == 'F')
        return TG_KEY_END;
    if (third >= '1' && third <= '8') {
        int fourth = read_byte(30);
        if (fourth == '~') {
            if (third == '1' || third == '7')
                return TG_KEY_HOME;
            if (third == '4' || third == '8')
                return TG_KEY_END;
            if (third == '3')
                return TG_KEY_DELETE;
            if (third == '5')
                return TG_KEY_PAGE_UP;
            if (third == '6')
                return TG_KEY_PAGE_DOWN;
        }
        if (fourth == ';') {
            int fifth = read_byte(30);
            int sixth = read_byte(30);
            (void)fifth;
            if (sixth == 'A')
                return TG_KEY_UP;
            if (sixth == 'B')
                return TG_KEY_DOWN;
            if (sixth == 'C')
                return TG_KEY_RIGHT;
            if (sixth == 'D')
                return TG_KEY_LEFT;
        }
    }
    return TG_KEY_ESC;
}

int tg_is_quit(int key)
{
    return key == 'q' || key == 'Q' || key == TG_KEY_ESC || key == TG_KEY_CTRL_C;
}

long tg_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

int tg_rand(int range)
{
    unsigned int value;
    if (range <= 0)
        return 0;
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    value = rng_state;
    return (int)(value % (unsigned int)range);
}

static void score_path(char *buffer, size_t size, int make_dir)
{
    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0')
        home = "/root";
    snprintf(buffer, size, "%s/.term-games", home);
    if (make_dir)
        mkdir(buffer, 0755);
    snprintf(buffer + strlen(buffer), size - strlen(buffer), "/scores.txt");
}

int tg_score_get(const char *name)
{
    char path[512];
    char line[256];
    FILE *file;
    int best = 0;
    score_path(path, sizeof(path), 0);
    file = fopen(path, "r");
    if (file == NULL)
        return 0;
    while (fgets(line, sizeof(line), file) != NULL) {
        char entry[64];
        int value;
        if (sscanf(line, "%63s %d", entry, &value) == 2 && strcmp(entry, name) == 0)
            best = value;
    }
    fclose(file);
    return best;
}

void tg_score_set(const char *name, int score)
{
    char path[512];
    char temp_path[512];
    char line[256];
    FILE *in;
    FILE *out;
    int written = 0;
    if (score <= tg_score_get(name))
        return;
    score_path(path, sizeof(path), 1);
    snprintf(temp_path, sizeof(temp_path), "%s.tmp", path);
    in = fopen(path, "r");
    out = fopen(temp_path, "w");
    if (out == NULL) {
        if (in != NULL)
            fclose(in);
        return;
    }
    if (in != NULL) {
        while (fgets(line, sizeof(line), in) != NULL) {
            char entry[64];
            int value;
            if (sscanf(line, "%63s %d", entry, &value) == 2 && strcmp(entry, name) == 0) {
                fprintf(out, "%s %d\n", name, score);
                written = 1;
            } else {
                fputs(line, out);
            }
        }
        fclose(in);
    }
    if (!written)
        fprintf(out, "%s %d\n", name, score);
    fclose(out);
    rename(temp_path, path);
}

void tg_header(const char *title, const char *right)
{
    tg_fill(0, 0, tg_width(), 1, ' ', TG_BWHITE, TG_BLUE);
    tg_text(2, 0, title, TG_BWHITE, TG_BLUE);
    if (right != NULL)
        tg_text(tg_width() - (int)strlen(right) - 2, 0, right, TG_BYELLOW, TG_BLUE);
}

void tg_footer(const char *text)
{
    tg_fill(0, tg_height() - 1, tg_width(), 1, ' ', TG_WHITE, TG_BBLACK);
    tg_text(2, tg_height() - 1, text, TG_WHITE, TG_BBLACK);
}

int tg_end_screen(const char *title, const char *line1, const char *line2, int fg)
{
    int width = 56;
    int height = 11;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    int key;
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, fg, TG_BLACK, NULL);
    tg_center(y + 2, title, fg, TG_BLACK);
    if (line1 != NULL)
        tg_center(y + 4, line1, TG_BWHITE, TG_BLACK);
    if (line2 != NULL)
        tg_center(y + 5, line2, TG_WHITE, TG_BLACK);
    tg_center(y + 8, "Enter: play again    q: back to menu", TG_BYELLOW, TG_BLACK);
    tg_present();
    for (;;) {
        key = tg_read_key(-1);
        if (key == TG_KEY_ENTER || key == ' ')
            return 1;
        if (tg_is_quit(key))
            return 0;
    }
}
