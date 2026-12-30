#include <errno.h>
#include <math.h>
#include <string.h>
#include "common.h"

#define WIN_W 800
#define WIN_H 544
#define HUD_H 64
#define TILE 32
#define ROWS 15
#define COLS 96
#define MAX_ENEMIES 24
#define MAX_COINS 128
#define LEVELS 3

#define ST_READY 0
#define ST_PLAY 1
#define ST_PAUSED 2
#define ST_WIN 3
#define ST_OVER 4

struct enemy {
    float x;
    float y;
    float vx;
    float home_x;
    int alive;
    int kind;
};

struct coin {
    int tx;
    int ty;
    int taken;
    int heart;
};

static gui_t *gui;
static int win;
static char grid[ROWS][COLS];
static int level_w;
static int level;
static int state;
static int score;
static int lives;
static int coins_got;
static int coins_total;
static float px;
static float py;
static float pvx;
static float pvy;
static float start_x;
static float start_y;
static float goal_x;
static float goal_y;
static int on_ground;
static int facing;
static float invuln;
static float play_time;
static float level_time;
static float cam_x;
static struct enemy enemies[MAX_ENEMIES];
static int enemy_count;
static struct coin coins[MAX_COINS];
static int coin_count;
static long key_left_until;
static long key_right_until;
static long key_jump_until;
static int jump_queued;

static void set_tile(int tx, int ty, char c) {
    if (tx >= 0 && tx < COLS && ty >= 0 && ty < ROWS) grid[ty][tx] = c;
}

static char tile_at(int tx, int ty) {
    if (tx < 0 || tx >= COLS || ty < 0 || ty >= ROWS) return 0;
    return grid[ty][tx];
}

static int solid_at(int tx, int ty) {
    char c = tile_at(tx, ty);
    return c == '#' || c == '=';
}

static void ground(int x0, int x1, int top) {
    int x;
    int y;
    for (x = x0; x <= x1; x++)
        for (y = top; y < ROWS; y++) set_tile(x, y, '#');
}

static void platform(int x0, int x1, int y) {
    int x;
    for (x = x0; x <= x1; x++) set_tile(x, y, '=');
}

static void block(int x, int y) { set_tile(x, y, '#'); }

static void spikes(int x0, int x1, int y) {
    int x;
    for (x = x0; x <= x1; x++) set_tile(x, y, '^');
}

static void add_coin(int tx, int ty, int heart) {
    if (coin_count >= MAX_COINS) return;
    coins[coin_count].tx = tx;
    coins[coin_count].ty = ty;
    coins[coin_count].taken = 0;
    coins[coin_count].heart = heart;
    coin_count++;
    if (!heart) coins_total++;
}

static void coin_row(int x0, int x1, int y) {
    int x;
    for (x = x0; x <= x1; x++) add_coin(x, y, 0);
}

static void coin_arc(int x0, int y) {
    add_coin(x0, y, 0);
    add_coin(x0 + 1, y - 1, 0);
    add_coin(x0 + 2, y - 1, 0);
    add_coin(x0 + 3, y, 0);
}

static void add_enemy(int tx, int ty, int kind) {
    if (enemy_count >= MAX_ENEMIES) return;
    enemies[enemy_count].x = (float)(tx * TILE + 4);
    enemies[enemy_count].y = (float)(ty * TILE + 8);
    enemies[enemy_count].vx = kind == 1 ? -68.0f : -42.0f;
    enemies[enemy_count].home_x = enemies[enemy_count].x;
    enemies[enemy_count].alive = 1;
    enemies[enemy_count].kind = kind;
    enemy_count++;
}

static void build_level(int which) {
    memset(grid, 0, sizeof(grid));
    enemy_count = 0;
    coin_count = 0;
    coins_total = 0;
    coins_got = 0;
    level_time = 0.0f;
    if (which == 0) {
        level_w = 64;
        ground(0, 18, 13);
        ground(22, 40, 13);
        ground(44, 63, 13);
        spikes(30, 31, 12);
        platform(8, 11, 10);
        platform(13, 15, 8);
        platform(25, 28, 10);
        platform(34, 37, 10);
        platform(46, 49, 10);
        platform(52, 55, 8);
        block(58, 12);
        block(59, 12);
        block(59, 11);
        coin_row(4, 7, 11);
        coin_row(8, 11, 9);
        coin_arc(19, 11);
        coin_row(25, 28, 9);
        coin_row(34, 37, 9);
        coin_arc(40, 11);
        coin_row(52, 55, 7);
        add_coin(59, 9, 1);
        add_enemy(15, 12, 0);
        add_enemy(36, 12, 0);
        add_enemy(50, 12, 0);
        start_x = 2.0f * TILE;
        start_y = 12.0f * TILE;
        goal_x = 61.0f * TILE;
        goal_y = 12.0f * TILE;
    } else if (which == 1) {
        level_w = 72;
        ground(0, 14, 13);
        ground(18, 32, 13);
        ground(36, 50, 13);
        ground(54, 71, 13);
        spikes(24, 26, 12);
        spikes(43, 44, 12);
        spikes(62, 64, 12);
        platform(6, 9, 10);
        platform(11, 13, 8);
        platform(20, 23, 10);
        platform(28, 31, 9);
        platform(38, 41, 10);
        platform(46, 49, 8);
        platform(56, 59, 10);
        platform(65, 68, 9);
        block(33, 12);
        block(34, 11);
        block(51, 12);
        block(52, 11);
        coin_row(6, 9, 9);
        coin_arc(14, 11);
        coin_row(20, 23, 9);
        coin_row(28, 31, 8);
        coin_arc(32, 10);
        coin_row(46, 49, 7);
        coin_arc(50, 10);
        coin_row(65, 68, 8);
        add_coin(13, 6, 1);
        add_enemy(10, 12, 0);
        add_enemy(29, 12, 1);
        add_enemy(40, 12, 0);
        add_enemy(58, 12, 1);
        add_enemy(67, 12, 0);
        start_x = 2.0f * TILE;
        start_y = 12.0f * TILE;
        goal_x = 69.0f * TILE;
        goal_y = 12.0f * TILE;
    } else {
        level_w = 80;
        ground(0, 12, 13);
        ground(16, 28, 13);
        ground(32, 44, 13);
        ground(48, 60, 13);
        ground(64, 79, 13);
        spikes(20, 22, 12);
        spikes(36, 38, 12);
        spikes(52, 54, 12);
        spikes(70, 71, 12);
        platform(5, 8, 10);
        platform(17, 19, 9);
        platform(24, 27, 10);
        platform(33, 35, 9);
        platform(40, 43, 10);
        platform(49, 51, 9);
        platform(56, 59, 10);
        platform(65, 68, 9);
        platform(72, 75, 10);
        block(29, 12);
        block(30, 11);
        block(45, 12);
        block(46, 11);
        block(61, 12);
        block(62, 11);
        coin_row(5, 8, 9);
        coin_arc(12, 11);
        coin_row(17, 19, 8);
        coin_arc(28, 10);
        coin_row(33, 35, 8);
        coin_arc(44, 10);
        coin_row(49, 51, 8);
        coin_arc(60, 10);
        coin_row(72, 75, 9);
        add_coin(27, 8, 1);
        add_coin(59, 8, 1);
        add_enemy(9, 12, 1);
        add_enemy(25, 12, 0);
        add_enemy(41, 12, 1);
        add_enemy(57, 12, 0);
        add_enemy(67, 12, 1);
        add_enemy(75, 12, 0);
        start_x = 2.0f * TILE;
        start_y = 12.0f * TILE;
        goal_x = 77.0f * TILE;
        goal_y = 12.0f * TILE;
    }
    px = start_x;
    py = start_y;
    pvx = 0.0f;
    pvy = 0.0f;
    facing = 1;
    invuln = 0.0f;
    on_ground = 0;
    cam_x = 0.0f;
}

static void reset_game(void) {
    level = 0;
    score = 0;
    lives = 3;
    play_time = 0.0f;
    build_level(0);
    state = ST_READY;
}

static int rect_hits_solid(float x, float y, float w, float h,
                           float prev_bottom) {
    int tx0 = (int)floorf(x / TILE);
    int tx1 = (int)floorf((x + w - 0.01f) / TILE);
    int ty0 = (int)floorf(y / TILE);
    int ty1 = (int)floorf((y + h - 0.01f) / TILE);
    int tx;
    int ty;
    for (ty = ty0; ty <= ty1; ty++) {
        for (tx = tx0; tx <= tx1; tx++) {
            char c = tile_at(tx, ty);
            if (c == '#') return 1;
            if (c == '=' && prev_bottom > 0.0f &&
                prev_bottom <= (float)(ty * TILE) + 10.0f)
                return 1;
        }
    }
    return 0;
}

static void hurt(int respawn) {
    if (invuln > 0.0f && !respawn) return;
    lives--;
    jg_beep("jap-platformer", 160.0, 120);
    if (lives <= 0) {
        state = ST_OVER;
        return;
    }
    if (respawn) {
        px = start_x;
        py = start_y;
        pvx = 0.0f;
        pvy = 0.0f;
    } else {
        pvy = -320.0f;
        pvx = facing > 0 ? -140.0f : 140.0f;
    }
    invuln = 1.6f;
}

static void finish_level(void) {
    int bonus = 500;
    if (level_time < 60.0f) bonus += (int)(60.0f - level_time) * 5;
    score += bonus;
    jg_beep("jap-platformer", 880.0, 120);
    level++;
    if (level >= LEVELS) {
        state = ST_WIN;
        return;
    }
    build_level(level);
}

static void update(float dt, int move, int jump) {
    int i;
    if (state != ST_PLAY) return;
    play_time += dt;
    level_time += dt;
    if (invuln > 0.0f) invuln -= dt;
    if (move != 0) {
        facing = move;
        pvx += (float)move * 1800.0f * dt;
    } else if (on_ground) {
        pvx -= pvx * 12.0f * dt;
        if (fabsf(pvx) < 4.0f) pvx = 0.0f;
    }
    pvx = jg_clampf(pvx, -235.0f, 235.0f);
    if (jump && on_ground) {
        pvy = -565.0f;
        on_ground = 0;
        jg_beep("jap-platformer", 520.0, 60);
    }
    pvy += 1500.0f * dt;
    if (pvy > 720.0f) pvy = 720.0f;
    px += pvx * dt;
    if (rect_hits_solid(px, py, 24.0f, 28.0f, 0.0f)) {
        if (pvx > 0.0f)
            px = floorf((px + 24.0f) / TILE) * TILE - 24.01f;
        else if (pvx < 0.0f)
            px = (floorf(px / TILE) + 1.0f) * TILE + 0.01f;
        pvx = 0.0f;
    }
    if (px < 0.0f) px = 0.0f;
    if (px > (float)(level_w * TILE - 24)) px = (float)(level_w * TILE - 24);
    {
        float prev_bottom = py + 28.0f;
        py += pvy * dt;
        on_ground = 0;
        if (rect_hits_solid(px, py, 24.0f, 28.0f,
                            pvy >= 0.0f ? prev_bottom : 0.0f)) {
            if (pvy > 0.0f) {
                py = floorf((py + 28.0f) / TILE) * TILE - 28.01f;
                on_ground = 1;
            } else if (pvy < 0.0f) {
                py = (floorf(py / TILE) + 1.0f) * TILE + 0.01f;
            }
            pvy = 0.0f;
        }
    }
    if (py > (float)(ROWS * TILE + 40)) {
        hurt(1);
        return;
    }
    {
        int tx = (int)((px + 12.0f) / TILE);
        int ty = (int)((py + 14.0f) / TILE);
        if (tile_at(tx, ty) == '^' && invuln <= 0.0f) hurt(0);
    }
    for (i = 0; i < coin_count; i++) {
        float cx;
        float cy;
        if (coins[i].taken) continue;
        cx = (float)(coins[i].tx * TILE + 16);
        cy = (float)(coins[i].ty * TILE + 16);
        if (fabsf(px + 12.0f - cx) < 24.0f &&
            fabsf(py + 14.0f - cy) < 26.0f) {
            coins[i].taken = 1;
            if (coins[i].heart) {
                if (lives < 5) lives++;
                score += 100;
                jg_beep("jap-platformer", 990.0, 90);
            } else {
                coins_got++;
                score += 50;
                jg_beep("jap-platformer", 1320.0, 50);
            }
        }
    }
    for (i = 0; i < enemy_count; i++) {
        struct enemy *e = &enemies[i];
        float ahead_x;
        int foot_tx;
        int foot_ty;
        if (!e->alive) continue;
        e->x += e->vx * dt;
        ahead_x = e->vx < 0.0f ? e->x - 2.0f : e->x + 26.0f;
        foot_tx = (int)(ahead_x / TILE);
        foot_ty = (int)((e->y + 26.0f) / TILE);
        if (solid_at(foot_tx, (int)(e->y / TILE)) ||
            !solid_at(foot_tx, foot_ty) ||
            e->x < e->home_x - 96.0f || e->x > e->home_x + 96.0f) {
            e->vx = -e->vx;
            e->x += e->vx * dt * 2.0f;
        }
        if (px + 22.0f > e->x && px + 2.0f < e->x + 24.0f &&
            py + 28.0f > e->y && py < e->y + 24.0f) {
            if (pvy > 60.0f && py + 28.0f - e->y < 16.0f) {
                e->alive = 0;
                pvy = -380.0f;
                score += 100;
                jg_beep("jap-platformer", 740.0, 70);
            } else {
                hurt(0);
                if (state != ST_PLAY) return;
            }
        }
    }
    if (px + 24.0f > goal_x && px < goal_x + 20.0f &&
        py + 28.0f > goal_y - 64.0f) {
        finish_level();
        return;
    }
    cam_x = jg_clampf(px + 12.0f - WIN_W / 2.0f, 0.0f,
                      (float)(level_w * TILE - WIN_W));
    if (cam_x < 0.0f) cam_x = 0.0f;
}

static int solid_px(float x, float y) {
    return solid_at((int)(x / TILE), (int)(y / TILE));
}

static int ai_jump(void) {
    int i;
    if (!on_ground) return 0;
    if (solid_px(px + 30.0f, py + 14.0f)) return 1;
    if (tile_at((int)((px + 34.0f) / TILE), (int)((py + 10.0f) / TILE)) ==
            '^' ||
        tile_at((int)((px + 58.0f) / TILE), (int)((py + 10.0f) / TILE)) ==
            '^')
        return 1;
    if (!solid_px(px + 34.0f, py + 36.0f) &&
        !solid_px(px + 34.0f, py + 68.0f) &&
        !solid_px(px + 58.0f, py + 36.0f) &&
        !solid_px(px + 58.0f, py + 68.0f))
        return 1;
    for (i = 0; i < enemy_count; i++) {
        if (!enemies[i].alive) continue;
        if (enemies[i].x > px && enemies[i].x - px < 74.0f &&
            fabsf(enemies[i].y - py) < 30.0f)
            return 1;
    }
    return 0;
}

static void draw(void) {
    char line[128];
    int tx;
    int ty;
    int i;
    int first = (int)(cam_x / TILE);
    gui_clear(gui, win, GUI_RGB(92, 168, 232));
    gui_fill_rect(gui, win, 0, HUD_H, WIN_W, 120, GUI_RGB(120, 190, 240));
    gui_circle(gui, win, 690, HUD_H + 56, 30, 1, GUI_RGB(255, 224, 102));
    for (i = 0; i < 6; i++) {
        int hx = (int)((float)(i * 260) - cam_x * 0.3f) % 1040;
        if (hx < -160) hx += 1040;
        gui_circle(gui, win, hx, HUD_H + 430, 130, 1, GUI_RGB(74, 160, 92));
    }
    for (ty = 0; ty < ROWS; ty++) {
        for (tx = first; tx < first + 27 && tx < level_w; tx++) {
            char c = tile_at(tx, ty);
            int x = tx * TILE - (int)cam_x;
            int y = HUD_H + ty * TILE;
            if (c == '#') {
                gui_fill_rect(gui, win, x, y, TILE, TILE,
                              GUI_RGB(124, 82, 48));
                if (!solid_at(tx, ty - 1))
                    gui_fill_rect(gui, win, x, y, TILE, 9,
                                  GUI_RGB(58, 168, 74));
            } else if (c == '=') {
                gui_round_rect(gui, win, x, y + 4, TILE, 12, 4,
                               GUI_RGB(160, 104, 58), GUI_RGB(110, 70, 38));
            } else if (c == '^') {
                gui_line(gui, win, x + 2, y + 30, x + 9, y + 8,
                         GUI_RGB(210, 216, 226));
                gui_line(gui, win, x + 9, y + 8, x + 16, y + 30,
                         GUI_RGB(210, 216, 226));
                gui_line(gui, win, x + 16, y + 30, x + 23, y + 8,
                         GUI_RGB(210, 216, 226));
                gui_line(gui, win, x + 23, y + 8, x + 30, y + 30,
                         GUI_RGB(210, 216, 226));
            }
        }
    }
    for (i = 0; i < coin_count; i++) {
        int x;
        int y;
        if (coins[i].taken) continue;
        x = coins[i].tx * TILE + 16 - (int)cam_x;
        y = HUD_H + coins[i].ty * TILE + 16;
        if (x < -20 || x > WIN_W + 20) continue;
        if (coins[i].heart) {
            gui_circle(gui, win, x - 6, y - 3, 7, 1, GUI_RGB(239, 68, 68));
            gui_circle(gui, win, x + 6, y - 3, 7, 1, GUI_RGB(239, 68, 68));
            gui_circle(gui, win, x, y + 5, 8, 1, GUI_RGB(239, 68, 68));
        } else {
            gui_circle(gui, win, x, y, 9, 1, GUI_RGB(250, 204, 21));
            gui_circle(gui, win, x, y, 5, 1, GUI_RGB(253, 224, 71));
        }
    }
    {
        int gx = (int)goal_x - (int)cam_x;
        int gy = HUD_H + (int)goal_y;
        gui_fill_rect(gui, win, gx, gy - 76, 5, 108, GUI_RGB(226, 232, 240));
        gui_fill_rect(gui, win, gx + 5, gy - 76, 34, 22,
                      GUI_RGB(34, 197, 94));
        gui_text(gui, win, gx + 12, gy - 72, 1, GUI_WHITE, "GO");
    }
    for (i = 0; i < enemy_count; i++) {
        int x;
        int y;
        if (!enemies[i].alive) continue;
        x = (int)enemies[i].x - (int)cam_x;
        y = HUD_H + (int)enemies[i].y;
        gui_round_rect(gui, win, x, y, 24, 24, 8,
                       enemies[i].kind ? GUI_RGB(168, 85, 247)
                                       : GUI_RGB(220, 70, 70),
                       GUI_TRANSPARENT);
        gui_circle(gui, win, x + 8, y + 10, 3, 1, GUI_WHITE);
        gui_circle(gui, win, x + 16, y + 10, 3, 1, GUI_WHITE);
        gui_circle(gui, win, x + 8, y + 10, 1, 1, GUI_BLACK);
        gui_circle(gui, win, x + 16, y + 10, 1, 1, GUI_BLACK);
    }
    if (!(invuln > 0.0f && ((int)(play_time * 10.0f) & 1))) {
        int x = (int)px - (int)cam_x;
        int y = HUD_H + (int)py;
        gui_round_rect(gui, win, x, y, 24, 28, 7, GUI_RGB(37, 99, 235),
                       GUI_TRANSPARENT);
        gui_circle(gui, win, x + 12, y + 8, 8, 1, GUI_RGB(253, 224, 171));
        gui_circle(gui, win, x + 12 + facing * 3, y + 8, 2, 1, GUI_BLACK);
        gui_fill_rect(gui, win, x + 2, y + 24, 8, 4, GUI_RGB(30, 41, 59));
        gui_fill_rect(gui, win, x + 14, y + 24, 8, 4, GUI_RGB(30, 41, 59));
    }
    gui_fill_rect(gui, win, 0, 0, WIN_W, HUD_H, GUI_RGB(15, 23, 42));
    gui_text(gui, win, 16, 8, 2, GUI_WHITE, "Jap Jump");
    snprintf(line, sizeof(line), "Level %d/%d   Score %d   Coins %d/%d",
             level + 1 > LEVELS ? LEVELS : level + 1, LEVELS, score,
             coins_got, coins_total);
    gui_text(gui, win, 16, 40, 1, GUI_RGB(203, 213, 225), line);
    snprintf(line, sizeof(line), "Time %d:%02d", (int)play_time / 60,
             (int)play_time % 60);
    gui_text(gui, win, 430, 40, 1, GUI_RGB(203, 213, 225), line);
    for (i = 0; i < lives && i < 5; i++) {
        gui_circle(gui, win, 560 + i * 26, 22, 8, 1, GUI_RGB(239, 68, 68));
    }
    gui_round_rect(gui, win, WIN_W - 196, 12, 88, 36, 8,
                   GUI_RGB(38, 48, 68), GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, WIN_W - 152, 22, 1, GUI_WHITE,
                   state == ST_PAUSED ? "Resume" : "Pause");
    gui_round_rect(gui, win, WIN_W - 100, 12, 88, 36, 8,
                   GUI_RGB(38, 48, 68), GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, WIN_W - 56, 22, 1, GUI_WHITE, "Restart");
    if (state == ST_READY)
        jg_overlay(gui, win, WIN_W, WIN_H, "Jap Jump",
                   "Reach the flag in all 3 levels. Stomp enemies, grab coins.",
                   "Arrows/AD move, Space/W jump, P pause, R restart");
    else if (state == ST_PAUSED)
        jg_overlay(gui, win, WIN_W, WIN_H, "Paused", "Take a breath",
                   "P or Space to continue");
    else if (state == ST_WIN) {
        snprintf(line, sizeof(line), "Final score %d in %d:%02d", score,
                 (int)play_time / 60, (int)play_time % 60);
        jg_overlay(gui, win, WIN_W, WIN_H, "You Win!", line,
                   "Enter or R to play again, Esc to close");
    } else if (state == ST_OVER) {
        snprintf(line, sizeof(line), "Score %d on level %d", score,
                 level + 1);
        jg_overlay(gui, win, WIN_W, WIN_H, "Game Over", line,
                   "Enter or R to try again, Esc to close");
    }
    gui_present(gui, win);
}

static void toggle_pause(void) {
    if (state == ST_READY || state == ST_PAUSED) state = ST_PLAY;
    else if (state == ST_PLAY) state = ST_PAUSED;
    else {
        reset_game();
        state = ST_PLAY;
    }
}

static int handle_key(int key) {
    long now = jg_now_ms();
    if (key == GUI_KEY_ESCAPE) return 1;
    if (key == GUI_KEY_LEFT || key == 'a' || key == 'A')
        key_left_until = now + 350;
    else if (key == GUI_KEY_RIGHT || key == 'd' || key == 'D')
        key_right_until = now + 350;
    else if (key == GUI_KEY_UP || key == 'w' || key == 'W' ||
             key == 'k' || key == 'K') {
        key_jump_until = now + 200;
        jump_queued = 1;
        if (state == ST_READY) state = ST_PLAY;
    } else if (key == ' ') {
        if (state == ST_PLAY) {
            key_jump_until = now + 200;
            jump_queued = 1;
        } else {
            toggle_pause();
        }
    } else if (key == 'p' || key == 'P') {
        toggle_pause();
    } else if (key == 'r' || key == 'R') {
        reset_game();
        state = ST_PLAY;
    } else if (key == GUI_KEY_ENTER) {
        if (state != ST_PLAY) toggle_pause();
    }
    return 0;
}

static int run_selftest(void) {
    int frames = 0;
    float stuck_x = 0.0f;
    int stuck_frames = 0;
    jg_audio_muted = 1;
    reset_game();
    state = ST_PLAY;
    while (state == ST_PLAY && frames < 60 * 300) {
        int jump = ai_jump();
        if (px - stuck_x < 2.0f && on_ground) {
            stuck_frames++;
            if (stuck_frames > 25) {
                jump = 1;
                stuck_frames = 0;
            }
        } else {
            stuck_frames = 0;
        }
        stuck_x = px;
        update(1.0f / 60.0f, 1, jump);
        frames++;
    }
    printf("jap-platformer: selftest result=%s level=%d score=%d lives=%d "
           "frames=%d\n",
           state == ST_WIN ? "win" : state == ST_OVER ? "lose" : "timeout",
           level + 1 > LEVELS ? LEVELS : level + 1, score, lives, frames);
    return state == ST_WIN ? 0 : 1;
}

int main(int argc, char **argv) {
    struct jg_options opt;
    long last;
    int rendered = 0;
    if (jg_parse_options(argc, argv, &opt) < 0) {
        fprintf(stderr, "usage: jap-platformer [--selftest] [--frames N] "
                        "[--mute]\n");
        return 1;
    }
    if (opt.help) {
        printf("usage: jap-platformer [--selftest] [--frames N] [--mute]\n");
        printf("Arrows/AD move, Space/W/Up jump, P pause, R restart, "
               "Esc close\n");
        return 0;
    }
    jg_rng_seed();
    if (opt.selftest) return run_selftest();
    gui = gui_connect("jap-platformer");
    if (!gui) {
        fprintf(stderr, "jap-platformer: start the window manager first "
                        "(ui)\n");
        return 1;
    }
    win = gui_create_window(gui, "Jap Jump", WIN_W, WIN_H,
                            JG_ICON_DIR "/jap-platformer.png");
    if (win < 0) {
        fprintf(stderr, "jap-platformer: cannot create window: %s\n",
                strerror(errno));
        gui_disconnect(gui);
        return 1;
    }
    reset_game();
    if (opt.frames > 0) state = ST_PLAY;
    draw();
    last = jg_now_ms();
    for (;;) {
        struct gui_event event;
        int result = gui_poll_event(gui, &event, 16);
        int drained;
        long now;
        float dt;
        int move = 0;
        int jump = 0;
        if (result < 0) break;
        for (drained = 0; result == 1 && drained < 64; drained++) {
            if (event.type == GUI_EV_CLOSE) {
                gui_destroy_window(gui, win);
                gui_disconnect(gui);
                jg_audio_shutdown();
                return 0;
            }
            if (event.type == GUI_EV_KEY && handle_key(event.key)) {
                gui_destroy_window(gui, win);
                gui_disconnect(gui);
                jg_audio_shutdown();
                return 0;
            }
            if (event.type == GUI_EV_MOUSE &&
                event.kind == GUI_MOUSE_DOWN &&
                (event.buttons & GUI_MOUSE_LEFT)) {
                if (event.x >= WIN_W - 196 && event.x < WIN_W - 108 &&
                    event.y >= 12 && event.y < 48)
                    toggle_pause();
                else if (event.x >= WIN_W - 100 && event.x < WIN_W - 12 &&
                         event.y >= 12 && event.y < 48) {
                    reset_game();
                    state = ST_PLAY;
                }
            }
            if (event.type == GUI_EV_FOCUS && event.kind == 0 &&
                state == ST_PLAY)
                state = ST_PAUSED;
            result = gui_poll_event(gui, &event, 0);
        }
        now = jg_now_ms();
        dt = (float)(now - last) / 1000.0f;
        last = now;
        if (dt > 0.05f) dt = 0.05f;
        if (opt.frames > 0) {
            move = 1;
            jump = ai_jump();
            update(1.0f / 60.0f, move, jump);
        } else {
            if (now < key_left_until) move -= 1;
            if (now < key_right_until) move += 1;
            if (jump_queued && now < key_jump_until) jump = 1;
            jump_queued = 0;
            if (state == ST_PLAY && move != 0 && state == ST_READY)
                state = ST_PLAY;
            update(dt, move, jump);
        }
        draw();
        rendered++;
        if (opt.frames > 0 && rendered >= opt.frames) {
            printf("jap-platformer: frames=%d state=%d level=%d score=%d "
                   "lives=%d\n",
                   rendered, state, level + 1, score, lives);
            break;
        }
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    jg_audio_shutdown();
    return 0;
}
