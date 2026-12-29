#include "tg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int gaa_min(int a, int b)
{
    return a < b ? a : b;
}

static int gaa_max(int a, int b)
{
    return a > b ? a : b;
}

static int gaa_clamp(int value, int low, int high)
{
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

static float gaa_absf(float value)
{
    return value < 0.0f ? -value : value;
}

static float gaa_clampf(float value, float low, float high)
{
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

static float gaa_sqrtf(float value)
{
    float guess;
    int i;
    if (value <= 0.0f)
        return 0.0f;
    guess = value > 1.0f ? value : 1.0f;
    for (i = 0; i < 16; i++)
        guess = (guess + value / guess) * 0.5f;
    return guess;
}

static float gaa_sin(float value)
{
    const float pi = 3.14159265f;
    float x2;
    while (value > pi)
        value -= 2.0f * pi;
    while (value < -pi)
        value += 2.0f * pi;
    x2 = value * value;
    return value * (1.0f + x2 * (-1.0f / 6.0f + x2 * (1.0f / 120.0f +
           x2 * (-1.0f / 5040.0f + x2 * (1.0f / 362880.0f)))));
}

static float gaa_cos(float value)
{
    return gaa_sin(value + 1.57079633f);
}

static int gaa_pause(const char *title)
{
    int width = 46;
    int height = 9;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    int key;
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BYELLOW, TG_BLACK, NULL);
    tg_center(y + 2, title, TG_BCYAN, TG_BLACK);
    tg_center(y + 4, "PAUSED", TG_BYELLOW, TG_BLACK);
    tg_center(y + 6, "p / Enter: resume    q: back to menu", TG_WHITE, TG_BLACK);
    tg_present();
    for (;;) {
        key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 1;
        if (key == 'p' || key == 'P' || key == TG_KEY_ENTER || key == ' ')
            return 0;
    }
}

static void gaa_stars(int x, int y, int width, int height, int seed)
{
    int i;
    int j;
    for (j = 0; j < height; j++) {
        for (i = 0; i < width; i++) {
            int hash = (i + x) * 73 + (j + y) * 149 + seed * 31;
            if (hash % 97 == 0)
                tg_put(x + i, y + j, '.', TG_BBLACK, TG_BLACK);
            else if (hash % 211 == 0)
                tg_put(x + i, y + j, '*', TG_WHITE, TG_BLACK);
        }
    }
}

static void gaa_banner(const char *text)
{
    int width = (int)strlen(text) + 8;
    int x;
    int y;
    if (width < 30)
        width = 30;
    x = (tg_width() - width) / 2;
    y = tg_height() / 2 - 3;
    tg_fill(x, y, width, 5, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, 5, TG_BCYAN, TG_BLACK, NULL);
    tg_center(y + 2, text, TG_BYELLOW, TG_BLACK);
}

#define SNAKE_MAX_CELLS 2200

typedef struct {
    int gw;
    int gh;
    int ox;
    int oy;
    int len;
    int dir;
    int queue[4];
    int qhead;
    int qcount;
    int apple_x;
    int apple_y;
    int score;
    int best;
    int apples;
    int x[SNAKE_MAX_CELLS];
    int y[SNAKE_MAX_CELLS];
} Snake;

static const int snake_dx[4] = {1, 0, -1, 0};
static const int snake_dy[4] = {0, 1, 0, -1};

static int snake_on_body(const Snake *s, int x, int y, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        if (s->x[i] == x && s->y[i] == y)
            return 1;
    }
    return 0;
}

static int snake_place_apple(Snake *s)
{
    int tries;
    if (s->len >= s->gw * s->gh)
        return 0;
    for (tries = 0; tries < 4000; tries++) {
        int x = tg_rand(s->gw);
        int y = tg_rand(s->gh);
        if (!snake_on_body(s, x, y, s->len)) {
            s->apple_x = x;
            s->apple_y = y;
            return 1;
        }
    }
    {
        int x;
        int y;
        for (y = 0; y < s->gh; y++) {
            for (x = 0; x < s->gw; x++) {
                if (!snake_on_body(s, x, y, s->len)) {
                    s->apple_x = x;
                    s->apple_y = y;
                    return 1;
                }
            }
        }
    }
    return 0;
}

static void snake_init(Snake *s)
{
    int i;
    s->gw = gaa_min(52, (tg_width() - 12) / 2);
    s->gw = gaa_max(16, s->gw);
    s->gh = gaa_min(38, tg_height() - 8);
    s->gh = gaa_max(12, s->gh);
    s->ox = (tg_width() - (s->gw * 2 + 2)) / 2;
    s->oy = gaa_max(2, (tg_height() - (s->gh + 2)) / 2);
    s->len = 5;
    s->dir = 0;
    s->qhead = 0;
    s->qcount = 0;
    s->score = 0;
    s->apples = 0;
    s->best = tg_score_get("snake");
    for (i = 0; i < s->len; i++) {
        s->x[i] = s->gw / 2 - i;
        s->y[i] = s->gh / 2;
    }
    snake_place_apple(s);
}

static void snake_draw(const Snake *s)
{
    char right[96];
    int i;
    int j;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "Score %d    Best %d    Length %d",
             s->score, gaa_max(s->best, s->score), s->len);
    tg_header("SNAKE", right);
    tg_footer("Arrows / WASD: steer    p: pause    q: back to menu");
    tg_box(s->ox, s->oy, s->gw * 2 + 2, s->gh + 2, TG_GREEN, TG_BLACK, NULL);
    for (j = 0; j < s->gh; j++) {
        for (i = 0; i < s->gw; i++) {
            if ((i + j) % 2 == 0)
                tg_put(s->ox + 1 + i * 2, s->oy + 1 + j, '.',
                       TG_BBLACK, TG_BLACK);
        }
    }
    tg_put(s->ox + 1 + s->apple_x * 2, s->oy + 1 + s->apple_y, '*',
           TG_BWHITE, TG_BRED);
    tg_put(s->ox + 2 + s->apple_x * 2, s->oy + 1 + s->apple_y, '*',
           TG_BWHITE, TG_BRED);
    for (i = s->len - 1; i >= 1; i--) {
        int color = (i % 2 == 0) ? TG_GREEN : TG_BGREEN;
        tg_fill(s->ox + 1 + s->x[i] * 2, s->oy + 1 + s->y[i], 2, 1, ' ',
                color, color);
    }
    tg_put(s->ox + 1 + s->x[0] * 2, s->oy + 1 + s->y[0], 'o',
           TG_BLACK, TG_BYELLOW);
    tg_put(s->ox + 2 + s->x[0] * 2, s->oy + 1 + s->y[0], 'o',
           TG_BLACK, TG_BYELLOW);
    tg_present();
}

static void snake_queue_dir(Snake *s, int dir)
{
    int last;
    if (s->qcount >= 4)
        return;
    last = s->qcount > 0 ? s->queue[(s->qhead + s->qcount - 1) % 4] : s->dir;
    if (dir == last || dir == (last + 2) % 4)
        return;
    s->queue[(s->qhead + s->qcount) % 4] = dir;
    s->qcount++;
}

static int snake_step(Snake *s)
{
    int nx;
    int ny;
    int eating;
    int check;
    if (s->qcount > 0) {
        int dir = s->queue[s->qhead];
        s->qhead = (s->qhead + 1) % 4;
        s->qcount--;
        if (dir != (s->dir + 2) % 4)
            s->dir = dir;
    }
    nx = s->x[0] + snake_dx[s->dir];
    ny = s->y[0] + snake_dy[s->dir];
    if (nx < 0 || ny < 0 || nx >= s->gw || ny >= s->gh)
        return 1;
    eating = nx == s->apple_x && ny == s->apple_y;
    check = eating ? s->len : s->len - 1;
    if (snake_on_body(s, nx, ny, check))
        return 1;
    if (eating) {
        memmove(&s->x[1], &s->x[0], (size_t)s->len * sizeof(int));
        memmove(&s->y[1], &s->y[0], (size_t)s->len * sizeof(int));
        s->len++;
        s->apples++;
        s->score += 10;
    } else {
        memmove(&s->x[1], &s->x[0], (size_t)(s->len - 1) * sizeof(int));
        memmove(&s->y[1], &s->y[0], (size_t)(s->len - 1) * sizeof(int));
    }
    s->x[0] = nx;
    s->y[0] = ny;
    if (eating && !snake_place_apple(s))
        return 2;
    return 0;
}

int game_snake(void)
{
    Snake s;
    for (;;) {
        int result = 0;
        char line1[96];
        char line2[96];
        snake_init(&s);
        while (result == 0) {
            int interval;
            long deadline;
            snake_draw(&s);
            interval = gaa_max(55, 135 - s.apples * 3);
            if (s.dir == 1 || s.dir == 3)
                interval = interval * 3 / 5;
            deadline = tg_now_ms() + interval;
            for (;;) {
                long remaining = deadline - tg_now_ms();
                int key;
                if (remaining <= 0)
                    break;
                key = tg_read_key((int)remaining);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("snake", s.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (gaa_pause("SNAKE")) {
                        tg_score_set("snake", s.score);
                        return 0;
                    }
                    deadline = tg_now_ms() + interval;
                } else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
                    snake_queue_dir(&s, 0);
                } else if (key == TG_KEY_DOWN || key == 's' || key == 'S') {
                    snake_queue_dir(&s, 1);
                } else if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
                    snake_queue_dir(&s, 2);
                } else if (key == TG_KEY_UP || key == 'w' || key == 'W') {
                    snake_queue_dir(&s, 3);
                }
            }
            result = snake_step(&s);
        }
        tg_score_set("snake", s.score);
        snprintf(line1, sizeof(line1), "Score %d    Best %d",
                 s.score, gaa_max(s.best, s.score));
        snprintf(line2, sizeof(line2), "Length %d    Apples eaten %d",
                 s.len, s.apples);
        if (!tg_end_screen(result == 2 ? "YOU FILLED THE BOARD" : "GAME OVER",
                           line1, line2, TG_BGREEN))
            return 0;
    }
}

typedef struct {
    int ox;
    int oy;
    int fw;
    int fh;
    int paddle_h;
    float player_y;
    float cpu_y;
    float ball_x;
    float ball_y;
    float ball_vx;
    float ball_vy;
    int player_score;
    int cpu_score;
    int rally;
    int best_rally;
    int best;
    int serve_ticks;
    int cpu_error;
    int move_dir;
    int move_ticks;
} Pong;

static const char *pong_digits[10][5] = {
    {"###", "# #", "# #", "# #", "###"},
    {"  #", "  #", "  #", "  #", "  #"},
    {"###", "  #", "###", "#  ", "###"},
    {"###", "  #", " ##", "  #", "###"},
    {"# #", "# #", "###", "  #", "  #"},
    {"###", "#  ", "###", "  #", "###"},
    {"###", "#  ", "###", "# #", "###"},
    {"###", "  #", "  #", "  #", "  #"},
    {"###", "# #", "###", "# #", "###"},
    {"###", "# #", "###", "  #", "###"}
};

static void pong_digit(int x, int y, int digit, int color)
{
    int i;
    int j;
    for (j = 0; j < 5; j++) {
        for (i = 0; i < 3; i++) {
            if (pong_digits[digit][j][i] == '#')
                tg_fill(x + i * 2, y + j, 2, 1, ' ', color, color);
        }
    }
}

static void pong_reset_ball(Pong *p, int direction)
{
    float speed = 1.55f + (float)(p->player_score + p->cpu_score) * 0.05f;
    if (speed > 2.1f)
        speed = 2.1f;
    p->ball_x = (float)(p->ox + p->fw / 2);
    p->ball_y = (float)(p->oy + p->fh / 2);
    p->ball_vx = speed * (float)direction;
    p->ball_vy = (float)(tg_rand(81) - 40) / 100.0f;
    p->serve_ticks = 28;
    p->rally = 0;
    p->cpu_error = tg_rand(9) - 4;
}

static void pong_init(Pong *p)
{
    p->fw = gaa_min(112, tg_width() - 8);
    p->fw = gaa_max(48, p->fw);
    p->fh = gaa_min(36, tg_height() - 11);
    p->fh = gaa_max(18, p->fh);
    p->ox = (tg_width() - p->fw) / 2;
    p->oy = 7;
    p->paddle_h = gaa_clamp(p->fh / 5, 5, 8);
    p->player_y = (float)(p->oy + (p->fh - p->paddle_h) / 2);
    p->cpu_y = p->player_y;
    p->player_score = 0;
    p->cpu_score = 0;
    p->rally = 0;
    p->best_rally = 0;
    p->best = tg_score_get("pong");
    p->move_dir = 0;
    p->move_ticks = 0;
    pong_reset_ball(p, tg_rand(2) == 0 ? -1 : 1);
}

static void pong_draw(const Pong *p)
{
    char right[96];
    int i;
    int center = tg_width() / 2;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "First to 7    Best rally %d",
             gaa_max(p->best, p->best_rally));
    tg_header("PONG", right);
    tg_footer("Up / Down or W / S: move    p: pause    q: back to menu");
    pong_digit(center - 14, 1, p->player_score, TG_BGREEN);
    pong_digit(center + 8, 1, p->cpu_score, TG_BRED);
    tg_text(center - 13, 6, "YOU", TG_BGREEN, TG_BLACK);
    tg_text(center + 9, 6, "CPU", TG_BRED, TG_BLACK);
    tg_box(p->ox, p->oy, p->fw, p->fh, TG_BBLUE, TG_BLACK, NULL);
    for (i = 1; i < p->fh - 1; i += 2)
        tg_put(p->ox + p->fw / 2, p->oy + i, ':', TG_BBLACK, TG_BLACK);
    tg_fill(p->ox + 2, (int)p->player_y, 2, p->paddle_h, ' ',
            TG_BGREEN, TG_BGREEN);
    tg_fill(p->ox + p->fw - 4, (int)p->cpu_y, 2, p->paddle_h, ' ',
            TG_BRED, TG_BRED);
    if (p->serve_ticks <= 0 || (p->serve_ticks / 4) % 2 == 0) {
        tg_put((int)p->ball_x, (int)p->ball_y, '(', TG_BYELLOW, TG_BLACK);
        tg_put((int)p->ball_x + 1, (int)p->ball_y, ')', TG_BYELLOW, TG_BLACK);
    }
    if (p->serve_ticks > 0)
        tg_center(p->oy + p->fh / 2 - 3, "READY", TG_BYELLOW, TG_BLACK);
    if (p->rally >= 4)
        tg_textf(p->ox + 2, p->oy + 1, TG_BCYAN, TG_BLACK,
                 "Rally %d", p->rally);
    tg_present();
}

static void pong_bounce(Pong *p, float paddle_y, int direction)
{
    float center = paddle_y + (float)p->paddle_h / 2.0f;
    float offset = (p->ball_y - center) / ((float)p->paddle_h / 2.0f);
    float speed = gaa_absf(p->ball_vx) * 1.04f + 0.03f;
    offset = gaa_clampf(offset, -1.0f, 1.0f);
    if (speed > 3.1f)
        speed = 3.1f;
    p->ball_vx = speed * (float)direction;
    p->ball_vy = offset * 1.35f;
    p->rally++;
    if (p->rally > p->best_rally)
        p->best_rally = p->rally;
}

static int pong_update(Pong *p)
{
    float low = (float)(p->oy + 1);
    float high = (float)(p->oy + p->fh - 1 - p->paddle_h);
    int step;
    if (p->move_ticks > 0) {
        p->player_y += (float)p->move_dir * 0.85f;
        p->move_ticks--;
    }
    p->player_y = gaa_clampf(p->player_y, low, high);
    {
        float target;
        float center = p->cpu_y + (float)p->paddle_h / 2.0f;
        float diff;
        float max_step = 0.42f + (float)p->player_score * 0.02f;
        if (max_step > 0.58f)
            max_step = 0.58f;
        if (p->ball_vx > 0.0f && p->serve_ticks <= 0)
            target = p->ball_y + (float)p->cpu_error;
        else
            target = (float)(p->oy + p->fh / 2);
        diff = target - center;
        if (diff > 0.4f)
            p->cpu_y += diff < max_step ? diff : max_step;
        else if (diff < -0.4f)
            p->cpu_y -= -diff < max_step ? -diff : max_step;
        p->cpu_y = gaa_clampf(p->cpu_y, low, high);
    }
    if (p->serve_ticks > 0) {
        p->serve_ticks--;
        return 0;
    }
    for (step = 0; step < 2; step++) {
        p->ball_x += p->ball_vx / 2.0f;
        p->ball_y += p->ball_vy / 2.0f;
        if (p->ball_y < (float)(p->oy + 1)) {
            p->ball_y = (float)(p->oy + 1);
            p->ball_vy = gaa_absf(p->ball_vy);
        }
        if (p->ball_y > (float)(p->oy + p->fh - 2)) {
            p->ball_y = (float)(p->oy + p->fh - 2);
            p->ball_vy = -gaa_absf(p->ball_vy);
        }
        if (p->ball_vx < 0.0f && p->ball_x <= (float)(p->ox + 4) &&
            p->ball_x > (float)(p->ox + 1) &&
            p->ball_y >= p->player_y - 0.5f &&
            p->ball_y <= p->player_y + (float)p->paddle_h - 0.5f) {
            p->ball_x = (float)(p->ox + 4);
            pong_bounce(p, p->player_y, 1);
            p->cpu_error = tg_rand(9) - 4;
        }
        if (p->ball_vx > 0.0f && p->ball_x + 1.0f >= (float)(p->ox + p->fw - 4) &&
            p->ball_x < (float)(p->ox + p->fw - 2) &&
            p->ball_y >= p->cpu_y - 0.5f &&
            p->ball_y <= p->cpu_y + (float)p->paddle_h - 0.5f) {
            p->ball_x = (float)(p->ox + p->fw - 6);
            pong_bounce(p, p->cpu_y, -1);
        }
    }
    if (p->ball_x < (float)(p->ox + 1)) {
        p->cpu_score++;
        if (p->cpu_score >= 7)
            return 2;
        pong_reset_ball(p, -1);
    } else if (p->ball_x > (float)(p->ox + p->fw - 2)) {
        p->player_score++;
        if (p->player_score >= 7)
            return 1;
        pong_reset_ball(p, 1);
    }
    return 0;
}

int game_pong(void)
{
    Pong p;
    for (;;) {
        int result = 0;
        char line1[96];
        char line2[96];
        pong_init(&p);
        while (result == 0) {
            long deadline;
            pong_draw(&p);
            deadline = tg_now_ms() + 30;
            for (;;) {
                long remaining = deadline - tg_now_ms();
                int key;
                if (remaining <= 0)
                    break;
                key = tg_read_key((int)remaining);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("pong", p.best_rally);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (gaa_pause("PONG")) {
                        tg_score_set("pong", p.best_rally);
                        return 0;
                    }
                    deadline = tg_now_ms() + 30;
                } else if (key == TG_KEY_UP || key == 'w' || key == 'W') {
                    p.move_dir = -1;
                    p.move_ticks = 4;
                } else if (key == TG_KEY_DOWN || key == 's' || key == 'S') {
                    p.move_dir = 1;
                    p.move_ticks = 4;
                }
            }
            result = pong_update(&p);
        }
        tg_score_set("pong", p.best_rally);
        snprintf(line1, sizeof(line1), "You %d  -  %d CPU",
                 p.player_score, p.cpu_score);
        snprintf(line2, sizeof(line2), "Best rally %d    Record %d",
                 p.best_rally, gaa_max(p.best, p.best_rally));
        if (!tg_end_screen(result == 1 ? "YOU WIN" : "CPU WINS",
                           line1, line2,
                           result == 1 ? TG_BGREEN : TG_BRED))
            return 0;
    }
}

#define TETRIS_W 10
#define TETRIS_H 20

typedef struct {
    int board[TETRIS_H][TETRIS_W];
    int bag[7];
    int bag_pos;
    int piece;
    int next;
    int px;
    int py;
    int rot;
    int score;
    int best;
    int lines;
    int level;
    int pieces;
    int over;
    int gravity_acc;
    long last_ms;
    long lock_since;
    int lock_resets;
    long soft_until;
} Tetris;

static const int tetris_size[7] = {4, 2, 3, 3, 3, 3, 3};
static const int tetris_color[7] = {
    TG_BCYAN, TG_BYELLOW, TG_BMAGENTA, TG_BGREEN, TG_BRED, TG_BBLUE, TG_BWHITE
};
static const int tetris_base[7][4][2] = {
    {{0, 1}, {1, 1}, {2, 1}, {3, 1}},
    {{0, 0}, {1, 0}, {0, 1}, {1, 1}},
    {{1, 0}, {0, 1}, {1, 1}, {2, 1}},
    {{1, 0}, {2, 0}, {0, 1}, {1, 1}},
    {{0, 0}, {1, 0}, {1, 1}, {2, 1}},
    {{0, 0}, {0, 1}, {1, 1}, {2, 1}},
    {{2, 0}, {0, 1}, {1, 1}, {2, 1}}
};

static void tetris_cells(int piece, int rot, int cells[4][2])
{
    int i;
    int r;
    int size = tetris_size[piece];
    for (i = 0; i < 4; i++) {
        cells[i][0] = tetris_base[piece][i][0];
        cells[i][1] = tetris_base[piece][i][1];
    }
    for (r = 0; r < rot; r++) {
        for (i = 0; i < 4; i++) {
            int x = cells[i][0];
            int y = cells[i][1];
            cells[i][0] = size - 1 - y;
            cells[i][1] = x;
        }
    }
}

static int tetris_collides(const Tetris *t, int piece, int rot, int px, int py)
{
    int cells[4][2];
    int i;
    tetris_cells(piece, rot, cells);
    for (i = 0; i < 4; i++) {
        int x = px + cells[i][0];
        int y = py + cells[i][1];
        if (x < 0 || x >= TETRIS_W || y >= TETRIS_H)
            return 1;
        if (y >= 0 && t->board[y][x] != 0)
            return 1;
    }
    return 0;
}

static int tetris_draw_piece(Tetris *t)
{
    int i;
    if (t->bag_pos >= 7) {
        for (i = 0; i < 7; i++)
            t->bag[i] = i;
        for (i = 6; i > 0; i--) {
            int j = tg_rand(i + 1);
            int tmp = t->bag[i];
            t->bag[i] = t->bag[j];
            t->bag[j] = tmp;
        }
        t->bag_pos = 0;
    }
    return t->bag[t->bag_pos++];
}

static void tetris_spawn(Tetris *t)
{
    t->piece = t->next;
    t->next = tetris_draw_piece(t);
    t->rot = 0;
    t->px = (TETRIS_W - tetris_size[t->piece]) / 2;
    t->py = -1;
    t->lock_since = 0;
    t->lock_resets = 0;
    t->pieces++;
    if (tetris_collides(t, t->piece, t->rot, t->px, t->py))
        t->over = 1;
}

static void tetris_init(Tetris *t)
{
    memset(t->board, 0, sizeof(t->board));
    t->bag_pos = 7;
    t->score = 0;
    t->best = tg_score_get("tetris");
    t->lines = 0;
    t->level = 1;
    t->pieces = 0;
    t->over = 0;
    t->gravity_acc = 0;
    t->last_ms = tg_now_ms();
    t->lock_since = 0;
    t->lock_resets = 0;
    t->soft_until = 0;
    t->next = tetris_draw_piece(t);
    tetris_spawn(t);
}

static int tetris_grounded(const Tetris *t)
{
    return tetris_collides(t, t->piece, t->rot, t->px, t->py + 1);
}

static void tetris_touch_lock(Tetris *t)
{
    if (tetris_grounded(t) && t->lock_resets < 15) {
        t->lock_since = tg_now_ms();
        t->lock_resets++;
    }
}

static int tetris_try_move(Tetris *t, int dx, int dy)
{
    if (tetris_collides(t, t->piece, t->rot, t->px + dx, t->py + dy))
        return 0;
    t->px += dx;
    t->py += dy;
    if (dx != 0)
        tetris_touch_lock(t);
    return 1;
}

static int tetris_try_rotate(Tetris *t, int direction)
{
    static const int kicks[8][2] = {
        {0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}, {-1, -1}, {1, -1}
    };
    int rot = (t->rot + direction + 4) % 4;
    int i;
    if (t->piece == 1)
        return 1;
    for (i = 0; i < 8; i++) {
        int px = t->px + kicks[i][0];
        int py = t->py + kicks[i][1];
        if (!tetris_collides(t, t->piece, rot, px, py)) {
            t->px = px;
            t->py = py;
            t->rot = rot;
            tetris_touch_lock(t);
            return 1;
        }
    }
    return 0;
}

static void tetris_lock(Tetris *t)
{
    static const int points[5] = {0, 100, 300, 500, 800};
    int cells[4][2];
    int i;
    int y;
    int cleared = 0;
    tetris_cells(t->piece, t->rot, cells);
    for (i = 0; i < 4; i++) {
        int x = t->px + cells[i][0];
        int cy = t->py + cells[i][1];
        if (cy < 0) {
            t->over = 1;
            return;
        }
        t->board[cy][x] = t->piece + 1;
    }
    y = TETRIS_H - 1;
    while (y >= 0) {
        int full = 1;
        int x;
        for (x = 0; x < TETRIS_W; x++) {
            if (t->board[y][x] == 0)
                full = 0;
        }
        if (full) {
            int row;
            cleared++;
            for (row = y; row > 0; row--)
                memcpy(t->board[row], t->board[row - 1], sizeof(t->board[row]));
            memset(t->board[0], 0, sizeof(t->board[0]));
        } else {
            y--;
        }
    }
    if (cleared > 0) {
        t->score += points[cleared] * t->level;
        t->lines += cleared;
        t->level = t->lines / 10 + 1;
    }
    tetris_spawn(t);
}

static void tetris_hard_drop(Tetris *t)
{
    int distance = 0;
    while (!tetris_collides(t, t->piece, t->rot, t->px, t->py + 1)) {
        t->py++;
        distance++;
    }
    t->score += distance * 2;
    tetris_lock(t);
}

static void tetris_draw_cell(int x, int y, int cw, int ch, int color)
{
    tg_fill(x, y, cw, ch, ' ', color, color);
    if (cw >= 3)
        tg_put(x, y, '.', TG_BWHITE, color);
}

static void tetris_draw(const Tetris *t)
{
    char right[96];
    int ch = gaa_clamp((tg_height() - 9) / TETRIS_H, 1, 2);
    int cw = ch * 2;
    int well_w = TETRIS_W * cw;
    int well_h = TETRIS_H * ch;
    int ox = (tg_width() - well_w) / 2;
    int oy = gaa_max(2, (tg_height() - well_h) / 2);
    int left_x = ox - 25;
    int right_x = ox + well_w + 5;
    int x;
    int y;
    int cells[4][2];
    int ghost_y;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "Score %d    Level %d    Lines %d",
             t->score, t->level, t->lines);
    tg_header("TETRIS", right);
    tg_footer("Arrows / AD: move   Up / W / X: rotate   Z: rotate back   "
              "Down: soft drop   Space: hard drop   p: pause   q: menu");
    tg_box(ox - 1, oy - 1, well_w + 2, well_h + 2, TG_BBLUE, TG_BLACK, NULL);
    for (y = 0; y < TETRIS_H; y++) {
        for (x = 0; x < TETRIS_W; x++) {
            if (t->board[y][x] != 0) {
                tetris_draw_cell(ox + x * cw, oy + y * ch, cw, ch,
                                 tetris_color[t->board[y][x] - 1]);
            } else if ((x + y) % 2 == 0) {
                tg_fill(ox + x * cw, oy + y * ch, cw, ch, ' ',
                        TG_BLACK, TG_BLACK);
            }
        }
    }
    ghost_y = t->py;
    while (!tetris_collides(t, t->piece, t->rot, t->px, ghost_y + 1))
        ghost_y++;
    tetris_cells(t->piece, t->rot, cells);
    if (ghost_y != t->py) {
        int i;
        for (i = 0; i < 4; i++) {
            int gx = ox + (t->px + cells[i][0]) * cw;
            int gy = oy + (ghost_y + cells[i][1]) * ch;
            if (ghost_y + cells[i][1] >= 0) {
                tg_fill(gx, gy, cw, 1, '.', tetris_color[t->piece], TG_BLACK);
                if (ch > 1)
                    tg_fill(gx, gy + ch - 1, cw, 1, '.',
                            tetris_color[t->piece], TG_BLACK);
            }
        }
    }
    {
        int i;
        for (i = 0; i < 4; i++) {
            int cy = t->py + cells[i][1];
            if (cy >= 0)
                tetris_draw_cell(ox + (t->px + cells[i][0]) * cw,
                                 oy + cy * ch, cw, ch,
                                 tetris_color[t->piece]);
        }
    }
    if (left_x >= 1) {
        tg_box(left_x, oy - 1, 20, 15, TG_CYAN, TG_BLACK, "STATS");
        tg_text(left_x + 2, oy + 1, "SCORE", TG_BBLACK, TG_BLACK);
        tg_textf(left_x + 2, oy + 2, TG_BWHITE, TG_BLACK, "%d", t->score);
        tg_text(left_x + 2, oy + 4, "BEST", TG_BBLACK, TG_BLACK);
        tg_textf(left_x + 2, oy + 5, TG_BYELLOW, TG_BLACK, "%d",
                 gaa_max(t->best, t->score));
        tg_text(left_x + 2, oy + 7, "LEVEL", TG_BBLACK, TG_BLACK);
        tg_textf(left_x + 2, oy + 8, TG_BWHITE, TG_BLACK, "%d", t->level);
        tg_text(left_x + 2, oy + 10, "LINES", TG_BBLACK, TG_BLACK);
        tg_textf(left_x + 2, oy + 11, TG_BWHITE, TG_BLACK, "%d", t->lines);
        tg_text(left_x + 2, oy + 13, "PIECES", TG_BBLACK, TG_BLACK);
        tg_textf(left_x + 11, oy + 13, TG_BWHITE, TG_BLACK, "%d", t->pieces);
    }
    if (right_x + 20 < tg_width()) {
        int next_cells[4][2];
        int i;
        tg_box(right_x, oy - 1, 20, 10, TG_MAGENTA, TG_BLACK, "NEXT");
        tetris_cells(t->next, 0, next_cells);
        for (i = 0; i < 4; i++) {
            int nx = right_x + 2 + next_cells[i][0] * cw;
            int ny = oy + 2 + next_cells[i][1] * ch;
            tetris_draw_cell(nx, ny, cw, ch, tetris_color[t->next]);
        }
        tg_box(right_x, oy + 11, 20, 13, TG_BBLACK, TG_BLACK, "KEYS");
        tg_text(right_x + 2, oy + 13, "Left/Right move", TG_WHITE, TG_BLACK);
        tg_text(right_x + 2, oy + 14, "Up      rotate", TG_WHITE, TG_BLACK);
        tg_text(right_x + 2, oy + 15, "Z    rotate back", TG_WHITE, TG_BLACK);
        tg_text(right_x + 2, oy + 16, "Down    soft drop", TG_WHITE, TG_BLACK);
        tg_text(right_x + 2, oy + 17, "Space   hard drop", TG_WHITE, TG_BLACK);
        tg_text(right_x + 2, oy + 18, "p       pause", TG_WHITE, TG_BLACK);
        tg_text(right_x + 2, oy + 19, "q       menu", TG_WHITE, TG_BLACK);
        tg_text(right_x + 2, oy + 21, "Tetris: 800xlevel", TG_BYELLOW, TG_BLACK);
    }
    tg_present();
}

int game_tetris(void)
{
    Tetris t;
    for (;;) {
        char line1[96];
        char line2[96];
        tetris_init(&t);
        while (!t.over) {
            long deadline;
            long now;
            int interval;
            tetris_draw(&t);
            deadline = tg_now_ms() + 25;
            for (;;) {
                long remaining = deadline - tg_now_ms();
                int key;
                if (remaining <= 0 || t.over)
                    break;
                key = tg_read_key((int)remaining);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("tetris", t.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (gaa_pause("TETRIS")) {
                        tg_score_set("tetris", t.score);
                        return 0;
                    }
                    t.last_ms = tg_now_ms();
                    if (t.lock_since != 0)
                        t.lock_since = t.last_ms;
                    deadline = t.last_ms + 25;
                } else if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
                    tetris_try_move(&t, -1, 0);
                } else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
                    tetris_try_move(&t, 1, 0);
                } else if (key == TG_KEY_UP || key == 'w' || key == 'W' ||
                           key == 'x' || key == 'X') {
                    tetris_try_rotate(&t, 1);
                } else if (key == 'z' || key == 'Z') {
                    tetris_try_rotate(&t, -1);
                } else if (key == TG_KEY_DOWN || key == 's' || key == 'S') {
                    t.soft_until = tg_now_ms() + 160;
                } else if (key == ' ') {
                    tetris_hard_drop(&t);
                }
            }
            if (t.over)
                break;
            now = tg_now_ms();
            interval = gaa_max(50, 820 - (t.level - 1) * 70);
            if (now < t.soft_until)
                interval = 28;
            t.gravity_acc += (int)(now - t.last_ms);
            t.last_ms = now;
            while (t.gravity_acc >= interval) {
                t.gravity_acc -= interval;
                if (tetris_try_move(&t, 0, 1)) {
                    if (now < t.soft_until)
                        t.score += 1;
                    t.lock_since = 0;
                } else {
                    t.gravity_acc = 0;
                    break;
                }
            }
            if (tetris_grounded(&t)) {
                if (t.lock_since == 0)
                    t.lock_since = now;
                else if (now - t.lock_since >= 500)
                    tetris_lock(&t);
            } else {
                t.lock_since = 0;
            }
        }
        tg_score_set("tetris", t.score);
        snprintf(line1, sizeof(line1), "Score %d    Best %d",
                 t.score, gaa_max(t.best, t.score));
        snprintf(line2, sizeof(line2), "Lines %d    Level %d    Pieces %d",
                 t.lines, t.level, t.pieces);
        if (!tg_end_screen("GAME OVER", line1, line2, TG_BMAGENTA))
            return 0;
    }
}

#define BREAKOUT_ROWS 6
#define BREAKOUT_COLS 16
#define BREAKOUT_LEVELS 5

typedef struct {
    int ox;
    int oy;
    int fw;
    int fh;
    int cols;
    int brick_w;
    int brick_x;
    int brick_y;
    int bricks[BREAKOUT_ROWS][BREAKOUT_COLS];
    int bricks_left;
    float paddle_x;
    int paddle_w;
    int paddle_y;
    float ball_x;
    float ball_y;
    float ball_vx;
    float ball_vy;
    float speed;
    int stuck;
    int lives;
    int score;
    int best;
    int level;
    int move_dir;
    int move_ticks;
    int banner_ticks;
    char banner[64];
    int over;
    int won;
} Breakout;

static const int breakout_colors[BREAKOUT_ROWS] = {
    TG_BRED, TG_BYELLOW, TG_BGREEN, TG_BCYAN, TG_BBLUE, TG_BMAGENTA
};

static void breakout_reset_ball(Breakout *b)
{
    b->stuck = 1;
    b->ball_vx = 0.0f;
    b->ball_vy = 0.0f;
    b->ball_x = b->paddle_x + (float)b->paddle_w / 2.0f;
    b->ball_y = (float)(b->paddle_y - 1);
    b->speed = 0.60f + (float)b->level * 0.05f;
}

static void breakout_setup_level(Breakout *b)
{
    int r;
    int c;
    b->bricks_left = 0;
    for (r = 0; r < BREAKOUT_ROWS; r++) {
        for (c = 0; c < BREAKOUT_COLS; c++) {
            int hp = 0;
            if (c < b->cols) {
                if (b->level == 1) {
                    hp = 1;
                } else if (b->level == 2) {
                    hp = r < 2 ? 2 : 1;
                } else if (b->level == 3) {
                    if (r % 2 == 1 && c % 4 == 3)
                        hp = 0;
                    else
                        hp = r < 2 ? 2 : 1;
                } else if (b->level == 4) {
                    int dc = c - (b->cols - 1) / 2;
                    int dr = r - 2;
                    if (dc < 0)
                        dc = -dc;
                    if (dr < 0)
                        dr = -dr;
                    if (dc + dr > 5)
                        hp = 0;
                    else
                        hp = dc + dr <= 1 ? 3 : (r < 2 ? 2 : 1);
                } else {
                    if (r == 0)
                        hp = 3;
                    else if (c == 0 || c == b->cols - 1)
                        hp = 2;
                    else if (r == BREAKOUT_ROWS - 1 && c % 3 == 1)
                        hp = 0;
                    else
                        hp = r < 3 ? 2 : 1;
                }
            }
            b->bricks[r][c] = hp;
            if (hp > 0)
                b->bricks_left++;
        }
    }
    b->paddle_x = (float)(b->ox + (b->fw - b->paddle_w) / 2);
    breakout_reset_ball(b);
}

static void breakout_init(Breakout *b)
{
    b->fw = gaa_min(112, tg_width() - 8);
    b->fw = gaa_max(56, b->fw);
    b->fh = gaa_min(40, tg_height() - 7);
    b->fh = gaa_max(24, b->fh);
    b->ox = (tg_width() - b->fw) / 2;
    b->oy = gaa_max(2, (tg_height() - b->fh) / 2);
    b->cols = b->fw >= 100 ? 12 : gaa_max(8, (b->fw - 6) / 8);
    b->brick_w = (b->fw - 6) / b->cols - 1;
    b->brick_x = b->ox + (b->fw - (b->cols * (b->brick_w + 1) - 1)) / 2;
    b->brick_y = b->oy + 3;
    b->paddle_w = 14;
    b->paddle_y = b->oy + b->fh - 3;
    b->lives = 3;
    b->score = 0;
    b->best = tg_score_get("breakout");
    b->level = 1;
    b->move_dir = 0;
    b->move_ticks = 0;
    b->banner_ticks = 0;
    b->banner[0] = '\0';
    b->over = 0;
    b->won = 0;
    breakout_setup_level(b);
}

static void breakout_draw(const Breakout *b)
{
    char right[112];
    int r;
    int c;
    int i;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right),
             "Score %d    Best %d    Level %d/%d    Lives %d",
             b->score, gaa_max(b->best, b->score), b->level,
             BREAKOUT_LEVELS, b->lives);
    tg_header("BREAKOUT", right);
    tg_footer("Left / Right or A / D: move    Space: launch    "
              "p: pause    q: back to menu");
    tg_box(b->ox, b->oy, b->fw, b->fh, TG_BBLUE, TG_BLACK, NULL);
    gaa_stars(b->ox + 1, b->oy + 1, b->fw - 2, b->fh - 2, 7);
    for (r = 0; r < BREAKOUT_ROWS; r++) {
        for (c = 0; c < b->cols; c++) {
            int hp = b->bricks[r][c];
            int x;
            int y;
            if (hp <= 0)
                continue;
            x = b->brick_x + c * (b->brick_w + 1);
            y = b->brick_y + r * 2;
            tg_fill(x, y, b->brick_w, 2, ' ',
                    breakout_colors[r], breakout_colors[r]);
            if (hp >= 2)
                tg_fill(x + 1, y, b->brick_w - 2, 1, '=',
                        TG_BWHITE, breakout_colors[r]);
            if (hp >= 3)
                tg_fill(x + 1, y + 1, b->brick_w - 2, 1, '#',
                        TG_BLACK, breakout_colors[r]);
        }
    }
    for (i = 0; i < b->lives; i++)
        tg_text(b->ox + 2 + i * 4, b->oy + 1, "<=>", TG_BGREEN, TG_BLACK);
    tg_fill((int)b->paddle_x, b->paddle_y, b->paddle_w, 1, ' ',
            TG_BGREEN, TG_BGREEN);
    tg_fill((int)b->paddle_x + b->paddle_w / 2 - 1, b->paddle_y, 2, 1,
            ' ', TG_BYELLOW, TG_BYELLOW);
    tg_put((int)b->ball_x, (int)b->ball_y, 'O', TG_BYELLOW, TG_BLACK);
    if (b->stuck && b->banner_ticks <= 0)
        tg_center(b->paddle_y - 4, "SPACE TO LAUNCH", TG_BYELLOW, TG_BLACK);
    if (b->banner_ticks > 0)
        gaa_banner(b->banner);
    tg_present();
}

static void breakout_launch(Breakout *b)
{
    if (!b->stuck)
        return;
    b->stuck = 0;
    b->ball_vx = (float)(tg_rand(71) - 35) / 100.0f;
    b->ball_vy = -gaa_sqrtf(b->speed * b->speed - b->ball_vx * b->ball_vx);
}

static void breakout_level_cleared(Breakout *b)
{
    if (b->level >= BREAKOUT_LEVELS) {
        b->over = 1;
        b->won = 1;
        return;
    }
    b->level++;
    b->score += 250;
    breakout_setup_level(b);
    snprintf(b->banner, sizeof(b->banner), "LEVEL %d", b->level);
    b->banner_ticks = 55;
}

static void breakout_update(Breakout *b)
{
    int step;
    if (b->banner_ticks > 0) {
        b->banner_ticks--;
        return;
    }
    if (b->move_ticks > 0) {
        b->paddle_x += (float)b->move_dir * 1.15f;
        b->move_ticks--;
    }
    b->paddle_x = gaa_clampf(b->paddle_x, (float)(b->ox + 1),
                             (float)(b->ox + b->fw - 1 - b->paddle_w));
    if (b->stuck) {
        b->ball_x = b->paddle_x + (float)b->paddle_w / 2.0f;
        b->ball_y = (float)(b->paddle_y - 1);
        return;
    }
    for (step = 0; step < 4 && !b->over; step++) {
        float prev_x = b->ball_x;
        float prev_y = b->ball_y;
        int col;
        int row;
        b->ball_x += b->ball_vx / 4.0f;
        b->ball_y += b->ball_vy / 4.0f;
        if (b->ball_x < (float)(b->ox + 1)) {
            b->ball_x = (float)(b->ox + 1);
            b->ball_vx = gaa_absf(b->ball_vx);
        }
        if (b->ball_x > (float)(b->ox + b->fw - 2)) {
            b->ball_x = (float)(b->ox + b->fw - 2);
            b->ball_vx = -gaa_absf(b->ball_vx);
        }
        if (b->ball_y < (float)(b->oy + 1)) {
            b->ball_y = (float)(b->oy + 1);
            b->ball_vy = gaa_absf(b->ball_vy);
        }
        if (b->ball_vy > 0.0f &&
            b->ball_y >= (float)b->paddle_y - 0.6f &&
            b->ball_y <= (float)b->paddle_y + 0.6f &&
            b->ball_x >= b->paddle_x - 0.5f &&
            b->ball_x <= b->paddle_x + (float)b->paddle_w - 0.5f) {
            float center = b->paddle_x + (float)b->paddle_w / 2.0f;
            float offset = (b->ball_x - center) / ((float)b->paddle_w / 2.0f);
            offset = gaa_clampf(offset, -1.0f, 1.0f);
            if (b->speed < 1.05f)
                b->speed += 0.008f;
            b->ball_vx = offset * b->speed * 0.85f;
            b->ball_vy = -gaa_sqrtf(b->speed * b->speed -
                                    b->ball_vx * b->ball_vx);
            b->ball_y = (float)(b->paddle_y - 1);
        }
        col = (int)((b->ball_x - (float)b->brick_x) /
                    (float)(b->brick_w + 1));
        row = (int)((b->ball_y - (float)b->brick_y) / 2.0f);
        if (col >= 0 && col < b->cols && row >= 0 && row < BREAKOUT_ROWS &&
            b->bricks[row][col] > 0) {
            int bx = b->brick_x + col * (b->brick_w + 1);
            int by = b->brick_y + row * 2;
            if (b->ball_x >= (float)bx &&
                b->ball_x < (float)(bx + b->brick_w) &&
                b->ball_y >= (float)by && b->ball_y < (float)(by + 2)) {
                if (prev_y < (float)by || prev_y >= (float)(by + 2))
                    b->ball_vy = -b->ball_vy;
                else if (prev_x < (float)bx ||
                         prev_x >= (float)(bx + b->brick_w))
                    b->ball_vx = -b->ball_vx;
                else
                    b->ball_vy = -b->ball_vy;
                b->bricks[row][col]--;
                if (b->bricks[row][col] == 0) {
                    b->bricks_left--;
                    b->score += (BREAKOUT_ROWS - row) * 10;
                    if (b->speed < 1.05f)
                        b->speed += 0.004f;
                    if (b->bricks_left <= 0) {
                        breakout_level_cleared(b);
                        return;
                    }
                } else {
                    b->score += 5;
                }
            }
        }
        if (b->ball_y > (float)(b->paddle_y + 2)) {
            b->lives--;
            if (b->lives <= 0) {
                b->over = 1;
                b->won = 0;
            } else {
                breakout_reset_ball(b);
                snprintf(b->banner, sizeof(b->banner),
                         "BALL LOST - %d LEFT", b->lives);
                b->banner_ticks = 45;
            }
            return;
        }
    }
}

int game_breakout(void)
{
    Breakout b;
    for (;;) {
        char line1[96];
        char line2[96];
        breakout_init(&b);
        while (!b.over) {
            long deadline;
            breakout_draw(&b);
            deadline = tg_now_ms() + 25;
            for (;;) {
                long remaining = deadline - tg_now_ms();
                int key;
                if (remaining <= 0)
                    break;
                key = tg_read_key((int)remaining);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("breakout", b.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (gaa_pause("BREAKOUT")) {
                        tg_score_set("breakout", b.score);
                        return 0;
                    }
                    deadline = tg_now_ms() + 25;
                } else if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
                    b.move_dir = -1;
                    b.move_ticks = 5;
                } else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
                    b.move_dir = 1;
                    b.move_ticks = 5;
                } else if (key == ' ' || key == TG_KEY_ENTER ||
                           key == TG_KEY_UP || key == 'w' || key == 'W') {
                    breakout_launch(&b);
                }
            }
            breakout_update(&b);
        }
        tg_score_set("breakout", b.score);
        snprintf(line1, sizeof(line1), "Score %d    Best %d",
                 b.score, gaa_max(b.best, b.score));
        snprintf(line2, sizeof(line2), "Reached level %d of %d",
                 b.level, BREAKOUT_LEVELS);
        if (!tg_end_screen(b.won ? "YOU WIN" : "GAME OVER",
                           line1, line2,
                           b.won ? TG_BGREEN : TG_BRED))
            return 0;
    }
}

#define INVADERS_ROWS 5
#define INVADERS_COLS 11
#define INVADERS_SHIELDS 4
#define INVADERS_SHIELD_W 12
#define INVADERS_SHIELD_H 5

typedef struct {
    int active;
    float x;
    float y;
} InvadersBullet;

typedef struct {
    int ox;
    int oy;
    int fw;
    int fh;
    int cols;
    int fleet_x;
    int fleet_y;
    int fleet_dir;
    int anim;
    int step_acc;
    int alive[INVADERS_ROWS][INVADERS_COLS];
    int alive_count;
    float player_x;
    int player_y;
    int move_dir;
    int move_ticks;
    int lives;
    int score;
    int best;
    int wave;
    int invuln_ticks;
    int shoot_cooldown;
    int fire_timer;
    InvadersBullet player_bullets[3];
    InvadersBullet enemy_bullets[16];
    int shields[INVADERS_SHIELDS][INVADERS_SHIELD_H][INVADERS_SHIELD_W];
    int shield_x[INVADERS_SHIELDS];
    int shield_y;
    int explosion_x;
    int explosion_y;
    int explosion_ticks;
    int ufo_active;
    float ufo_x;
    int ufo_dir;
    int ufo_timer;
    int banner_ticks;
    char banner[64];
    int over;
} Invaders;

static const int invaders_colors[INVADERS_ROWS] = {
    TG_BMAGENTA, TG_BRED, TG_BYELLOW, TG_BGREEN, TG_BCYAN
};
static const int invaders_points[INVADERS_ROWS] = {30, 20, 20, 10, 10};
static const char *invaders_glyphs[INVADERS_ROWS][2] = {
    {" <> ", " >< "},
    {"W**W", "M**M"},
    {"o@@o", "o--o"},
    {"/\\/\\", "\\/\\/"},
    {"<@@>", ">@@<"}
};

static void invaders_setup_wave(Invaders *v)
{
    int r;
    int c;
    int i;
    int fleet_w = (v->cols - 1) * 6 + 4;
    v->fleet_x = v->ox + (v->fw - fleet_w) / 2;
    v->fleet_y = v->oy + 4 + gaa_min(v->wave - 1, 3);
    v->fleet_dir = 1;
    v->anim = 0;
    v->step_acc = 0;
    v->alive_count = 0;
    for (r = 0; r < INVADERS_ROWS; r++) {
        for (c = 0; c < INVADERS_COLS; c++) {
            v->alive[r][c] = c < v->cols ? 1 : 0;
            if (v->alive[r][c])
                v->alive_count++;
        }
    }
    for (i = 0; i < 3; i++)
        v->player_bullets[i].active = 0;
    for (i = 0; i < 16; i++)
        v->enemy_bullets[i].active = 0;
    v->shield_y = v->player_y - 8;
    for (i = 0; i < INVADERS_SHIELDS; i++) {
        int gap = (v->fw - INVADERS_SHIELDS * INVADERS_SHIELD_W) /
                  (INVADERS_SHIELDS + 1);
        v->shield_x[i] = v->ox + gap + i * (INVADERS_SHIELD_W + gap);
        for (r = 0; r < INVADERS_SHIELD_H; r++) {
            for (c = 0; c < INVADERS_SHIELD_W; c++) {
                int solid = 1;
                if (r == 0 && (c < 2 || c > 9))
                    solid = 0;
                if (r >= 3 && c >= 5 && c <= 6)
                    solid = 0;
                if (r == INVADERS_SHIELD_H - 1 && (c == 0 || c == 11))
                    solid = 0;
                v->shields[i][r][c] = solid;
            }
        }
    }
    v->fire_timer = 45;
    v->ufo_active = 0;
    v->ufo_timer = 500 + tg_rand(400);
    v->explosion_ticks = 0;
}

static void invaders_init(Invaders *v)
{
    v->fw = gaa_min(112, tg_width() - 8);
    v->fw = gaa_max(64, v->fw);
    v->fh = gaa_min(40, tg_height() - 7);
    v->fh = gaa_max(26, v->fh);
    v->ox = (tg_width() - v->fw) / 2;
    v->oy = gaa_max(2, (tg_height() - v->fh) / 2);
    v->cols = gaa_clamp((v->fw - 16) / 6, 7, INVADERS_COLS);
    v->player_y = v->oy + v->fh - 3;
    v->player_x = (float)(v->ox + v->fw / 2 - 3);
    v->move_dir = 0;
    v->move_ticks = 0;
    v->lives = 3;
    v->score = 0;
    v->best = tg_score_get("invaders");
    v->wave = 1;
    v->invuln_ticks = 0;
    v->shoot_cooldown = 0;
    v->banner_ticks = 0;
    v->banner[0] = '\0';
    v->over = 0;
    invaders_setup_wave(v);
}

static void invaders_draw(const Invaders *v)
{
    char right[112];
    int r;
    int c;
    int i;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right),
             "Score %d    Best %d    Wave %d    Lives %d",
             v->score, gaa_max(v->best, v->score), v->wave, v->lives);
    tg_header("SPACE INVADERS", right);
    tg_footer("Left / Right or A / D: move    Space: fire    "
              "p: pause    q: back to menu");
    tg_box(v->ox, v->oy, v->fw, v->fh, TG_BBLUE, TG_BLACK, NULL);
    gaa_stars(v->ox + 1, v->oy + 1, v->fw - 2, v->fh - 2, 13);
    if (v->ufo_active)
        tg_text((int)v->ufo_x, v->oy + 2, "<UFO>", TG_BRED, TG_BLACK);
    for (r = 0; r < INVADERS_ROWS; r++) {
        for (c = 0; c < v->cols; c++) {
            if (v->alive[r][c]) {
                tg_text(v->fleet_x + c * 6, v->fleet_y + r * 3,
                        invaders_glyphs[r][v->anim],
                        invaders_colors[r], TG_BLACK);
            }
        }
    }
    for (i = 0; i < INVADERS_SHIELDS; i++) {
        for (r = 0; r < INVADERS_SHIELD_H; r++) {
            for (c = 0; c < INVADERS_SHIELD_W; c++) {
                if (v->shields[i][r][c])
                    tg_put(v->shield_x[i] + c, v->shield_y + r, ' ',
                           TG_BGREEN, TG_BGREEN);
            }
        }
    }
    for (i = 0; i < 3; i++) {
        if (v->player_bullets[i].active)
            tg_put((int)v->player_bullets[i].x,
                   (int)v->player_bullets[i].y, '|', TG_BYELLOW, TG_BLACK);
    }
    for (i = 0; i < 16; i++) {
        if (v->enemy_bullets[i].active)
            tg_put((int)v->enemy_bullets[i].x,
                   (int)v->enemy_bullets[i].y, '!', TG_BRED, TG_BLACK);
    }
    if (v->explosion_ticks > 0)
        tg_text(v->explosion_x - 1, v->explosion_y, "***",
                TG_BYELLOW, TG_BLACK);
    if (v->invuln_ticks <= 0 || (v->invuln_ticks / 4) % 2 == 0) {
        tg_text((int)v->player_x, v->player_y - 1, "   ^   ",
                TG_BCYAN, TG_BLACK);
        tg_text((int)v->player_x, v->player_y, " <=#=> ",
                TG_BCYAN, TG_BLACK);
    }
    for (i = 0; i < v->lives; i++)
        tg_text(v->ox + 2 + i * 5, v->oy + 1, "<#>", TG_BCYAN, TG_BLACK);
    if (v->banner_ticks > 0)
        gaa_banner(v->banner);
    tg_present();
}

static int invaders_shield_hit(Invaders *v, float x, float y)
{
    int i;
    int r;
    int c;
    int px = (int)x;
    int py = (int)y;
    for (i = 0; i < INVADERS_SHIELDS; i++) {
        c = px - v->shield_x[i];
        r = py - v->shield_y;
        if (c >= 0 && c < INVADERS_SHIELD_W &&
            r >= 0 && r < INVADERS_SHIELD_H && v->shields[i][r][c]) {
            int dr;
            int dc;
            for (dr = -1; dr <= 1; dr++) {
                for (dc = -1; dc <= 1; dc++) {
                    int rr = r + dr;
                    int cc = c + dc;
                    if (rr >= 0 && rr < INVADERS_SHIELD_H &&
                        cc >= 0 && cc < INVADERS_SHIELD_W)
                        v->shields[i][rr][cc] = 0;
                }
            }
            return 1;
        }
    }
    return 0;
}

static void invaders_shoot(Invaders *v)
{
    int i;
    int active = 0;
    if (v->shoot_cooldown > 0 || v->banner_ticks > 0)
        return;
    for (i = 0; i < 3; i++) {
        if (v->player_bullets[i].active)
            active++;
    }
    if (active >= 2)
        return;
    for (i = 0; i < 3; i++) {
        if (!v->player_bullets[i].active) {
            v->player_bullets[i].active = 1;
            v->player_bullets[i].x = v->player_x + 3.0f;
            v->player_bullets[i].y = (float)(v->player_y - 2);
            v->shoot_cooldown = 8;
            return;
        }
    }
}

static void invaders_enemy_fire(Invaders *v)
{
    int tries;
    int active = 0;
    int i;
    for (i = 0; i < 16; i++) {
        if (v->enemy_bullets[i].active)
            active++;
    }
    if (active >= gaa_min(3 + v->wave, 8))
        return;
    for (tries = 0; tries < 24; tries++) {
        int col = tg_rand(v->cols);
        int row;
        for (row = INVADERS_ROWS - 1; row >= 0; row--) {
            if (v->alive[row][col]) {
                for (i = 0; i < 16; i++) {
                    if (!v->enemy_bullets[i].active) {
                        v->enemy_bullets[i].active = 1;
                        v->enemy_bullets[i].x =
                            (float)(v->fleet_x + col * 6 + 2);
                        v->enemy_bullets[i].y =
                            (float)(v->fleet_y + row * 3 + 1);
                        return;
                    }
                }
                return;
            }
        }
    }
}

static void invaders_step_fleet(Invaders *v)
{
    int min_col = v->cols;
    int max_col = -1;
    int bottom_row = -1;
    int r;
    int c;
    int next_x;
    for (r = 0; r < INVADERS_ROWS; r++) {
        for (c = 0; c < v->cols; c++) {
            if (v->alive[r][c]) {
                if (c < min_col)
                    min_col = c;
                if (c > max_col)
                    max_col = c;
                if (r > bottom_row)
                    bottom_row = r;
            }
        }
    }
    if (max_col < 0)
        return;
    next_x = v->fleet_x + v->fleet_dir * 2;
    if (next_x + min_col * 6 < v->ox + 2 ||
        next_x + max_col * 6 + 4 > v->ox + v->fw - 2) {
        v->fleet_dir = -v->fleet_dir;
        v->fleet_y += 1;
    } else {
        v->fleet_x = next_x;
    }
    v->anim = 1 - v->anim;
    if (v->fleet_y + bottom_row * 3 >= v->player_y - 1)
        v->over = 1;
}

static void invaders_player_hit(Invaders *v)
{
    int i;
    v->lives--;
    v->explosion_x = (int)v->player_x + 3;
    v->explosion_y = v->player_y - 1;
    v->explosion_ticks = 18;
    for (i = 0; i < 16; i++)
        v->enemy_bullets[i].active = 0;
    if (v->lives <= 0) {
        v->over = 1;
        return;
    }
    v->player_x = (float)(v->ox + v->fw / 2 - 3);
    v->invuln_ticks = 80;
    snprintf(v->banner, sizeof(v->banner), "SHIP LOST - %d LEFT", v->lives);
    v->banner_ticks = 40;
}

static void invaders_update(Invaders *v)
{
    int i;
    int j;
    int total = INVADERS_ROWS * v->cols;
    int base;
    int interval;
    if (v->banner_ticks > 0) {
        v->banner_ticks--;
        if (v->explosion_ticks > 0)
            v->explosion_ticks--;
        return;
    }
    if (v->move_ticks > 0) {
        v->player_x += (float)v->move_dir * 1.1f;
        v->move_ticks--;
    }
    v->player_x = gaa_clampf(v->player_x, (float)(v->ox + 1),
                             (float)(v->ox + v->fw - 8));
    if (v->invuln_ticks > 0)
        v->invuln_ticks--;
    if (v->shoot_cooldown > 0)
        v->shoot_cooldown--;
    if (v->explosion_ticks > 0)
        v->explosion_ticks--;
    base = gaa_max(160, 520 - v->wave * 45);
    interval = 60 + (base - 60) * v->alive_count / total;
    v->step_acc += 30;
    if (v->step_acc >= interval) {
        v->step_acc = 0;
        invaders_step_fleet(v);
        if (v->over)
            return;
    }
    v->fire_timer--;
    if (v->fire_timer <= 0) {
        invaders_enemy_fire(v);
        v->fire_timer = gaa_max(16, 52 - v->wave * 5 -
                                (total - v->alive_count) / 4);
    }
    if (v->ufo_active) {
        v->ufo_x += (float)v->ufo_dir * 0.8f;
        if (v->ufo_x < (float)(v->ox + 1) ||
            v->ufo_x > (float)(v->ox + v->fw - 6)) {
            v->ufo_active = 0;
            v->ufo_timer = 600 + tg_rand(500);
        }
    } else {
        v->ufo_timer--;
        if (v->ufo_timer <= 0) {
            v->ufo_active = 1;
            v->ufo_dir = tg_rand(2) == 0 ? 1 : -1;
            v->ufo_x = v->ufo_dir > 0 ? (float)(v->ox + 1)
                                       : (float)(v->ox + v->fw - 6);
        }
    }
    for (i = 0; i < 3; i++) {
        InvadersBullet *bullet = &v->player_bullets[i];
        int r;
        int c;
        if (!bullet->active)
            continue;
        bullet->y -= 1.15f;
        if (bullet->y < (float)(v->oy + 1)) {
            bullet->active = 0;
            continue;
        }
        if (invaders_shield_hit(v, bullet->x, bullet->y)) {
            bullet->active = 0;
            continue;
        }
        if (v->ufo_active && (int)bullet->y == v->oy + 2 &&
            bullet->x >= v->ufo_x && bullet->x < v->ufo_x + 5.0f) {
            bullet->active = 0;
            v->ufo_active = 0;
            v->ufo_timer = 600 + tg_rand(500);
            v->score += 100;
            v->explosion_x = (int)v->ufo_x + 2;
            v->explosion_y = v->oy + 2;
            v->explosion_ticks = 14;
            continue;
        }
        for (r = 0; r < INVADERS_ROWS && bullet->active; r++) {
            for (c = 0; c < v->cols; c++) {
                int ax = v->fleet_x + c * 6;
                int ay = v->fleet_y + r * 3;
                if (v->alive[r][c] &&
                    bullet->x >= (float)ax && bullet->x < (float)(ax + 4) &&
                    bullet->y >= (float)ay - 0.6f &&
                    bullet->y <= (float)ay + 0.6f) {
                    v->alive[r][c] = 0;
                    v->alive_count--;
                    v->score += invaders_points[r];
                    bullet->active = 0;
                    v->explosion_x = ax + 2;
                    v->explosion_y = ay;
                    v->explosion_ticks = 10;
                    break;
                }
            }
        }
    }
    if (v->alive_count <= 0) {
        v->wave++;
        v->score += 200;
        if (v->wave % 3 == 1 && v->lives < 5)
            v->lives++;
        invaders_setup_wave(v);
        snprintf(v->banner, sizeof(v->banner), "WAVE %d", v->wave);
        v->banner_ticks = 55;
        return;
    }
    for (i = 0; i < 16; i++) {
        InvadersBullet *bullet = &v->enemy_bullets[i];
        if (!bullet->active)
            continue;
        bullet->y += 0.50f + (float)v->wave * 0.03f;
        if (bullet->y > (float)(v->oy + v->fh - 2)) {
            bullet->active = 0;
            continue;
        }
        if (invaders_shield_hit(v, bullet->x, bullet->y)) {
            bullet->active = 0;
            continue;
        }
        for (j = 0; j < 3; j++) {
            if (v->player_bullets[j].active &&
                gaa_absf(v->player_bullets[j].x - bullet->x) < 1.0f &&
                gaa_absf(v->player_bullets[j].y - bullet->y) < 1.2f) {
                v->player_bullets[j].active = 0;
                bullet->active = 0;
                break;
            }
        }
        if (!bullet->active)
            continue;
        if (v->invuln_ticks <= 0 &&
            bullet->x >= v->player_x && bullet->x < v->player_x + 7.0f &&
            bullet->y >= (float)(v->player_y - 1) &&
            bullet->y <= (float)v->player_y) {
            bullet->active = 0;
            invaders_player_hit(v);
            return;
        }
    }
}

int game_invaders(void)
{
    Invaders v;
    for (;;) {
        char line1[96];
        char line2[96];
        invaders_init(&v);
        while (!v.over) {
            long deadline;
            invaders_draw(&v);
            deadline = tg_now_ms() + 30;
            for (;;) {
                long remaining = deadline - tg_now_ms();
                int key;
                if (remaining <= 0)
                    break;
                key = tg_read_key((int)remaining);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("invaders", v.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (gaa_pause("SPACE INVADERS")) {
                        tg_score_set("invaders", v.score);
                        return 0;
                    }
                    deadline = tg_now_ms() + 30;
                } else if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
                    v.move_dir = -1;
                    v.move_ticks = 5;
                } else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
                    v.move_dir = 1;
                    v.move_ticks = 5;
                } else if (key == ' ' || key == TG_KEY_UP ||
                           key == 'w' || key == 'W') {
                    invaders_shoot(&v);
                }
            }
            invaders_update(&v);
        }
        tg_score_set("invaders", v.score);
        snprintf(line1, sizeof(line1), "Score %d    Best %d",
                 v.score, gaa_max(v.best, v.score));
        snprintf(line2, sizeof(line2), "Reached wave %d", v.wave);
        if (!tg_end_screen("GAME OVER", line1, line2, TG_BRED))
            return 0;
    }
}

#define ASTEROIDS_MAX 64
#define ASTEROIDS_BULLETS 12
#define ASTEROIDS_PARTICLES 80

typedef struct {
    int active;
    int size;
    float x;
    float y;
    float vx;
    float vy;
    float angle;
    float spin;
    float shape[8];
} Asteroid;

typedef struct {
    int active;
    float x;
    float y;
    float vx;
    float vy;
    int life;
} AsteroidsBullet;

typedef struct {
    int active;
    float x;
    float y;
    float vx;
    float vy;
    int life;
    int color;
} AsteroidsParticle;

typedef struct {
    int ox;
    int oy;
    int fw;
    int fh;
    float ship_x;
    float ship_y;
    float ship_vx;
    float ship_vy;
    float angle;
    int rotate_dir;
    int rotate_ticks;
    int thrust_ticks;
    int shoot_cooldown;
    int invuln_ticks;
    int lives;
    int score;
    int best;
    int wave;
    int next_extra_life;
    Asteroid rocks[ASTEROIDS_MAX];
    AsteroidsBullet bullets[ASTEROIDS_BULLETS];
    AsteroidsParticle particles[ASTEROIDS_PARTICLES];
    int banner_ticks;
    char banner[64];
    int over;
} Asteroids;

static float asteroids_radius(int size)
{
    if (size >= 3)
        return 3.2f;
    if (size == 2)
        return 2.2f;
    return 1.3f;
}

static void asteroids_spawn_rock(Asteroids *a, int size, float x, float y,
                                 float vx, float vy)
{
    int i;
    int j;
    for (i = 0; i < ASTEROIDS_MAX; i++) {
        if (!a->rocks[i].active) {
            a->rocks[i].active = 1;
            a->rocks[i].size = size;
            a->rocks[i].x = x;
            a->rocks[i].y = y;
            a->rocks[i].vx = vx;
            a->rocks[i].vy = vy;
            a->rocks[i].angle = (float)tg_rand(628) / 100.0f;
            a->rocks[i].spin = (float)(tg_rand(41) - 20) / 1000.0f;
            for (j = 0; j < 8; j++)
                a->rocks[i].shape[j] = 0.72f + (float)tg_rand(38) / 100.0f;
            return;
        }
    }
}

static void asteroids_setup_wave(Asteroids *a)
{
    int i;
    int count = gaa_min(3 + a->wave, 10);
    for (i = 0; i < ASTEROIDS_MAX; i++)
        a->rocks[i].active = 0;
    for (i = 0; i < ASTEROIDS_BULLETS; i++)
        a->bullets[i].active = 0;
    for (i = 0; i < count; i++) {
        float x = 0.0f;
        float y = 0.0f;
        float angle;
        float speed;
        int tries;
        for (tries = 0; tries < 80; tries++) {
            float dx;
            float dy;
            x = (float)(a->ox + 5 + tg_rand(gaa_max(1, a->fw - 10)));
            y = (float)(a->oy + 4 + tg_rand(gaa_max(1, a->fh - 8)));
            dx = x - a->ship_x;
            dy = (y - a->ship_y) * 1.8f;
            if (dx * dx + dy * dy > 28.0f * 28.0f)
                break;
        }
        angle = (float)tg_rand(628) / 100.0f;
        speed = 0.16f + (float)tg_rand(16) / 100.0f +
                (float)a->wave * 0.012f;
        asteroids_spawn_rock(a, 3, x, y,
                             gaa_cos(angle) * speed,
                             gaa_sin(angle) * speed * 0.55f);
    }
}

static void asteroids_reset_ship(Asteroids *a)
{
    a->ship_x = (float)(a->ox + a->fw / 2);
    a->ship_y = (float)(a->oy + a->fh / 2);
    a->ship_vx = 0.0f;
    a->ship_vy = 0.0f;
    a->angle = -1.57079633f;
    a->rotate_dir = 0;
    a->rotate_ticks = 0;
    a->thrust_ticks = 0;
    a->invuln_ticks = 100;
}

static void asteroids_init(Asteroids *a)
{
    int i;
    a->fw = gaa_min(112, tg_width() - 8);
    a->fw = gaa_max(56, a->fw);
    a->fh = gaa_min(40, tg_height() - 7);
    a->fh = gaa_max(24, a->fh);
    a->ox = (tg_width() - a->fw) / 2;
    a->oy = gaa_max(2, (tg_height() - a->fh) / 2);
    a->lives = 3;
    a->score = 0;
    a->best = tg_score_get("asteroids");
    a->wave = 1;
    a->next_extra_life = 10000;
    a->shoot_cooldown = 0;
    a->banner_ticks = 0;
    a->banner[0] = '\0';
    a->over = 0;
    for (i = 0; i < ASTEROIDS_PARTICLES; i++)
        a->particles[i].active = 0;
    asteroids_reset_ship(a);
    a->invuln_ticks = 60;
    asteroids_setup_wave(a);
}

static void asteroids_explode(Asteroids *a, float x, float y,
                              int count, int color)
{
    int made = 0;
    int i;
    for (i = 0; i < ASTEROIDS_PARTICLES && made < count; i++) {
        if (!a->particles[i].active) {
            float angle = (float)tg_rand(628) / 100.0f;
            float speed = 0.12f + (float)tg_rand(45) / 100.0f;
            a->particles[i].active = 1;
            a->particles[i].x = x;
            a->particles[i].y = y;
            a->particles[i].vx = gaa_cos(angle) * speed;
            a->particles[i].vy = gaa_sin(angle) * speed * 0.55f;
            a->particles[i].life = 16 + tg_rand(18);
            a->particles[i].color = color;
            made++;
        }
    }
}

static void asteroids_wrap(const Asteroids *a, float *x, float *y)
{
    float left = (float)(a->ox + 1);
    float right = (float)(a->ox + a->fw - 2);
    float top = (float)(a->oy + 1);
    float bottom = (float)(a->oy + a->fh - 2);
    if (*x < left)
        *x = right;
    else if (*x > right)
        *x = left;
    if (*y < top)
        *y = bottom;
    else if (*y > bottom)
        *y = top;
}

static void asteroids_draw_rock(const Asteroid *rock)
{
    float radius = asteroids_radius(rock->size);
    int color = rock->size >= 3 ? TG_BWHITE :
                (rock->size == 2 ? TG_WHITE : TG_BYELLOW);
    int i;
    float prev_x = 0.0f;
    float prev_y = 0.0f;
    for (i = 0; i <= 8; i++) {
        int vertex = i % 8;
        float angle = rock->angle + (float)vertex * 0.78539816f;
        float px = rock->x + gaa_cos(angle) * radius * rock->shape[vertex];
        float py = rock->y + gaa_sin(angle) * radius * 0.55f *
                   rock->shape[vertex];
        if (i > 0) {
            int steps = 3;
            int step;
            for (step = 0; step <= steps; step++) {
                float t = (float)step / (float)steps;
                int x = (int)(prev_x + (px - prev_x) * t + 0.5f);
                int y = (int)(prev_y + (py - prev_y) * t + 0.5f);
                tg_put(x, y, rock->size == 1 ? 'o' : '#', color, TG_BLACK);
            }
        }
        prev_x = px;
        prev_y = py;
    }
    if (rock->size >= 3)
        tg_put((int)rock->x, (int)rock->y, 'o', TG_BBLACK, TG_BLACK);
}

static void asteroids_draw(const Asteroids *a)
{
    char right[112];
    int i;
    float dir_x;
    float dir_y;
    float perp_x;
    float perp_y;
    char nose;
    float sector;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right),
             "Score %d    Best %d    Wave %d    Lives %d",
             a->score, gaa_max(a->best, a->score), a->wave, a->lives);
    tg_header("ASTEROIDS", right);
    tg_footer("Left / Right: rotate    Up / W: thrust    Down / S: brake    "
              "Space: fire    p: pause    q: menu");
    tg_box(a->ox, a->oy, a->fw, a->fh, TG_BBLUE, TG_BLACK, NULL);
    gaa_stars(a->ox + 1, a->oy + 1, a->fw - 2, a->fh - 2, 29);
    for (i = 0; i < ASTEROIDS_MAX; i++) {
        if (a->rocks[i].active)
            asteroids_draw_rock(&a->rocks[i]);
    }
    for (i = 0; i < ASTEROIDS_PARTICLES; i++) {
        if (a->particles[i].active)
            tg_put((int)a->particles[i].x, (int)a->particles[i].y, '*',
                   a->particles[i].color, TG_BLACK);
    }
    for (i = 0; i < ASTEROIDS_BULLETS; i++) {
        if (a->bullets[i].active)
            tg_put((int)a->bullets[i].x, (int)a->bullets[i].y, '.',
                   TG_BYELLOW, TG_BLACK);
    }
    dir_x = gaa_cos(a->angle);
    dir_y = gaa_sin(a->angle);
    perp_x = -dir_y;
    perp_y = dir_x;
    sector = a->angle;
    while (sector < 0.0f)
        sector += 6.28318531f;
    while (sector >= 6.28318531f)
        sector -= 6.28318531f;
    if (sector < 0.3927f || sector >= 5.8905f)
        nose = '>';
    else if (sector < 1.1781f)
        nose = '\\';
    else if (sector < 1.9635f)
        nose = 'v';
    else if (sector < 2.7489f)
        nose = '/';
    else if (sector < 3.5343f)
        nose = '<';
    else if (sector < 4.3197f)
        nose = '\\';
    else if (sector < 5.1051f)
        nose = '^';
    else
        nose = '/';
    if (a->invuln_ticks <= 0 || (a->invuln_ticks / 5) % 2 == 0) {
        int cx = (int)(a->ship_x + 0.5f);
        int cy = (int)(a->ship_y + 0.5f);
        if (a->thrust_ticks > 0) {
            tg_put(cx - (int)(dir_x * 2.4f + 0.5f),
                   cy - (int)(dir_y * 1.4f + 0.5f),
                   '*', TG_BRED, TG_BLACK);
        }
        tg_put(cx + (int)(perp_x * 2.0f - dir_x * 1.2f + 0.5f),
               cy + (int)(perp_y * 1.1f - dir_y * 0.7f + 0.5f),
               '*', TG_BCYAN, TG_BLACK);
        tg_put(cx - (int)(perp_x * 2.0f + dir_x * 1.2f + 0.5f),
               cy - (int)(perp_y * 1.1f + dir_y * 0.7f + 0.5f),
               '*', TG_BCYAN, TG_BLACK);
        tg_put(cx, cy, '@', TG_BWHITE, TG_BLACK);
        tg_put(cx + (int)(dir_x * 2.4f + 0.5f),
               cy + (int)(dir_y * 1.4f + 0.5f),
               nose, TG_BYELLOW, TG_BLACK);
    }
    for (i = 0; i < a->lives; i++)
        tg_text(a->ox + 2 + i * 4, a->oy + 1, "/^\\", TG_BCYAN, TG_BLACK);
    if (a->banner_ticks > 0)
        gaa_banner(a->banner);
    tg_present();
}

static void asteroids_shoot(Asteroids *a)
{
    int i;
    if (a->shoot_cooldown > 0 || a->banner_ticks > 0)
        return;
    for (i = 0; i < ASTEROIDS_BULLETS; i++) {
        if (!a->bullets[i].active) {
            float dir_x = gaa_cos(a->angle);
            float dir_y = gaa_sin(a->angle);
            a->bullets[i].active = 1;
            a->bullets[i].x = a->ship_x + dir_x * 2.6f;
            a->bullets[i].y = a->ship_y + dir_y * 1.5f;
            a->bullets[i].vx = a->ship_vx + dir_x * 1.7f;
            a->bullets[i].vy = a->ship_vy + dir_y * 0.95f;
            a->bullets[i].life = 42;
            a->shoot_cooldown = 7;
            return;
        }
    }
}

static void asteroids_split(Asteroids *a, int index)
{
    Asteroid rock = a->rocks[index];
    int points = rock.size >= 3 ? 20 : (rock.size == 2 ? 50 : 100);
    a->rocks[index].active = 0;
    a->score += points;
    asteroids_explode(a, rock.x, rock.y, rock.size * 5,
                      rock.size == 1 ? TG_BYELLOW : TG_BWHITE);
    if (rock.size > 1) {
        int i;
        for (i = 0; i < 2; i++) {
            float angle = (float)tg_rand(628) / 100.0f;
            float speed = 0.24f + (float)tg_rand(24) / 100.0f +
                          (float)(3 - rock.size) * 0.08f;
            asteroids_spawn_rock(a, rock.size - 1, rock.x, rock.y,
                                 rock.vx + gaa_cos(angle) * speed,
                                 rock.vy + gaa_sin(angle) * speed * 0.55f);
        }
    }
    if (a->score >= a->next_extra_life) {
        a->lives++;
        a->next_extra_life += 10000;
        snprintf(a->banner, sizeof(a->banner), "EXTRA LIFE");
        a->banner_ticks = 45;
    }
}

static int asteroids_rocks_left(const Asteroids *a)
{
    int i;
    int count = 0;
    for (i = 0; i < ASTEROIDS_MAX; i++) {
        if (a->rocks[i].active)
            count++;
    }
    return count;
}

static void asteroids_ship_hit(Asteroids *a)
{
    a->lives--;
    asteroids_explode(a, a->ship_x, a->ship_y, 34, TG_BRED);
    if (a->lives <= 0) {
        a->over = 1;
        return;
    }
    asteroids_reset_ship(a);
    snprintf(a->banner, sizeof(a->banner), "SHIP LOST - %d LEFT", a->lives);
    a->banner_ticks = 45;
}

static void asteroids_update(Asteroids *a)
{
    int i;
    int j;
    float speed;
    if (a->banner_ticks > 0) {
        a->banner_ticks--;
        for (i = 0; i < ASTEROIDS_PARTICLES; i++) {
            if (a->particles[i].active) {
                a->particles[i].x += a->particles[i].vx;
                a->particles[i].y += a->particles[i].vy;
                if (--a->particles[i].life <= 0)
                    a->particles[i].active = 0;
            }
        }
        return;
    }
    if (a->rotate_ticks > 0) {
        a->angle += (float)a->rotate_dir * 0.085f;
        a->rotate_ticks--;
    }
    if (a->thrust_ticks > 0) {
        a->ship_vx += gaa_cos(a->angle) * 0.040f;
        a->ship_vy += gaa_sin(a->angle) * 0.022f;
        a->thrust_ticks--;
    }
    a->ship_vx *= 0.996f;
    a->ship_vy *= 0.996f;
    speed = gaa_sqrtf(a->ship_vx * a->ship_vx +
                      a->ship_vy * a->ship_vy * 3.24f);
    if (speed > 1.7f) {
        a->ship_vx *= 1.7f / speed;
        a->ship_vy *= 1.7f / speed;
    }
    a->ship_x += a->ship_vx;
    a->ship_y += a->ship_vy;
    asteroids_wrap(a, &a->ship_x, &a->ship_y);
    if (a->invuln_ticks > 0)
        a->invuln_ticks--;
    if (a->shoot_cooldown > 0)
        a->shoot_cooldown--;
    for (i = 0; i < ASTEROIDS_MAX; i++) {
        if (a->rocks[i].active) {
            a->rocks[i].x += a->rocks[i].vx;
            a->rocks[i].y += a->rocks[i].vy;
            a->rocks[i].angle += a->rocks[i].spin;
            asteroids_wrap(a, &a->rocks[i].x, &a->rocks[i].y);
        }
    }
    for (i = 0; i < ASTEROIDS_PARTICLES; i++) {
        if (a->particles[i].active) {
            a->particles[i].x += a->particles[i].vx;
            a->particles[i].y += a->particles[i].vy;
            if (--a->particles[i].life <= 0)
                a->particles[i].active = 0;
        }
    }
    for (i = 0; i < ASTEROIDS_BULLETS; i++) {
        if (!a->bullets[i].active)
            continue;
        a->bullets[i].x += a->bullets[i].vx;
        a->bullets[i].y += a->bullets[i].vy;
        asteroids_wrap(a, &a->bullets[i].x, &a->bullets[i].y);
        if (--a->bullets[i].life <= 0) {
            a->bullets[i].active = 0;
            continue;
        }
        for (j = 0; j < ASTEROIDS_MAX; j++) {
            float dx;
            float dy;
            float radius;
            if (!a->rocks[j].active)
                continue;
            dx = a->bullets[i].x - a->rocks[j].x;
            dy = (a->bullets[i].y - a->rocks[j].y) * 1.8f;
            radius = asteroids_radius(a->rocks[j].size);
            if (dx * dx + dy * dy <= radius * radius) {
                a->bullets[i].active = 0;
                asteroids_split(a, j);
                break;
            }
        }
    }
    if (asteroids_rocks_left(a) <= 0) {
        a->wave++;
        a->score += 250;
        asteroids_setup_wave(a);
        snprintf(a->banner, sizeof(a->banner), "WAVE %d", a->wave);
        a->banner_ticks = 55;
        return;
    }
    if (a->invuln_ticks <= 0) {
        for (i = 0; i < ASTEROIDS_MAX; i++) {
            float dx;
            float dy;
            float radius;
            if (!a->rocks[i].active)
                continue;
            dx = a->ship_x - a->rocks[i].x;
            dy = (a->ship_y - a->rocks[i].y) * 1.8f;
            radius = asteroids_radius(a->rocks[i].size) + 0.9f;
            if (dx * dx + dy * dy <= radius * radius) {
                asteroids_split(a, i);
                asteroids_ship_hit(a);
                return;
            }
        }
    }
}

int game_asteroids(void)
{
    Asteroids a;
    for (;;) {
        char line1[96];
        char line2[96];
        asteroids_init(&a);
        while (!a.over) {
            long deadline;
            asteroids_draw(&a);
            deadline = tg_now_ms() + 30;
            for (;;) {
                long remaining = deadline - tg_now_ms();
                int key;
                if (remaining <= 0)
                    break;
                key = tg_read_key((int)remaining);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("asteroids", a.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (gaa_pause("ASTEROIDS")) {
                        tg_score_set("asteroids", a.score);
                        return 0;
                    }
                    deadline = tg_now_ms() + 30;
                } else if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
                    a.rotate_dir = -1;
                    a.rotate_ticks = 4;
                } else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
                    a.rotate_dir = 1;
                    a.rotate_ticks = 4;
                } else if (key == TG_KEY_UP || key == 'w' || key == 'W') {
                    a.thrust_ticks = 5;
                } else if (key == TG_KEY_DOWN || key == 's' || key == 'S') {
                    a.ship_vx *= 0.55f;
                    a.ship_vy *= 0.55f;
                } else if (key == ' ') {
                    asteroids_shoot(&a);
                }
            }
            asteroids_update(&a);
        }
        tg_score_set("asteroids", a.score);
        snprintf(line1, sizeof(line1), "Score %d    Best %d",
                 a.score, gaa_max(a.best, a.score));
        snprintf(line2, sizeof(line2), "Reached wave %d", a.wave);
        if (!tg_end_screen("GAME OVER", line1, line2, TG_BRED))
            return 0;
    }
}
