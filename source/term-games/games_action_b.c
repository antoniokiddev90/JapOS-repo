#include "tg.h"
#include <stdio.h>
#include <string.h>

static int frog_abs(int value)
{
    return value < 0 ? -value : value;
}

static int frog_mod(int value, int range)
{
    int result = value % range;
    return result < 0 ? result + range : result;
}

static int frog_floor_div(int value, int range)
{
    int result = value / range;
    if ((value % range != 0) && ((value < 0) != (range < 0)))
        result--;
    return result;
}

static int frog_pause(void)
{
    int width = 34;
    int height = 7;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BYELLOW, TG_BLACK, NULL);
    tg_center(y + 2, "PAUSED", TG_BYELLOW, TG_BLACK);
    tg_center(y + 4, "p: resume    q: quit", TG_WHITE, TG_BLACK);
    tg_present();
    for (;;) {
        int key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == 'p' || key == 'P' || key == TG_KEY_ENTER || key == ' ')
            return 1;
    }
}

static int frog_wait(int ms)
{
    long deadline = tg_now_ms() + ms;
    for (;;) {
        long left = deadline - tg_now_ms();
        int key;
        if (left <= 0)
            return 1;
        key = tg_read_key((int)left);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_NONE)
            return 1;
    }
}

#define FROG_LANES 13

typedef struct {
    int dir;
    int length;
    int gap;
    int speed;
    int color;
    int kind;
} FrogLane;

static const FrogLane frog_lanes[FROG_LANES] = {
    {0, 0, 0, 0, TG_GREEN, 0},
    {1, 14, 10, 5200, TG_YELLOW, 3},
    {-1, 9, 9, 4300, TG_BGREEN, 4},
    {1, 18, 12, 3600, TG_YELLOW, 3},
    {-1, 11, 8, 6300, TG_YELLOW, 3},
    {1, 12, 11, 4900, TG_BGREEN, 4},
    {0, 0, 0, 0, TG_GREEN, 0},
    {-1, 5, 13, 7100, TG_BRED, 1},
    {1, 9, 16, 5300, TG_BYELLOW, 2},
    {-1, 4, 10, 9900, TG_BMAGENTA, 1},
    {1, 8, 14, 6500, TG_BCYAN, 2},
    {-1, 5, 12, 8300, TG_BWHITE, 1},
    {0, 0, 0, 0, TG_GREEN, 0}
};

typedef struct {
    int field_x;
    int field_y;
    int field_w;
    int lane_h;
    int home_h;
    int frog_x;
    int lane;
    int lives;
    int score;
    int level;
    int homes[5];
    int offsets[FROG_LANES];
    int time_left;
    int highest;
    int elapsed;
    int hop_cooldown;
} FrogState;

static int frog_lane_y(const FrogState *state, int lane)
{
    if (lane == 0)
        return state->field_y;
    return state->field_y + state->home_h + (lane - 1) * state->lane_h;
}

static int frog_lane_speed(const FrogState *state, int lane)
{
    int factor = 100 + (state->level - 1) * 16;
    if (factor > 220)
        factor = 220;
    return frog_lanes[lane].speed * factor / 100;
}

static int frog_slot_center(const FrogState *state, int slot)
{
    return (slot * 2 + 1) * state->field_w / 10;
}

static void frog_reset_offsets(FrogState *state)
{
    int lane;
    for (lane = 0; lane < FROG_LANES; lane++) {
        int period = frog_lanes[lane].length + frog_lanes[lane].gap;
        state->offsets[lane] = period > 0 ? tg_rand(period * 1000) : 0;
    }
}

static void frog_respawn(FrogState *state)
{
    state->frog_x = state->field_w / 2 * 1000;
    state->lane = 12;
    state->highest = 12;
    state->time_left = 32000 - (state->level - 1) * 2000;
    if (state->time_left < 18000)
        state->time_left = 18000;
    state->hop_cooldown = 0;
}

static int frog_entity_rel(const FrogState *state, int lane, int x_milli)
{
    int period = (frog_lanes[lane].length + frog_lanes[lane].gap) * 1000;
    return frog_mod(x_milli - state->offsets[lane], period);
}

static int frog_turtle_phase(const FrogState *state, int lane, int x_milli)
{
    int period = (frog_lanes[lane].length + frog_lanes[lane].gap) * 1000;
    int group = frog_floor_div(x_milli - state->offsets[lane], period);
    return frog_mod(state->elapsed / 850 + group * 3 + lane, 8);
}

static int frog_supported(const FrogState *state)
{
    int lane = state->lane;
    int rel;
    if (frog_lanes[lane].kind != 3 && frog_lanes[lane].kind != 4)
        return 0;
    rel = frog_entity_rel(state, lane, state->frog_x);
    if (rel >= frog_lanes[lane].length * 1000)
        return 0;
    if (frog_lanes[lane].kind == 4 && frog_turtle_phase(state, lane, state->frog_x) == 7)
        return 0;
    return 1;
}

static int frog_hit_car(const FrogState *state)
{
    int lane = state->lane;
    int rel;
    if (frog_lanes[lane].kind != 1 && frog_lanes[lane].kind != 2)
        return 0;
    rel = frog_entity_rel(state, lane, state->frog_x);
    return rel > 250 && rel < frog_lanes[lane].length * 1000 - 250;
}

static void frog_draw_lane(const FrogState *state, int lane)
{
    int y = frog_lane_y(state, lane);
    int height = lane == 0 ? state->home_h : state->lane_h;
    int x;
    int row;
    for (row = 0; row < height; row++) {
        for (x = 0; x < state->field_w; x++) {
            int screen_x = state->field_x + x;
            int screen_y = y + row;
            char ch = ' ';
            int fg = TG_WHITE;
            int bg = TG_BLACK;
            if (lane == 0) {
                int slot;
                int in_slot = -1;
                bg = TG_GREEN;
                ch = '#';
                fg = TG_BGREEN;
                for (slot = 0; slot < 5; slot++) {
                    int center = frog_slot_center(state, slot);
                    if (frog_abs(x - center) <= 3)
                        in_slot = slot;
                }
                if (in_slot >= 0) {
                    if (state->homes[in_slot]) {
                        bg = TG_BLUE;
                        fg = TG_BGREEN;
                        ch = row == height - 1 ? '@' : ' ';
                        if (row == height - 1 && x != frog_slot_center(state, in_slot))
                            ch = ' ';
                    } else {
                        bg = TG_BLUE;
                        fg = TG_BCYAN;
                        ch = row == height - 1 ? '~' : ' ';
                    }
                }
            } else if (lane >= 1 && lane <= 5) {
                int rel = frog_entity_rel(state, lane, x * 1000 + 500);
                bg = TG_BLUE;
                fg = TG_BCYAN;
                ch = ((x + state->elapsed / 400 + lane) % 7 == 0) ? '~' : ' ';
                if (rel < frog_lanes[lane].length * 1000) {
                    int cell = rel / 1000;
                    if (frog_lanes[lane].kind == 3) {
                        bg = TG_BBLACK;
                        fg = TG_BYELLOW;
                        ch = '=';
                        if (cell == 0)
                            ch = '(';
                        if (cell == frog_lanes[lane].length - 1)
                            ch = ')';
                        if (row == 0 && state->lane_h > 1 && cell % 4 == 2)
                            ch = '+';
                    } else {
                        int phase = frog_turtle_phase(state, lane, x * 1000 + 500);
                        if (phase == 7) {
                            ch = ((x + lane) % 3 == 0) ? '~' : ' ';
                        } else if (phase == 6) {
                            fg = TG_GREEN;
                            ch = 'o';
                        } else {
                            bg = TG_GREEN;
                            fg = TG_BWHITE;
                            ch = (cell % 3 == 1) ? 'O' : 'o';
                            if (row == 0 && state->lane_h > 1)
                                ch = (cell % 3 == 1) ? '^' : '-';
                        }
                    }
                }
            } else if (lane == 6 || lane == 12) {
                bg = TG_GREEN;
                fg = TG_BGREEN;
                ch = ((x * 7 + lane * 3 + row) % 11 == 0) ? '*' : ' ';
                if (ch == '*')
                    fg = TG_BYELLOW;
            } else {
                int rel = frog_entity_rel(state, lane, x * 1000 + 500);
                bg = TG_BLACK;
                fg = TG_BBLACK;
                ch = (row == 0 && x % 6 < 3) ? '-' : ' ';
                if (rel < frog_lanes[lane].length * 1000) {
                    int cell = rel / 1000;
                    int front = frog_lanes[lane].dir > 0 ?
                        cell == frog_lanes[lane].length - 1 : cell == 0;
                    int back = frog_lanes[lane].dir > 0 ?
                        cell == 0 : cell == frog_lanes[lane].length - 1;
                    bg = frog_lanes[lane].color;
                    fg = TG_BLACK;
                    ch = '=';
                    if (front)
                        ch = frog_lanes[lane].dir > 0 ? '>' : '<';
                    if (back)
                        ch = frog_lanes[lane].dir > 0 ? '[' : ']';
                    if (frog_lanes[lane].kind == 2 && cell == frog_lanes[lane].length / 2)
                        ch = '|';
                    if (state->lane_h > 1 && row == 1) {
                        fg = TG_BWHITE;
                        ch = (cell == 1 || cell == frog_lanes[lane].length - 2) ? 'o' : '_';
                        if (front)
                            ch = '*';
                    }
                    if (state->lane_h > 1 && row == 0 && !front && !back &&
                        cell > 0 && cell < frog_lanes[lane].length - 1)
                        ch = '#';
                }
            }
            tg_put(screen_x, screen_y, ch, fg, bg);
        }
    }
}

static void frog_draw(const FrogState *state)
{
    char right[64];
    int lane;
    int frog_cell_x;
    int frog_y;
    int filled = 0;
    int slot;
    int bar_w;
    int bar_fill;
    int i;
    for (slot = 0; slot < 5; slot++)
        filled += state->homes[slot];
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "Score %d   Best %d", state->score,
             tg_score_get("frogger"));
    tg_header("FROGGER", right);
    tg_textf(state->field_x, state->field_y - 1, TG_BWHITE, TG_BLACK,
             "Level %d    Lives ", state->level);
    for (i = 0; i < state->lives; i++)
        tg_put(state->field_x + 16 + i * 2, state->field_y - 1, '@', TG_BGREEN, TG_BLACK);
    tg_textf(state->field_x + 26, state->field_y - 1, TG_BCYAN, TG_BLACK,
             "Homes %d/5", filled);
    tg_textf(state->field_x + state->field_w - 18, state->field_y - 1,
             TG_BYELLOW, TG_BLACK, "Time %2d.%ds", state->time_left / 1000,
             (state->time_left % 1000) / 100);
    for (lane = 0; lane < FROG_LANES; lane++)
        frog_draw_lane(state, lane);
    frog_cell_x = state->field_x + (state->frog_x + 500) / 1000;
    frog_y = frog_lane_y(state, state->lane);
    if (state->lane == 0)
        frog_y += state->home_h - 1;
    else if (state->lane_h > 1)
        frog_y += 1;
    if (state->lane_h > 1 && state->lane != 0) {
        tg_put(frog_cell_x - 1, frog_y - 1, 'o', TG_BGREEN, TG_BLACK);
        tg_put(frog_cell_x + 1, frog_y - 1, 'o', TG_BGREEN, TG_BLACK);
    }
    tg_put(frog_cell_x, frog_y, '@', TG_BGREEN, TG_BLACK);
    bar_w = state->field_w;
    bar_fill = state->time_left * bar_w / 32000;
    if (bar_fill > bar_w)
        bar_fill = bar_w;
    if (bar_fill < 0)
        bar_fill = 0;
    for (i = 0; i < bar_w; i++) {
        int color = state->time_left < 6000 ? TG_BRED : TG_BGREEN;
        tg_put(state->field_x + i, state->field_y + state->home_h +
               12 * state->lane_h + 1, i < bar_fill ? '#' : '-',
               i < bar_fill ? color : TG_BBLACK, TG_BLACK);
    }
    tg_footer("Arrows / WASD: hop    p: pause    q: quit");
    tg_present();
}

static int frog_die(FrogState *state, const char *message)
{
    int frog_cell_x = state->field_x + (state->frog_x + 500) / 1000;
    int frog_y = frog_lane_y(state, state->lane);
    if (state->lane == 0)
        frog_y += state->home_h - 1;
    else if (state->lane_h > 1)
        frog_y += 1;
    frog_draw(state);
    tg_put(frog_cell_x, frog_y, 'X', TG_BRED, TG_BLACK);
    tg_center(state->field_y - 1, message, TG_BRED, TG_BLACK);
    tg_present();
    state->lives--;
    if (!frog_wait(850))
        return -1;
    if (state->lives <= 0)
        return 0;
    frog_respawn(state);
    return 1;
}

int game_frogger(void)
{
    for (;;) {
        FrogState state;
        int total_h;
        int outcome = 0;
        memset(&state, 0, sizeof(state));
        state.field_w = tg_width() - 4;
        if (state.field_w > 88)
            state.field_w = 88;
        if (state.field_w < 40)
            state.field_w = tg_width();
        state.lane_h = tg_height() >= 34 ? 2 : 1;
        state.home_h = state.lane_h + 1;
        total_h = state.home_h + 12 * state.lane_h;
        state.field_x = (tg_width() - state.field_w) / 2;
        state.field_y = (tg_height() - total_h) / 2;
        if (state.field_y < 2)
            state.field_y = 2;
        state.lives = 3;
        state.level = 1;
        frog_reset_offsets(&state);
        frog_respawn(&state);
        while (outcome == 0) {
            long deadline;
            int queued_dx = 0;
            int queued_dy = 0;
            frog_draw(&state);
            deadline = tg_now_ms() + 33;
            for (;;) {
                long left = deadline - tg_now_ms();
                int key;
                if (left <= 0)
                    break;
                key = tg_read_key((int)left);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("frogger", state.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (!frog_pause()) {
                        tg_score_set("frogger", state.score);
                        return 0;
                    }
                    break;
                }
                if (key == TG_KEY_UP || key == 'w' || key == 'W') {
                    queued_dx = 0;
                    queued_dy = -1;
                } else if (key == TG_KEY_DOWN || key == 's' || key == 'S') {
                    queued_dx = 0;
                    queued_dy = 1;
                } else if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
                    queued_dx = -1;
                    queued_dy = 0;
                } else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
                    queued_dx = 1;
                    queued_dy = 0;
                }
            }
            state.elapsed += 33;
            if (state.hop_cooldown > 0)
                state.hop_cooldown -= 33;
            if ((queued_dx != 0 || queued_dy != 0) && state.hop_cooldown <= 0) {
                int new_lane = state.lane + queued_dy;
                int new_x = state.frog_x + queued_dx * 2000;
                if (new_lane >= 0 && new_lane < FROG_LANES &&
                    new_x >= 1000 && new_x < (state.field_w - 1) * 1000) {
                    state.lane = new_lane;
                    state.frog_x = new_x;
                    state.hop_cooldown = 70;
                    if (state.lane < state.highest) {
                        state.score += (state.highest - state.lane) * 10;
                        state.highest = state.lane;
                    }
                }
            }
            {
                int lane;
                for (lane = 1; lane < 12; lane++) {
                    int period;
                    if (frog_lanes[lane].kind == 0)
                        continue;
                    period = (frog_lanes[lane].length + frog_lanes[lane].gap) * 1000;
                    state.offsets[lane] = frog_mod(state.offsets[lane] +
                        frog_lanes[lane].dir * frog_lane_speed(&state, lane) * 33 / 1000,
                        period);
                }
            }
            state.time_left -= 33;
            if (state.lane == 0) {
                int slot;
                int found = -1;
                for (slot = 0; slot < 5; slot++) {
                    int center = frog_slot_center(&state, slot) * 1000;
                    if (frog_abs(state.frog_x - center) <= 3000 && !state.homes[slot])
                        found = slot;
                }
                if (found < 0) {
                    int result = frog_die(&state, "NO EMPTY HOME THERE!");
                    if (result < 0) {
                        tg_score_set("frogger", state.score);
                        return 0;
                    }
                    if (result == 0)
                        outcome = 1;
                    continue;
                }
                state.homes[found] = 1;
                state.score += 200 + state.time_left / 100;
                {
                    int filled = 0;
                    int i;
                    for (i = 0; i < 5; i++)
                        filled += state.homes[i];
                    frog_draw(&state);
                    if (filled == 5) {
                        state.score += 1000;
                        tg_center(state.field_y - 1, "ALL HOMES FILLED! LEVEL UP!",
                                  TG_BYELLOW, TG_BLACK);
                        tg_present();
                        if (!frog_wait(1400)) {
                            tg_score_set("frogger", state.score);
                            return 0;
                        }
                        state.level++;
                        memset(state.homes, 0, sizeof(state.homes));
                        frog_reset_offsets(&state);
                    } else {
                        tg_center(state.field_y - 1, "HOME SWEET HOME!",
                                  TG_BGREEN, TG_BLACK);
                        tg_present();
                        if (!frog_wait(700)) {
                            tg_score_set("frogger", state.score);
                            return 0;
                        }
                    }
                }
                frog_respawn(&state);
                continue;
            }
            if (state.lane >= 1 && state.lane <= 5) {
                if (!frog_supported(&state)) {
                    int result = frog_die(&state, "SPLASH! INTO THE RIVER!");
                    if (result < 0) {
                        tg_score_set("frogger", state.score);
                        return 0;
                    }
                    if (result == 0)
                        outcome = 1;
                    continue;
                }
                state.frog_x += frog_lanes[state.lane].dir *
                    frog_lane_speed(&state, state.lane) * 33 / 1000;
                if (state.frog_x < 500 || state.frog_x >= (state.field_w - 1) * 1000) {
                    int result = frog_die(&state, "SWEPT AWAY!");
                    if (result < 0) {
                        tg_score_set("frogger", state.score);
                        return 0;
                    }
                    if (result == 0)
                        outcome = 1;
                    continue;
                }
            }
            if (frog_hit_car(&state)) {
                int result = frog_die(&state, "SPLAT! HIT BY TRAFFIC!");
                if (result < 0) {
                    tg_score_set("frogger", state.score);
                    return 0;
                }
                if (result == 0)
                    outcome = 1;
                continue;
            }
            if (state.time_left <= 0) {
                int result = frog_die(&state, "OUT OF TIME!");
                if (result < 0) {
                    tg_score_set("frogger", state.score);
                    return 0;
                }
                if (result == 0)
                    outcome = 1;
                continue;
            }
        }
        tg_score_set("frogger", state.score);
        {
            char line1[96];
            char line2[96];
            snprintf(line1, sizeof(line1), "Score: %d    Level reached: %d",
                     state.score, state.level);
            snprintf(line2, sizeof(line2), "Best score: %d",
                     tg_score_get("frogger"));
            if (!tg_end_screen("GAME OVER", line1, line2, TG_BGREEN))
                return 0;
        }
    }
}

static int pac_pause(void)
{
    int width = 34;
    int height = 7;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BYELLOW, TG_BLACK, NULL);
    tg_center(y + 2, "PAUSED", TG_BYELLOW, TG_BLACK);
    tg_center(y + 4, "p: resume    q: quit", TG_WHITE, TG_BLACK);
    tg_present();
    for (;;) {
        int key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == 'p' || key == 'P' || key == TG_KEY_ENTER || key == ' ')
            return 1;
    }
}

static int pac_wait(int ms)
{
    long deadline = tg_now_ms() + ms;
    for (;;) {
        long left = deadline - tg_now_ms();
        int key;
        if (left <= 0)
            return 1;
        key = tg_read_key((int)left);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_NONE)
            return 1;
    }
}

#define PAC_W 28
#define PAC_H 24
#define PAC_DIR_UP 0
#define PAC_DIR_LEFT 1
#define PAC_DIR_DOWN 2
#define PAC_DIR_RIGHT 3
#define PAC_GHOST_ACTIVE 0
#define PAC_GHOST_INSIDE 1
#define PAC_GHOST_EXITING 2
#define PAC_GHOST_EYES 3
#define PAC_GHOST_ENTERING 4

static const char *pac_maze[PAC_H] = {
    "############################",
    "#............##............#",
    "#.####.#####.##.#####.####.#",
    "#o####.#####.##.#####.####o#",
    "#..........................#",
    "#.####.##.########.##.####.#",
    "#......##....##....##......#",
    "######.#####.##.#####.######",
    "     #.##..........##.#     ",
    "######.##.###--###.##.######",
    "     #.##.#      #.##.#     ",
    "          #      #          ",
    "     #.##.#      #.##.#     ",
    "######.##.########.##.######",
    "     #.##..........##.#     ",
    "######.##.########.##.######",
    "#............##............#",
    "#.####.#####.##.#####.####.#",
    "#o..##.......  .......##..o#",
    "###.##.##.########.##.##.###",
    "#......##....##....##......#",
    "#.##########.##.##########.#",
    "#..........................#",
    "############################"
};

static const int pac_dx[4] = {0, -1, 0, 1};
static const int pac_dy[4] = {-1, 0, 1, 0};
static const int pac_ghost_colors[4] = {TG_BRED, TG_BMAGENTA, TG_BCYAN, TG_BYELLOW};
static const char *pac_ghost_names[4] = {"Blinky", "Pinky", "Inky", "Clyde"};
static const int pac_scatter_x[4] = {25, 2, 27, 0};
static const int pac_scatter_y[4] = {0, 0, 23, 23};

typedef struct {
    int x;
    int y;
    int dir;
    int mode;
    int release;
    int bob;
} PacGhost;

typedef struct {
    int origin_x;
    int origin_y;
    int cell_w;
    unsigned char dots[PAC_H][PAC_W];
    int dots_left;
    int dots_eaten;
    int pac_x;
    int pac_y;
    int pac_dir;
    int queued_dir;
    PacGhost ghosts[4];
    int score;
    int lives;
    int level;
    int fright;
    int chain;
    int scatter;
    int mode_timer;
    int mode_phase;
    int fruit_timer;
    int fruit_spawned;
    int extra_life_given;
    int frame;
    int message_timer;
    char message[64];
} PacState;

static int pac_reverse(int dir)
{
    return (dir + 2) % 4;
}

static int pac_walkable(int x, int y, int allow_door)
{
    char cell;
    if (y == 11 && x >= -1 && x <= PAC_W)
        return 1;
    if (x < 0 || x >= PAC_W || y < 0 || y >= PAC_H)
        return 0;
    cell = pac_maze[y][x];
    if (cell == '#')
        return 0;
    if (cell == '-')
        return allow_door;
    return 1;
}

static int pac_wrap_x(int x, int y)
{
    if (y == 11) {
        if (x < 0)
            return PAC_W - 1;
        if (x >= PAC_W)
            return 0;
    }
    return x;
}

static void pac_reset_dots(PacState *state)
{
    int x;
    int y;
    state->dots_left = 0;
    state->dots_eaten = 0;
    state->fruit_timer = 0;
    state->fruit_spawned = 0;
    for (y = 0; y < PAC_H; y++) {
        for (x = 0; x < PAC_W; x++) {
            char cell = pac_maze[y][x];
            if (cell == '.') {
                state->dots[y][x] = 1;
                state->dots_left++;
            } else if (cell == 'o') {
                state->dots[y][x] = 2;
                state->dots_left++;
            } else {
                state->dots[y][x] = 0;
            }
        }
    }
}

static void pac_reset_positions(PacState *state)
{
    int i;
    static const int start_x[4] = {13, 13, 11, 15};
    static const int start_y[4] = {8, 11, 11, 11};
    state->pac_x = 13;
    state->pac_y = 18;
    state->pac_dir = PAC_DIR_LEFT;
    state->queued_dir = PAC_DIR_LEFT;
    for (i = 0; i < 4; i++) {
        state->ghosts[i].x = start_x[i];
        state->ghosts[i].y = start_y[i];
        state->ghosts[i].dir = PAC_DIR_LEFT;
        state->ghosts[i].mode = i == 0 ? PAC_GHOST_ACTIVE : PAC_GHOST_INSIDE;
        state->ghosts[i].release = i == 0 ? 0 : (i - 1) * 150 + 30;
        state->ghosts[i].bob = 1;
    }
    state->fright = 0;
    state->chain = 0;
    state->scatter = 1;
    state->mode_phase = 0;
    state->mode_timer = 210;
    state->message_timer = 0;
    state->message[0] = '\0';
}

static void pac_draw(const PacState *state)
{
    char right[64];
    int x;
    int y;
    int i;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "Score %d   Best %d", state->score,
             tg_score_get("pacman"));
    tg_header("PAC-MAN", right);
    for (y = 0; y < PAC_H; y++) {
        for (x = 0; x < PAC_W; x++) {
            int screen_x = state->origin_x + x * state->cell_w;
            int screen_y = state->origin_y + y;
            char cell = pac_maze[y][x];
            if (cell == '#') {
                int k;
                for (k = 0; k < state->cell_w; k++)
                    tg_put(screen_x + k, screen_y, '#', TG_BBLUE, TG_BLUE);
            } else if (cell == '-') {
                int k;
                for (k = 0; k < state->cell_w; k++)
                    tg_put(screen_x + k, screen_y, '-', TG_BMAGENTA, TG_BLACK);
            } else if (state->dots[y][x] == 1) {
                tg_put(screen_x + state->cell_w - 1, screen_y, '.',
                       TG_BYELLOW, TG_BLACK);
            } else if (state->dots[y][x] == 2) {
                if ((state->frame / 8) % 2 == 0)
                    tg_put(screen_x + state->cell_w - 1, screen_y, 'o',
                           TG_BWHITE, TG_BLACK);
            }
        }
    }
    if (state->fruit_timer > 0) {
        int screen_x = state->origin_x + 13 * state->cell_w;
        tg_put(screen_x, state->origin_y + 18, '%', TG_BRED, TG_BLACK);
        if (state->cell_w > 1)
            tg_put(screen_x + 1, state->origin_y + 18, 'C', TG_BRED, TG_BLACK);
    }
    for (i = 0; i < 4; i++) {
        const PacGhost *ghost = &state->ghosts[i];
        int screen_x = state->origin_x + ghost->x * state->cell_w;
        int screen_y = state->origin_y + ghost->y;
        int color = pac_ghost_colors[i];
        char body = 'M';
        if (ghost->mode == PAC_GHOST_EYES || ghost->mode == PAC_GHOST_ENTERING) {
            color = TG_BWHITE;
            body = 'o';
        } else if (state->fright > 0 && ghost->mode == PAC_GHOST_ACTIVE) {
            if (state->fright < 60 && (state->frame / 6) % 2 == 0)
                color = TG_BWHITE;
            else
                color = TG_BBLUE;
            body = '~';
        }
        tg_put(screen_x, screen_y, body, color, TG_BLACK);
        if (state->cell_w > 1)
            tg_put(screen_x + 1, screen_y, body, color, TG_BLACK);
    }
    {
        int screen_x = state->origin_x + state->pac_x * state->cell_w;
        int screen_y = state->origin_y + state->pac_y;
        char first = '@';
        char second = '@';
        if ((state->frame / 4) % 2 == 0) {
            if (state->pac_dir == PAC_DIR_RIGHT) {
                first = 'C';
                second = '>';
            } else if (state->pac_dir == PAC_DIR_LEFT) {
                first = '<';
                second = 'D';
            } else if (state->pac_dir == PAC_DIR_UP) {
                first = '^';
                second = '@';
            } else {
                first = 'v';
                second = '@';
            }
        }
        tg_put(screen_x, screen_y, first, TG_BYELLOW, TG_BLACK);
        if (state->cell_w > 1)
            tg_put(screen_x + 1, screen_y, second, TG_BYELLOW, TG_BLACK);
    }
    if (tg_width() >= 100) {
        int panel_x = state->origin_x + PAC_W * state->cell_w + 6;
        int panel_y = state->origin_y + 1;
        tg_text(panel_x, panel_y, "SCORE", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 1, TG_BWHITE, TG_BLACK, "%d", state->score);
        tg_text(panel_x, panel_y + 3, "BEST", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 4, TG_BWHITE, TG_BLACK, "%d",
                 tg_score_get("pacman"));
        tg_text(panel_x, panel_y + 6, "LEVEL", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 7, TG_BWHITE, TG_BLACK, "%d", state->level);
        tg_text(panel_x, panel_y + 9, "LIVES", TG_BCYAN, TG_BLACK);
        for (i = 0; i < state->lives; i++)
            tg_text(panel_x + i * 4, panel_y + 10, "C>", TG_BYELLOW, TG_BLACK);
        tg_text(panel_x, panel_y + 12, "DOTS LEFT", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 13, TG_BWHITE, TG_BLACK, "%d", state->dots_left);
        for (i = 0; i < 4; i++) {
            tg_text(panel_x, panel_y + 15 + i, "MM", pac_ghost_colors[i], TG_BLACK);
            tg_text(panel_x + 3, panel_y + 15 + i, pac_ghost_names[i],
                    TG_WHITE, TG_BLACK);
        }
        if (state->fright > 0)
            tg_textf(panel_x, panel_y + 20, TG_BBLUE, TG_BLACK,
                     "GHOSTS SCARED %d", state->fright / 30 + 1);
        else if (state->scatter)
            tg_text(panel_x, panel_y + 20, "GHOSTS SCATTER", TG_WHITE, TG_BLACK);
        else
            tg_text(panel_x, panel_y + 20, "GHOSTS CHASE!", TG_BRED, TG_BLACK);
    } else {
        tg_textf(2, 1, TG_BWHITE, TG_BLACK, "Level %d  Lives %d  Dots %d",
                 state->level, state->lives, state->dots_left);
    }
    if (state->message_timer > 0)
        tg_center(state->origin_y + PAC_H + 1, state->message, TG_BYELLOW, TG_BLACK);
    tg_footer("Arrows / WASD: move    p: pause    q: quit");
    tg_present();
}

static void pac_ghost_target(const PacState *state, int index, int *tx, int *ty)
{
    const PacGhost *ghost = &state->ghosts[index];
    if (ghost->mode == PAC_GHOST_EYES) {
        *tx = 13;
        *ty = 8;
        return;
    }
    if (state->scatter) {
        *tx = pac_scatter_x[index];
        *ty = pac_scatter_y[index];
        return;
    }
    if (index == 0) {
        *tx = state->pac_x;
        *ty = state->pac_y;
    } else if (index == 1) {
        *tx = state->pac_x + pac_dx[state->pac_dir] * 4;
        *ty = state->pac_y + pac_dy[state->pac_dir] * 4;
    } else if (index == 2) {
        int ahead_x = state->pac_x + pac_dx[state->pac_dir] * 2;
        int ahead_y = state->pac_y + pac_dy[state->pac_dir] * 2;
        *tx = ahead_x * 2 - state->ghosts[0].x;
        *ty = ahead_y * 2 - state->ghosts[0].y;
    } else {
        int dx = ghost->x - state->pac_x;
        int dy = ghost->y - state->pac_y;
        if (dx * dx + dy * dy > 64) {
            *tx = state->pac_x;
            *ty = state->pac_y;
        } else {
            *tx = pac_scatter_x[index];
            *ty = pac_scatter_y[index];
        }
    }
}

static void pac_move_ghost(PacState *state, int index)
{
    PacGhost *ghost = &state->ghosts[index];
    int options[4];
    int count = 0;
    int dir;
    int chosen;
    if (ghost->mode == PAC_GHOST_INSIDE) {
        if (ghost->release > 0) {
            int next_y = ghost->y + ghost->bob;
            if (next_y < 10 || next_y > 12)
                ghost->bob = -ghost->bob;
            else
                ghost->y = next_y;
            return;
        }
        ghost->mode = PAC_GHOST_EXITING;
    }
    if (ghost->mode == PAC_GHOST_EXITING) {
        if (ghost->x < 13)
            ghost->x++;
        else if (ghost->x > 13)
            ghost->x--;
        else if (ghost->y > 8)
            ghost->y--;
        if (ghost->x == 13 && ghost->y == 8) {
            ghost->mode = PAC_GHOST_ACTIVE;
            ghost->dir = tg_rand(2) == 0 ? PAC_DIR_LEFT : PAC_DIR_RIGHT;
        }
        return;
    }
    if (ghost->mode == PAC_GHOST_ENTERING) {
        if (ghost->y < 11)
            ghost->y++;
        if (ghost->y >= 11) {
            ghost->mode = PAC_GHOST_EXITING;
            ghost->dir = PAC_DIR_UP;
        }
        return;
    }
    if (ghost->mode == PAC_GHOST_EYES && ghost->x == 13 && ghost->y == 8) {
        ghost->mode = PAC_GHOST_ENTERING;
        return;
    }
    for (dir = 0; dir < 4; dir++) {
        int nx;
        int ny;
        if (dir == pac_reverse(ghost->dir))
            continue;
        nx = ghost->x + pac_dx[dir];
        ny = ghost->y + pac_dy[dir];
        if (pac_walkable(nx, ny, 0))
            options[count++] = dir;
    }
    if (count == 0) {
        ghost->dir = pac_reverse(ghost->dir);
        ghost->x = pac_wrap_x(ghost->x + pac_dx[ghost->dir], ghost->y);
        ghost->y += pac_dy[ghost->dir];
        return;
    }
    if (state->fright > 0 && ghost->mode == PAC_GHOST_ACTIVE) {
        chosen = options[tg_rand(count)];
    } else {
        int tx;
        int ty;
        int best = -1;
        int best_dist = 0;
        int i;
        pac_ghost_target(state, index, &tx, &ty);
        for (i = 0; i < count; i++) {
            int nx = pac_wrap_x(ghost->x + pac_dx[options[i]], ghost->y);
            int ny = ghost->y + pac_dy[options[i]];
            int dx = nx - tx;
            int dy = ny - ty;
            int dist = dx * dx + dy * dy;
            if (best < 0 || dist < best_dist) {
                best = options[i];
                best_dist = dist;
            }
        }
        chosen = best;
    }
    ghost->dir = chosen;
    ghost->x = pac_wrap_x(ghost->x + pac_dx[chosen], ghost->y);
    ghost->y += pac_dy[chosen];
    if (ghost->mode == PAC_GHOST_EYES && ghost->x == 13 && ghost->y == 8)
        ghost->mode = PAC_GHOST_ENTERING;
}

static void pac_add_score(PacState *state, int points)
{
    state->score += points;
    if (!state->extra_life_given && state->score >= 10000) {
        state->extra_life_given = 1;
        state->lives++;
        snprintf(state->message, sizeof(state->message), "EXTRA LIFE!");
        state->message_timer = 120;
    }
}

static int pac_ready(PacState *state, const char *text)
{
    pac_draw(state);
    tg_center(state->origin_y + 14, text, TG_BYELLOW, TG_BLACK);
    tg_present();
    return pac_wait(950);
}

int game_pacman(void)
{
    for (;;) {
        PacState state;
        int outcome = 0;
        int pac_counter = 0;
        int ghost_counter = 0;
        memset(&state, 0, sizeof(state));
        state.cell_w = tg_width() >= 70 ? 2 : 1;
        if (tg_width() >= 100)
            state.origin_x = 6;
        else
            state.origin_x = (tg_width() - PAC_W * state.cell_w) / 2;
        if (state.origin_x < 0)
            state.origin_x = 0;
        state.origin_y = (tg_height() - PAC_H) / 2;
        if (state.origin_y < 1)
            state.origin_y = 1;
        state.lives = 3;
        state.level = 1;
        pac_reset_dots(&state);
        pac_reset_positions(&state);
        if (!pac_ready(&state, "READY!"))
            return 0;
        while (outcome == 0) {
            long deadline;
            int prev_pac_x = state.pac_x;
            int prev_pac_y = state.pac_y;
            int prev_ghost_x[4];
            int prev_ghost_y[4];
            int pac_period;
            int ghost_period;
            int i;
            for (i = 0; i < 4; i++) {
                prev_ghost_x[i] = state.ghosts[i].x;
                prev_ghost_y[i] = state.ghosts[i].y;
            }
            pac_draw(&state);
            deadline = tg_now_ms() + 33;
            for (;;) {
                long left = deadline - tg_now_ms();
                int key;
                if (left <= 0)
                    break;
                key = tg_read_key((int)left);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("pacman", state.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (!pac_pause()) {
                        tg_score_set("pacman", state.score);
                        return 0;
                    }
                    break;
                }
                if (key == TG_KEY_UP || key == 'w' || key == 'W')
                    state.queued_dir = PAC_DIR_UP;
                else if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
                    state.queued_dir = PAC_DIR_LEFT;
                else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
                    state.queued_dir = PAC_DIR_DOWN;
                else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
                    state.queued_dir = PAC_DIR_RIGHT;
            }
            state.frame++;
            if (state.message_timer > 0)
                state.message_timer--;
            if (state.fruit_timer > 0)
                state.fruit_timer--;
            for (i = 0; i < 4; i++) {
                if (state.ghosts[i].mode == PAC_GHOST_INSIDE &&
                    state.ghosts[i].release > 0)
                    state.ghosts[i].release--;
            }
            if (state.fright > 0) {
                state.fright--;
                if (state.fright == 0)
                    state.chain = 0;
            } else if (state.mode_phase < 7) {
                state.mode_timer--;
                if (state.mode_timer <= 0) {
                    static const int durations[7] = {210, 600, 210, 600, 150, 600, 150};
                    state.mode_phase++;
                    state.scatter = !state.scatter;
                    if (state.mode_phase < 7)
                        state.mode_timer = durations[state.mode_phase];
                    for (i = 0; i < 4; i++) {
                        if (state.ghosts[i].mode == PAC_GHOST_ACTIVE)
                            state.ghosts[i].dir = pac_reverse(state.ghosts[i].dir);
                    }
                }
            }
            pac_period = state.level >= 4 ? 2 : 3;
            if (state.fright > 0)
                ghost_period = 6;
            else
                ghost_period = state.level >= 3 ? 3 : 4;
            pac_counter++;
            ghost_counter++;
            if (pac_counter >= pac_period) {
                int nx;
                int ny;
                pac_counter = 0;
                nx = state.pac_x + pac_dx[state.queued_dir];
                ny = state.pac_y + pac_dy[state.queued_dir];
                if (pac_walkable(nx, ny, 0))
                    state.pac_dir = state.queued_dir;
                nx = state.pac_x + pac_dx[state.pac_dir];
                ny = state.pac_y + pac_dy[state.pac_dir];
                if (pac_walkable(nx, ny, 0)) {
                    state.pac_x = pac_wrap_x(nx, state.pac_y);
                    state.pac_y = ny;
                }
                if (state.pac_x >= 0 && state.pac_x < PAC_W &&
                    state.pac_y >= 0 && state.pac_y < PAC_H &&
                    state.dots[state.pac_y][state.pac_x] != 0) {
                    int kind = state.dots[state.pac_y][state.pac_x];
                    state.dots[state.pac_y][state.pac_x] = 0;
                    state.dots_left--;
                    state.dots_eaten++;
                    if (kind == 1) {
                        pac_add_score(&state, 10);
                    } else {
                        int fright = 240 - (state.level - 1) * 30;
                        pac_add_score(&state, 50);
                        state.fright = fright < 90 ? 90 : fright;
                        state.chain = 0;
                        for (i = 0; i < 4; i++) {
                            if (state.ghosts[i].mode == PAC_GHOST_ACTIVE)
                                state.ghosts[i].dir = pac_reverse(state.ghosts[i].dir);
                        }
                    }
                    if ((state.dots_eaten == 70 || state.dots_eaten == 170) &&
                        state.fruit_spawned < 2) {
                        state.fruit_timer = 270;
                        state.fruit_spawned++;
                    }
                }
                if (state.fruit_timer > 0 && state.pac_x == 13 && state.pac_y == 18) {
                    int value = 100 * state.level;
                    if (value > 1000)
                        value = 1000;
                    pac_add_score(&state, value);
                    snprintf(state.message, sizeof(state.message),
                             "CHERRY BONUS +%d", value);
                    state.message_timer = 120;
                    state.fruit_timer = 0;
                }
            }
            if (ghost_counter >= ghost_period) {
                ghost_counter = 0;
                for (i = 0; i < 4; i++) {
                    int period = ghost_period;
                    if (state.ghosts[i].mode == PAC_GHOST_EYES)
                        period = 2;
                    else if (state.ghosts[i].y == 11 &&
                             (state.ghosts[i].x < 6 || state.ghosts[i].x > 21) &&
                             state.fright == 0)
                        period = ghost_period + 2;
                    if (period <= ghost_period || (state.frame / ghost_period) % 2 == 0)
                        pac_move_ghost(&state, i);
                }
            }
            for (i = 0; i < 4; i++) {
                PacGhost *ghost = &state.ghosts[i];
                int same = ghost->x == state.pac_x && ghost->y == state.pac_y;
                int swapped = ghost->x == prev_pac_x && ghost->y == prev_pac_y &&
                    state.pac_x == prev_ghost_x[i] && state.pac_y == prev_ghost_y[i];
                if (!same && !swapped)
                    continue;
                if (ghost->mode != PAC_GHOST_ACTIVE)
                    continue;
                if (state.fright > 0) {
                    int points = 200 << state.chain;
                    if (points > 1600)
                        points = 1600;
                    state.chain++;
                    pac_add_score(&state, points);
                    snprintf(state.message, sizeof(state.message),
                             "%s EATEN +%d", pac_ghost_names[i], points);
                    state.message_timer = 120;
                    ghost->mode = PAC_GHOST_EYES;
                } else {
                    int step;
                    state.lives--;
                    for (step = 0; step < 4; step++) {
                        static const char *shrink[4] = {"C>", "c>", ".>", "  "};
                        pac_draw(&state);
                        tg_text(state.origin_x + state.pac_x * state.cell_w,
                                state.origin_y + state.pac_y, shrink[step],
                                TG_BYELLOW, TG_BLACK);
                        tg_center(state.origin_y + 14, "OUCH! CAUGHT!",
                                  TG_BRED, TG_BLACK);
                        tg_present();
                        if (!pac_wait(260)) {
                            tg_score_set("pacman", state.score);
                            return 0;
                        }
                    }
                    if (state.lives <= 0) {
                        outcome = 1;
                    } else {
                        pac_reset_positions(&state);
                        pac_counter = 0;
                        ghost_counter = 0;
                        if (!pac_ready(&state, "READY!")) {
                            tg_score_set("pacman", state.score);
                            return 0;
                        }
                    }
                    break;
                }
            }
            if (outcome == 0 && state.dots_left <= 0) {
                pac_draw(&state);
                tg_center(state.origin_y + 14, "LEVEL CLEAR!", TG_BGREEN, TG_BLACK);
                tg_present();
                if (!pac_wait(1500)) {
                    tg_score_set("pacman", state.score);
                    return 0;
                }
                state.level++;
                pac_reset_dots(&state);
                pac_reset_positions(&state);
                pac_counter = 0;
                ghost_counter = 0;
                if (!pac_ready(&state, "READY!")) {
                    tg_score_set("pacman", state.score);
                    return 0;
                }
            }
        }
        tg_score_set("pacman", state.score);
        {
            char line1[96];
            char line2[96];
            snprintf(line1, sizeof(line1), "Score: %d    Level reached: %d",
                     state.score, state.level);
            snprintf(line2, sizeof(line2), "Best score: %d",
                     tg_score_get("pacman"));
            if (!tg_end_screen("GAME OVER", line1, line2, TG_BYELLOW))
                return 0;
        }
    }
}

static int tron_pause(void)
{
    int width = 34;
    int height = 7;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BYELLOW, TG_BLACK, NULL);
    tg_center(y + 2, "PAUSED", TG_BYELLOW, TG_BLACK);
    tg_center(y + 4, "p: resume    q: quit", TG_WHITE, TG_BLACK);
    tg_present();
    for (;;) {
        int key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == 'p' || key == 'P' || key == TG_KEY_ENTER || key == ' ')
            return 1;
    }
}

static int tron_wait(int ms)
{
    long deadline = tg_now_ms() + ms;
    for (;;) {
        long left = deadline - tg_now_ms();
        int key;
        if (left <= 0)
            return 1;
        key = tg_read_key((int)left);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_NONE)
            return 1;
    }
}

#define TRON_MAX_W 112
#define TRON_MAX_H 42
#define TRON_DIR_UP 0
#define TRON_DIR_LEFT 1
#define TRON_DIR_DOWN 2
#define TRON_DIR_RIGHT 3

static const int tron_dx[4] = {0, -1, 0, 1};
static const int tron_dy[4] = {-1, 0, 1, 0};
static unsigned char tron_grid[TRON_MAX_H][TRON_MAX_W];
static int tron_seen[TRON_MAX_H][TRON_MAX_W];
static int tron_seen_stamp;

typedef struct {
    int arena_x;
    int arena_y;
    int arena_w;
    int arena_h;
    int player_x;
    int player_y;
    int player_dir;
    int ai_x;
    int ai_y;
    int ai_dir;
    int player_wins;
    int ai_wins;
    int round;
} TronState;

static int tron_blocked(const TronState *state, int x, int y)
{
    if (x < 0 || x >= state->arena_w || y < 0 || y >= state->arena_h)
        return 1;
    return tron_grid[y][x] != 0;
}

static int tron_flood(const TronState *state, int start_x, int start_y, int cap)
{
    int queue_x[TRON_MAX_W * TRON_MAX_H];
    int queue_y[TRON_MAX_W * TRON_MAX_H];
    int head = 0;
    int tail = 0;
    int count = 0;
    tron_seen_stamp++;
    if (tron_seen_stamp == 2000000000) {
        memset(tron_seen, 0, sizeof(tron_seen));
        tron_seen_stamp = 1;
    }
    queue_x[tail] = start_x;
    queue_y[tail] = start_y;
    tail++;
    tron_seen[start_y][start_x] = tron_seen_stamp;
    while (head < tail && count < cap) {
        int x = queue_x[head];
        int y = queue_y[head];
        int dir;
        head++;
        count++;
        for (dir = 0; dir < 4; dir++) {
            int nx = x + tron_dx[dir];
            int ny = y + tron_dy[dir];
            if (tron_blocked(state, nx, ny))
                continue;
            if (tron_seen[ny][nx] == tron_seen_stamp)
                continue;
            tron_seen[ny][nx] = tron_seen_stamp;
            queue_x[tail] = nx;
            queue_y[tail] = ny;
            tail++;
        }
    }
    return count;
}

static int tron_ai_choose(const TronState *state)
{
    int candidates[3];
    int scores[3];
    int i;
    int best = 0;
    candidates[0] = state->ai_dir;
    candidates[1] = (state->ai_dir + 1) % 4;
    candidates[2] = (state->ai_dir + 3) % 4;
    for (i = 0; i < 3; i++) {
        int dir = candidates[i];
        int nx = state->ai_x + tron_dx[dir];
        int ny = state->ai_y + tron_dy[dir];
        int ray = 0;
        int rx = nx;
        int ry = ny;
        if (tron_blocked(state, nx, ny)) {
            scores[i] = -100000;
            continue;
        }
        while (ray < 24 && !tron_blocked(state, rx, ry)) {
            ray++;
            rx += tron_dx[dir];
            ry += tron_dy[dir];
        }
        scores[i] = tron_flood(state, nx, ny, 900) * 3 + ray * 14 + tg_rand(46);
        if (i == 0)
            scores[i] += 26;
        if (nx == state->player_x + tron_dx[state->player_dir] &&
            ny == state->player_y + tron_dy[state->player_dir])
            scores[i] -= 420;
        {
            int center_dx = nx - state->arena_w / 2;
            int center_dy = ny - state->arena_h / 2;
            if (center_dx < 0)
                center_dx = -center_dx;
            if (center_dy < 0)
                center_dy = -center_dy;
            scores[i] -= (center_dx + center_dy) / 3;
        }
    }
    for (i = 1; i < 3; i++) {
        if (scores[i] > scores[best])
            best = i;
    }
    if (tg_rand(100) < 6) {
        int alive[3];
        int alive_count = 0;
        for (i = 0; i < 3; i++) {
            if (scores[i] > -100000)
                alive[alive_count++] = candidates[i];
        }
        if (alive_count > 0)
            return alive[tg_rand(alive_count)];
    }
    return candidates[best];
}

static void tron_draw(const TronState *state)
{
    char right[64];
    int x;
    int y;
    int i;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "You %d - %d CPU   First to 5",
             state->player_wins, state->ai_wins);
    tg_header("TRON LIGHT CYCLES", right);
    tg_box(state->arena_x - 1, state->arena_y - 1, state->arena_w + 2,
           state->arena_h + 2, TG_BBLUE, TG_BLACK, NULL);
    for (y = 0; y < state->arena_h; y++) {
        for (x = 0; x < state->arena_w; x++) {
            unsigned char cell = tron_grid[y][x];
            if (cell == 1)
                tg_put(state->arena_x + x, state->arena_y + y, '#',
                       TG_BCYAN, TG_BLACK);
            else if (cell == 2)
                tg_put(state->arena_x + x, state->arena_y + y, '#',
                       TG_BMAGENTA, TG_BLACK);
        }
    }
    {
        static const char heads[4] = {'^', '<', 'v', '>'};
        tg_put(state->arena_x + state->player_x, state->arena_y + state->player_y,
               heads[state->player_dir], TG_BWHITE, TG_BLUE);
        tg_put(state->arena_x + state->ai_x, state->arena_y + state->ai_y,
               heads[state->ai_dir], TG_BWHITE, TG_MAGENTA);
    }
    tg_text(state->arena_x, state->arena_y + state->arena_h + 2, "YOU ",
            TG_BCYAN, TG_BLACK);
    for (i = 0; i < 5; i++)
        tg_put(state->arena_x + 4 + i * 2, state->arena_y + state->arena_h + 2,
               i < state->player_wins ? 'O' : '-', TG_BCYAN, TG_BLACK);
    tg_textf(state->arena_x + 16, state->arena_y + state->arena_h + 2,
             TG_WHITE, TG_BLACK, "ROUND %d", state->round);
    tg_text(state->arena_x + state->arena_w - 14,
            state->arena_y + state->arena_h + 2, "CPU ", TG_BMAGENTA, TG_BLACK);
    for (i = 0; i < 5; i++)
        tg_put(state->arena_x + state->arena_w - 10 + i * 2,
               state->arena_y + state->arena_h + 2,
               i < state->ai_wins ? 'O' : '-', TG_BMAGENTA, TG_BLACK);
    tg_footer("Arrows / WASD: steer    p: pause    q: quit");
    tg_present();
}

static void tron_reset_round(TronState *state)
{
    memset(tron_grid, 0, sizeof(tron_grid));
    state->player_x = state->arena_w / 4;
    state->player_y = state->arena_h / 2 - 4;
    state->player_dir = TRON_DIR_RIGHT;
    state->ai_x = state->arena_w * 3 / 4;
    state->ai_y = state->arena_h / 2 + 4;
    state->ai_dir = TRON_DIR_LEFT;
    tron_grid[state->player_y][state->player_x] = 1;
    tron_grid[state->ai_y][state->ai_x] = 2;
}

static int tron_banner(TronState *state, const char *text, int color, int ms)
{
    int width = 44;
    int height = 7;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    tron_draw(state);
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, color, TG_BLACK, NULL);
    tg_center(y + 2, text, color, TG_BLACK);
    tg_textf((tg_width() - 17) / 2, y + 4, TG_WHITE, TG_BLACK,
             "You %d  -  %d CPU", state->player_wins, state->ai_wins);
    tg_present();
    return tron_wait(ms);
}

int game_tron(void)
{
    for (;;) {
        TronState state;
        int match_over = 0;
        memset(&state, 0, sizeof(state));
        state.arena_w = tg_width() - 8;
        if (state.arena_w > 104)
            state.arena_w = 104;
        if (state.arena_w > TRON_MAX_W)
            state.arena_w = TRON_MAX_W;
        state.arena_h = tg_height() - 8;
        if (state.arena_h > 38)
            state.arena_h = 38;
        if (state.arena_h > TRON_MAX_H)
            state.arena_h = TRON_MAX_H;
        if (state.arena_w < 30)
            state.arena_w = 30;
        if (state.arena_h < 16)
            state.arena_h = 16;
        state.arena_x = (tg_width() - state.arena_w) / 2;
        state.arena_y = (tg_height() - state.arena_h) / 2 - 1;
        if (state.arena_y < 2)
            state.arena_y = 2;
        state.round = 1;
        while (!match_over) {
            int round_over = 0;
            int tick_ms = 96 - (state.round - 1) * 6;
            char banner[64];
            if (tick_ms < 46)
                tick_ms = 46;
            tron_reset_round(&state);
            snprintf(banner, sizeof(banner), "ROUND %d - GET READY", state.round);
            if (!tron_banner(&state, banner, TG_BCYAN, 850)) {
                tg_score_set("tron", state.player_wins * 100);
                return 0;
            }
            while (!round_over) {
                long deadline;
                int queued_dir = state.player_dir;
                int next_player_x;
                int next_player_y;
                int next_ai_x;
                int next_ai_y;
                int player_crash;
                int ai_crash;
                tron_draw(&state);
                deadline = tg_now_ms() + tick_ms;
                for (;;) {
                    long left = deadline - tg_now_ms();
                    int key;
                    int wanted = -1;
                    if (left <= 0)
                        break;
                    key = tg_read_key((int)left);
                    if (key == TG_KEY_NONE)
                        break;
                    if (tg_is_quit(key)) {
                        tg_score_set("tron", state.player_wins * 100);
                        return 0;
                    }
                    if (key == 'p' || key == 'P') {
                        if (!tron_pause()) {
                            tg_score_set("tron", state.player_wins * 100);
                            return 0;
                        }
                        break;
                    }
                    if (key == TG_KEY_UP || key == 'w' || key == 'W')
                        wanted = TRON_DIR_UP;
                    else if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
                        wanted = TRON_DIR_LEFT;
                    else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
                        wanted = TRON_DIR_DOWN;
                    else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
                        wanted = TRON_DIR_RIGHT;
                    if (wanted >= 0 && wanted != (state.player_dir + 2) % 4)
                        queued_dir = wanted;
                }
                state.player_dir = queued_dir;
                state.ai_dir = tron_ai_choose(&state);
                next_player_x = state.player_x + tron_dx[state.player_dir];
                next_player_y = state.player_y + tron_dy[state.player_dir];
                next_ai_x = state.ai_x + tron_dx[state.ai_dir];
                next_ai_y = state.ai_y + tron_dy[state.ai_dir];
                player_crash = tron_blocked(&state, next_player_x, next_player_y);
                ai_crash = tron_blocked(&state, next_ai_x, next_ai_y);
                if (next_player_x == next_ai_x && next_player_y == next_ai_y) {
                    player_crash = 1;
                    ai_crash = 1;
                }
                if (next_player_x == state.ai_x && next_player_y == state.ai_y &&
                    next_ai_x == state.player_x && next_ai_y == state.player_y) {
                    player_crash = 1;
                    ai_crash = 1;
                }
                if (!player_crash) {
                    state.player_x = next_player_x;
                    state.player_y = next_player_y;
                    tron_grid[state.player_y][state.player_x] = 1;
                }
                if (!ai_crash) {
                    state.ai_x = next_ai_x;
                    state.ai_y = next_ai_y;
                    tron_grid[state.ai_y][state.ai_x] = 2;
                }
                if (player_crash || ai_crash) {
                    const char *text;
                    int color;
                    tron_draw(&state);
                    if (player_crash && next_player_x >= 0 &&
                        next_player_x < state.arena_w && next_player_y >= 0 &&
                        next_player_y < state.arena_h)
                        tg_put(state.arena_x + next_player_x,
                               state.arena_y + next_player_y, 'X',
                               TG_BRED, TG_BLACK);
                    if (ai_crash && next_ai_x >= 0 && next_ai_x < state.arena_w &&
                        next_ai_y >= 0 && next_ai_y < state.arena_h)
                        tg_put(state.arena_x + next_ai_x,
                               state.arena_y + next_ai_y, 'X',
                               TG_BYELLOW, TG_BLACK);
                    tg_present();
                    if (!tron_wait(650)) {
                        tg_score_set("tron", state.player_wins * 100);
                        return 0;
                    }
                    if (player_crash && ai_crash) {
                        text = "BOTH CRASHED - DRAW";
                        color = TG_BYELLOW;
                    } else if (ai_crash) {
                        state.player_wins++;
                        text = "CPU CRASHED - YOU SCORE!";
                        color = TG_BCYAN;
                    } else {
                        state.ai_wins++;
                        text = "YOU CRASHED - CPU SCORES";
                        color = TG_BMAGENTA;
                    }
                    round_over = 1;
                    if (state.player_wins >= 5 || state.ai_wins >= 5)
                        match_over = 1;
                    if (!tron_banner(&state, text, color, 1250)) {
                        tg_score_set("tron", state.player_wins * 100);
                        return 0;
                    }
                    state.round++;
                }
            }
        }
        {
            int won = state.player_wins >= 5;
            int score = state.player_wins * 100 + (won ? 500 : 0);
            char line1[96];
            char line2[96];
            tg_score_set("tron", score);
            snprintf(line1, sizeof(line1), "Final rounds: You %d - %d CPU",
                     state.player_wins, state.ai_wins);
            snprintf(line2, sizeof(line2), "Score: %d    Best score: %d",
                     score, tg_score_get("tron"));
            if (!tg_end_screen(won ? "YOU WIN THE MATCH!" : "CPU WINS THE MATCH",
                               line1, line2, won ? TG_BCYAN : TG_BMAGENTA))
                return 0;
        }
    }
}

static int race_pause(void)
{
    int width = 34;
    int height = 7;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BYELLOW, TG_BLACK, NULL);
    tg_center(y + 2, "PAUSED", TG_BYELLOW, TG_BLACK);
    tg_center(y + 4, "p: resume    q: quit", TG_WHITE, TG_BLACK);
    tg_present();
    for (;;) {
        int key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == 'p' || key == 'P' || key == TG_KEY_ENTER || key == ' ')
            return 1;
    }
}

static int race_wait(int ms)
{
    long deadline = tg_now_ms() + ms;
    for (;;) {
        long left = deadline - tg_now_ms();
        int key;
        if (left <= 0)
            return 1;
        key = tg_read_key((int)left);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_NONE)
            return 1;
    }
}

static int race_abs(int value)
{
    return value < 0 ? -value : value;
}

static int race_mod(int value, int range)
{
    int result = value % range;
    return result < 0 ? result + range : result;
}

#define RACE_MAX_TRAFFIC 24
#define RACE_ROAD_HALF 17000

typedef struct {
    int active;
    int dist;
    int lane;
    int speed;
    int oncoming;
    int color;
    int counted;
} RaceCar;

typedef struct {
    int view_cx;
    int player_row;
    int top_row;
    int dist;
    int speed;
    int rel_x;
    int lives;
    int bonus;
    int level;
    int invulnerable;
    int throttle_timer;
    int brake_timer;
    int steer_dir;
    int steer_timer;
    int next_spawn;
    int message_timer;
    int shake;
    char message[64];
    RaceCar traffic[RACE_MAX_TRAFFIC];
} RaceState;

static int race_triangle(int dist_m, int period_m, int amplitude)
{
    int phase = race_mod(dist_m, period_m);
    int half = period_m / 2;
    if (phase < half)
        return -amplitude + 2 * amplitude * phase / half;
    return amplitude - 2 * amplitude * (phase - half) / half;
}

static int race_center_offset(int dist)
{
    int dist_m = dist / 1000;
    return race_triangle(dist_m, 1500, 8500) +
           race_triangle(dist_m + 310, 640, 4200);
}

static int race_score(const RaceState *state)
{
    return state->dist / 10000 + state->bonus;
}

static void race_draw_car(int cx, int top_y, int color, int oncoming, int player)
{
    int row;
    int col;
    for (row = 0; row < 4; row++) {
        for (col = -2; col <= 2; col++) {
            char ch = '#';
            int fg = TG_BLACK;
            int bg = color;
            if (col == -2 || col == 2) {
                if (row == 0 || row == 3) {
                    ch = 'o';
                    fg = TG_BWHITE;
                    bg = TG_BLACK;
                } else {
                    ch = '|';
                }
            } else if (row == 1 || row == 2) {
                ch = '=';
                fg = TG_BCYAN;
                bg = TG_BLUE;
                if (col == 0)
                    ch = player ? '@' : '#';
            } else if ((oncoming && row == 3) || (!oncoming && row == 0)) {
                ch = '*';
                fg = TG_BYELLOW;
                bg = color;
            }
            tg_put(cx + col, top_y + row, ch, fg, bg);
        }
    }
}

static void race_draw(RaceState *state)
{
    char right[64];
    int y;
    int center_now = race_center_offset(state->dist);
    int bottom_row = tg_height() - 2;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "Score %d   Best %d", race_score(state),
             tg_score_get("racing"));
    tg_header("TURBO RACER", right);
    for (y = state->top_row; y <= bottom_row; y++) {
        int ahead_m = (state->player_row - y) * 5;
        int row_dist = state->dist + ahead_m * 1000;
        int road_center = state->view_cx - state->rel_x / 1000 +
            (race_center_offset(row_dist) - center_now) / 1000;
        int segment = race_mod(row_dist / 10000, 2);
        int x;
        int shake = state->shake > 0 ? ((y + state->shake) % 2 == 0 ? 1 : -1) : 0;
        for (x = 0; x < tg_width(); x++) {
            int rel = x - road_center + shake;
            char ch = ' ';
            int fg = TG_WHITE;
            int bg = TG_GREEN;
            if (segment == 0)
                bg = TG_GREEN;
            else
                bg = TG_BLACK;
            if (bg == TG_BLACK) {
                fg = TG_GREEN;
                ch = ((x * 13 + row_dist / 10000 * 7) % 23 == 0) ? '.' : ' ';
            } else {
                fg = TG_BGREEN;
                ch = ((x * 11 + row_dist / 10000 * 5) % 29 == 0) ? ',' : ' ';
            }
            if (race_abs(rel) <= RACE_ROAD_HALF / 1000) {
                bg = TG_BBLACK;
                fg = TG_WHITE;
                ch = ' ';
                if (race_abs(rel) == RACE_ROAD_HALF / 1000) {
                    bg = segment == 0 ? TG_BRED : TG_BWHITE;
                    ch = '#';
                    fg = bg;
                } else if (rel == 0) {
                    if (race_mod(row_dist / 1000, 12) < 6) {
                        ch = '|';
                        fg = TG_BYELLOW;
                    }
                } else if (rel == -9 || rel == 9) {
                    if (race_mod(row_dist / 1000, 12) < 6) {
                        ch = ':';
                        fg = TG_BWHITE;
                    }
                }
            }
            if (tg_width() >= 104 && x >= tg_width() - 34) {
                bg = TG_BLACK;
                ch = ' ';
            }
            tg_put(x, y, ch, fg, bg);
        }
        {
            int side;
            for (side = -1; side <= 1; side += 2) {
                int tree_seed = race_mod(row_dist / 15000 * 37 + side * 101, 997);
                if (tree_seed % 5 == 0 && race_mod(row_dist / 1000, 15) == 0) {
                    int tree_x = road_center + side * (23 + tree_seed % 12);
                    if (tg_width() < 104 || tree_x < tg_width() - 36) {
                        tg_put(tree_x, y, 'Y', TG_BGREEN, TG_BLACK);
                        tg_put(tree_x - 1, y, '*', TG_GREEN, TG_BLACK);
                        tg_put(tree_x + 1, y, '*', TG_GREEN, TG_BLACK);
                    }
                }
            }
        }
    }
    {
        int drawn;
        for (drawn = 0; drawn < RACE_MAX_TRAFFIC; drawn++) {
            int best = -1;
            int best_ahead = -1000000000;
            int i;
            for (i = 0; i < RACE_MAX_TRAFFIC; i++) {
                int ahead;
                if (state->traffic[i].active != 1)
                    continue;
                ahead = state->traffic[i].dist - state->dist;
                if (ahead > best_ahead && ahead <= (state->player_row - state->top_row + 6) * 5000) {
                    best = i;
                    best_ahead = ahead;
                }
            }
            if (best < 0)
                break;
            {
                const RaceCar *car = &state->traffic[best];
                int ahead_m = (car->dist - state->dist) / 1000;
                int car_row = state->player_row - ahead_m / 5;
                int road_center = state->view_cx - state->rel_x / 1000 +
                    (race_center_offset(car->dist) - center_now) / 1000;
                int car_x = road_center + car->lane / 1000;
                race_draw_car(car_x, car_row - 3, car->color, car->oncoming, 0);
                state->traffic[best].active = 2;
            }
        }
        {
            int i;
            for (i = 0; i < RACE_MAX_TRAFFIC; i++) {
                if (state->traffic[i].active == 2)
                    state->traffic[i].active = 1;
            }
        }
    }
    if (state->invulnerable == 0 || (state->invulnerable / 4) % 2 == 0)
        race_draw_car(state->view_cx, state->player_row - 3, TG_BCYAN, 0, 1);
    if (tg_width() >= 104) {
        int panel_x = tg_width() - 32;
        int panel_y = 3;
        int kmh = state->speed * 36 / 10000;
        int bar;
        int i;
        tg_box(panel_x - 2, 2, 32, 30, TG_BBLUE, TG_BLACK, "DASHBOARD");
        tg_text(panel_x, panel_y + 1, "SPEED", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 2, TG_BWHITE, TG_BLACK, "%3d km/h", kmh);
        bar = kmh / 6;
        if (bar > 26)
            bar = 26;
        for (i = 0; i < 26; i++)
            tg_put(panel_x + i, panel_y + 4, i < bar ? '#' : '-',
                   i < bar ? (kmh > 150 ? TG_BRED : TG_BGREEN) : TG_BBLACK,
                   TG_BLACK);
        tg_text(panel_x, panel_y + 6, "DISTANCE", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 7, TG_BWHITE, TG_BLACK, "%d.%02d km",
                 state->dist / 1000000, (state->dist / 10000) % 100);
        tg_text(panel_x, panel_y + 9, "SCORE", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 10, TG_BWHITE, TG_BLACK, "%d",
                 race_score(state));
        tg_text(panel_x, panel_y + 12, "BEST", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 13, TG_BWHITE, TG_BLACK, "%d",
                 tg_score_get("racing"));
        tg_text(panel_x, panel_y + 15, "LEVEL", TG_BCYAN, TG_BLACK);
        tg_textf(panel_x, panel_y + 16, TG_BWHITE, TG_BLACK, "%d", state->level);
        tg_text(panel_x, panel_y + 18, "LIVES", TG_BCYAN, TG_BLACK);
        for (i = 0; i < state->lives; i++)
            tg_text(panel_x + i * 7, panel_y + 19, "[==]", TG_BCYAN, TG_BLACK);
        tg_text(panel_x, panel_y + 22, "Near misses earn +50.", TG_WHITE, TG_BLACK);
        tg_text(panel_x, panel_y + 23, "Grass slows you down.", TG_WHITE, TG_BLACK);
        tg_text(panel_x, panel_y + 24, "Watch oncoming lanes!", TG_BYELLOW, TG_BLACK);
        if (state->message_timer > 0)
            tg_text(panel_x, panel_y + 26, state->message, TG_BYELLOW, TG_BLACK);
    } else {
        tg_textf(2, 1, TG_BWHITE, TG_BLACK,
                 "%d km/h   %d m   Lives %d   Level %d",
                 state->speed * 36 / 10000, state->dist / 1000,
                 state->lives, state->level);
        if (state->message_timer > 0)
            tg_center(2, state->message, TG_BYELLOW, TG_BLACK);
    }
    tg_footer("Left/Right: steer   Up: accelerate   Down: brake   p: pause   q: quit");
    tg_present();
}

static void race_spawn(RaceState *state)
{
    static const int lanes[4] = {-12000, -6000, 6000, 12000};
    static const int colors[6] = {TG_BRED, TG_BYELLOW, TG_BMAGENTA,
                                  TG_BWHITE, TG_BGREEN, TG_RED};
    int i;
    int lane = lanes[tg_rand(4)];
    int spawn_dist = state->dist + 230000;
    for (i = 0; i < RACE_MAX_TRAFFIC; i++) {
        if (state->traffic[i].active && state->traffic[i].lane == lane &&
            race_abs(state->traffic[i].dist - spawn_dist) < 35000)
            return;
    }
    for (i = 0; i < RACE_MAX_TRAFFIC; i++) {
        if (!state->traffic[i].active) {
            RaceCar *car = &state->traffic[i];
            car->active = 1;
            car->dist = spawn_dist;
            car->lane = lane;
            car->oncoming = lane < 0;
            if (car->oncoming)
                car->speed = 15000 + tg_rand(9000) + state->level * 500;
            else
                car->speed = 12000 + tg_rand(10000) + state->level * 400;
            car->color = colors[tg_rand(6)];
            car->counted = 0;
            return;
        }
    }
}

static int race_crash(RaceState *state, const char *message)
{
    race_draw(state);
    tg_put(state->view_cx, state->player_row - 2, 'X', TG_BRED, TG_BLACK);
    tg_center(state->top_row + 2, message, TG_BRED, TG_BLACK);
    tg_present();
    state->lives--;
    if (!race_wait(950))
        return -1;
    if (state->lives <= 0)
        return 0;
    state->speed = 9000;
    state->rel_x = 6000;
    state->invulnerable = 80;
    state->shake = 0;
    return 1;
}

int game_racing(void)
{
    for (;;) {
        RaceState state;
        int outcome = 0;
        memset(&state, 0, sizeof(state));
        state.view_cx = tg_width() >= 104 ? (tg_width() - 36) / 2 : tg_width() / 2;
        state.top_row = 1;
        state.player_row = tg_height() - 5;
        if (state.player_row < 12)
            state.player_row = tg_height() - 3;
        state.speed = 17000;
        state.rel_x = 6000;
        state.lives = 3;
        state.level = 1;
        state.next_spawn = 120000;
        state.invulnerable = 30;
        race_draw(&state);
        tg_center(state.top_row + 3, "GET READY!", TG_BYELLOW, TG_BLACK);
        tg_present();
        if (!race_wait(800))
            return 0;
        while (outcome == 0) {
            long deadline;
            int prev_center = race_center_offset(state.dist);
            int max_speed;
            int i;
            race_draw(&state);
            deadline = tg_now_ms() + 33;
            for (;;) {
                long left = deadline - tg_now_ms();
                int key;
                if (left <= 0)
                    break;
                key = tg_read_key((int)left);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("racing", race_score(&state));
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (!race_pause()) {
                        tg_score_set("racing", race_score(&state));
                        return 0;
                    }
                    break;
                }
                if (key == TG_KEY_UP || key == 'w' || key == 'W')
                    state.throttle_timer = 8;
                else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
                    state.brake_timer = 8;
                else if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
                    state.steer_dir = -1;
                    state.steer_timer = 6;
                } else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
                    state.steer_dir = 1;
                    state.steer_timer = 6;
                }
            }
            state.level = 1 + state.dist / 1500000;
            max_speed = 43000 + state.level * 2500;
            if (max_speed > 58000)
                max_speed = 58000;
            if (state.throttle_timer > 0) {
                state.speed += 10500 * 33 / 1000;
                state.throttle_timer--;
            } else if (state.brake_timer > 0) {
                state.speed -= 19000 * 33 / 1000;
                state.brake_timer--;
            } else if (state.speed > 17500) {
                state.speed -= 2600 * 33 / 1000;
            } else if (state.speed < 17500) {
                state.speed += 3200 * 33 / 1000;
            }
            if (race_abs(state.rel_x) > 14800) {
                state.speed -= 9000 * 33 / 1000;
                state.shake = 6;
            } else if (state.shake > 0) {
                state.shake--;
            }
            if (state.speed < 3500)
                state.speed = 3500;
            if (state.speed > max_speed)
                state.speed = max_speed;
            if (state.steer_timer > 0) {
                int steer_speed = 9000 + state.speed / 3;
                state.rel_x += state.steer_dir * steer_speed * 33 / 1000;
                state.steer_timer--;
            }
            state.dist += state.speed * 33 / 1000;
            state.rel_x -= race_center_offset(state.dist) - prev_center;
            if (state.invulnerable > 0)
                state.invulnerable--;
            if (state.message_timer > 0)
                state.message_timer--;
            if (state.dist >= state.next_spawn) {
                int interval = 105000 - state.level * 7000;
                if (interval < 48000)
                    interval = 48000;
                race_spawn(&state);
                state.next_spawn = state.dist + interval + tg_rand(35000);
            }
            for (i = 0; i < RACE_MAX_TRAFFIC; i++) {
                RaceCar *car = &state.traffic[i];
                int prev_ahead;
                int ahead;
                if (!car->active)
                    continue;
                prev_ahead = car->dist - (state.dist - state.speed * 33 / 1000);
                if (car->oncoming)
                    car->dist -= car->speed * 33 / 1000;
                else
                    car->dist += car->speed * 33 / 1000;
                ahead = car->dist - state.dist;
                if (ahead < -45000 || ahead > 420000) {
                    car->active = 0;
                    continue;
                }
                if (!car->counted && prev_ahead > 0 && ahead <= 0) {
                    int lateral = race_abs(car->lane - state.rel_x);
                    car->counted = 1;
                    if (lateral >= 4600 && lateral < 8200) {
                        state.bonus += 50;
                        snprintf(state.message, sizeof(state.message),
                                 "NEAR MISS +50");
                        state.message_timer = 70;
                    }
                }
                if (state.invulnerable == 0 && race_abs(ahead) < 8500 &&
                    race_abs(car->lane - state.rel_x) < 4600) {
                    int result;
                    car->active = 0;
                    result = race_crash(&state, "CRASH!");
                    if (result < 0) {
                        tg_score_set("racing", race_score(&state));
                        return 0;
                    }
                    if (result == 0)
                        outcome = 1;
                    break;
                }
            }
            if (outcome == 0 && race_abs(state.rel_x) > 21500) {
                int result;
                state.rel_x = state.rel_x > 0 ? 19500 : -19500;
                if (state.invulnerable == 0 && state.speed > 24000) {
                    result = race_crash(&state, "HIT THE BARRIER!");
                    if (result < 0) {
                        tg_score_set("racing", race_score(&state));
                        return 0;
                    }
                    if (result == 0)
                        outcome = 1;
                } else {
                    state.speed = state.speed / 2;
                    if (state.speed < 6000)
                        state.speed = 6000;
                    state.invulnerable = 30;
                }
            }
        }
        tg_score_set("racing", race_score(&state));
        {
            char line1[96];
            char line2[96];
            snprintf(line1, sizeof(line1),
                     "Distance: %d.%02d km    Score: %d",
                     state.dist / 1000000, (state.dist / 10000) % 100,
                     race_score(&state));
            snprintf(line2, sizeof(line2), "Best score: %d",
                     tg_score_get("racing"));
            if (!tg_end_screen("OUT OF LIVES", line1, line2, TG_BCYAN))
                return 0;
        }
    }
}

static int flap_pause(void)
{
    int width = 34;
    int height = 7;
    int x = (tg_width() - width) / 2;
    int y = (tg_height() - height) / 2;
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BYELLOW, TG_BLACK, NULL);
    tg_center(y + 2, "PAUSED", TG_BYELLOW, TG_BLACK);
    tg_center(y + 4, "p: resume    q: quit", TG_WHITE, TG_BLACK);
    tg_present();
    for (;;) {
        int key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == 'p' || key == 'P' || key == TG_KEY_ENTER || key == ' ')
            return 1;
    }
}

static int flap_wait(int ms)
{
    long deadline = tg_now_ms() + ms;
    for (;;) {
        long left = deadline - tg_now_ms();
        int key;
        if (left <= 0)
            return 1;
        key = tg_read_key((int)left);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_NONE)
            return 1;
    }
}

static int flap_mod(int value, int range)
{
    int result = value % range;
    return result < 0 ? result + range : result;
}

#define FLAP_MAX_PIPES 6
#define FLAP_PIPE_W 6

typedef struct {
    int x;
    int gap_y;
    int scored;
} FlapPipe;

typedef struct {
    int arena_x;
    int arena_y;
    int arena_w;
    int arena_h;
    int bird_x;
    int bird_y;
    int velocity;
    int score;
    int speed;
    int started;
    int dead;
    int frame;
    int ground_scroll;
    FlapPipe pipes[FLAP_MAX_PIPES];
} FlapState;

static int flap_gap_size(const FlapState *state)
{
    int gap = 10 - state->score / 8;
    if (gap < 7)
        gap = 7;
    if (gap > state->arena_h - 8)
        gap = state->arena_h - 8;
    return gap;
}

static int flap_random_gap_y(const FlapState *state)
{
    int gap = flap_gap_size(state);
    int range = state->arena_h - 4 - gap;
    if (range < 1)
        range = 1;
    return 2 + tg_rand(range);
}

static void flap_reset(FlapState *state)
{
    int i;
    state->bird_y = state->arena_h / 2 * 1000;
    state->velocity = 0;
    state->score = 0;
    state->speed = 12500;
    state->started = 0;
    state->dead = 0;
    state->frame = 0;
    state->ground_scroll = 0;
    for (i = 0; i < FLAP_MAX_PIPES; i++) {
        state->pipes[i].x = (state->arena_w + 18 + i * 36) * 1000;
        state->pipes[i].gap_y = flap_random_gap_y(state);
        state->pipes[i].scored = 0;
    }
}

static void flap_draw(const FlapState *state)
{
    char right[64];
    int x;
    int y;
    int i;
    int gap = flap_gap_size(state);
    int ground_y = state->arena_y + state->arena_h - 2;
    tg_clear(TG_WHITE, TG_BLACK);
    snprintf(right, sizeof(right), "Score %d   Best %d", state->score,
             tg_score_get("flappy"));
    tg_header("FLAPPY BIRD", right);
    for (y = 0; y < state->arena_h - 2; y++) {
        int bg = y < state->arena_h / 3 ? TG_BLUE : TG_BLACK;
        if (y >= state->arena_h * 2 / 3)
            bg = TG_BLACK;
        for (x = 0; x < state->arena_w; x++) {
            char ch = ' ';
            int fg = TG_BWHITE;
            int star_seed = flap_mod(x * 31 + y * 57, 211);
            if (bg == TG_BLACK && star_seed == 0)
                ch = '.';
            if (y > state->arena_h - 9) {
                int hill = flap_mod(x + state->ground_scroll / 3000, 24);
                int hill_top = state->arena_h - 4 - (hill < 12 ? hill / 3 : (23 - hill) / 3);
                if (y >= hill_top) {
                    bg = TG_GREEN;
                    fg = TG_BGREEN;
                    ch = y == hill_top ? '^' : ' ';
                }
            }
            tg_put(state->arena_x + x, state->arena_y + y, ch, fg, bg);
        }
    }
    for (i = 0; i < 7; i++) {
        int cloud_x = flap_mod(i * 29 + 8 - state->frame / 14, state->arena_w + 16) - 8;
        int cloud_y = 2 + (i * 5) % (state->arena_h / 3 + 1);
        tg_text(state->arena_x + cloud_x, state->arena_y + cloud_y,
                "  _  ", TG_BWHITE, TG_BLUE);
        tg_text(state->arena_x + cloud_x, state->arena_y + cloud_y + 1,
                " (___)", TG_BWHITE, TG_BLUE);
    }
    for (i = 0; i < FLAP_MAX_PIPES; i++) {
        int pipe_x = state->pipes[i].x / 1000;
        int gap_top = state->pipes[i].gap_y;
        int gap_bottom = gap_top + gap;
        int col;
        if (pipe_x + FLAP_PIPE_W < 0 || pipe_x >= state->arena_w)
            continue;
        for (y = 0; y < state->arena_h - 2; y++) {
            int in_gap = y >= gap_top && y < gap_bottom;
            int cap = y == gap_top - 1 || y == gap_bottom;
            if (in_gap)
                continue;
            for (col = 0; col < FLAP_PIPE_W; col++) {
                char ch = '#';
                int bg = TG_GREEN;
                int fg = TG_BGREEN;
                if (cap) {
                    bg = TG_BGREEN;
                    fg = TG_BLACK;
                    ch = '=';
                } else if (col == 0 || col == FLAP_PIPE_W - 1) {
                    ch = '|';
                    fg = TG_BLACK;
                } else if (col == 2) {
                    ch = ':';
                }
                tg_put(state->arena_x + pipe_x + col, state->arena_y + y,
                       ch, fg, bg);
            }
        }
    }
    for (x = 0; x < state->arena_w; x++) {
        int stripe = flap_mod(x + state->ground_scroll / 1000, 6);
        tg_put(state->arena_x + x, ground_y, stripe < 3 ? '=' : '-',
               TG_BYELLOW, TG_YELLOW);
        tg_put(state->arena_x + x, ground_y + 1, stripe < 3 ? '/' : ' ',
               TG_BLACK, TG_YELLOW);
    }
    tg_box(state->arena_x - 1, state->arena_y - 1, state->arena_w + 2,
           state->arena_h + 2, TG_BCYAN, TG_BLACK, NULL);
    {
        int bird_cell_y = (state->bird_y + 500) / 1000;
        char wing = (state->frame / 4) % 2 == 0 ? '^' : 'v';
        if (state->dead) {
            tg_text(state->arena_x + state->bird_x,
                    state->arena_y + bird_cell_y, "x@", TG_BRED, TG_BLACK);
        } else if (state->velocity < -5000) {
            tg_put(state->arena_x + state->bird_x, state->arena_y + bird_cell_y,
                   wing, TG_BYELLOW, TG_BLACK);
            tg_text(state->arena_x + state->bird_x + 1,
                    state->arena_y + bird_cell_y, "@>", TG_BYELLOW, TG_BLACK);
        } else if (state->velocity > 9000) {
            tg_text(state->arena_x + state->bird_x,
                    state->arena_y + bird_cell_y, "v@>", TG_BYELLOW, TG_BLACK);
        } else {
            tg_put(state->arena_x + state->bird_x, state->arena_y + bird_cell_y,
                   wing, TG_BYELLOW, TG_BLACK);
            tg_text(state->arena_x + state->bird_x + 1,
                    state->arena_y + bird_cell_y, "@>", TG_BYELLOW, TG_BLACK);
        }
    }
    tg_textf(state->arena_x + state->arena_w / 2 - 2, state->arena_y + 1,
             TG_BWHITE, TG_BLACK, " %d ", state->score);
    if (!state->started) {
        tg_center(state->arena_y + state->arena_h / 2 - 4,
                  "Press SPACE to flap!", TG_BYELLOW, TG_BLACK);
        tg_center(state->arena_y + state->arena_h / 2 - 2,
                  "Fly through the gaps in the pipes.", TG_WHITE, TG_BLACK);
    }
    tg_footer("SPACE / Up: flap    p: pause    q: quit");
    tg_present();
}

int game_flappy(void)
{
    for (;;) {
        FlapState state;
        int outcome = 0;
        memset(&state, 0, sizeof(state));
        state.arena_w = tg_width() - 8;
        if (state.arena_w > 100)
            state.arena_w = 100;
        if (state.arena_w < 36)
            state.arena_w = tg_width() - 2;
        state.arena_h = tg_height() - 7;
        if (state.arena_h > 40)
            state.arena_h = 40;
        if (state.arena_h < 18)
            state.arena_h = tg_height() - 4;
        state.arena_x = (tg_width() - state.arena_w) / 2;
        state.arena_y = (tg_height() - state.arena_h) / 2;
        if (state.arena_y < 2)
            state.arena_y = 2;
        state.bird_x = state.arena_w / 4;
        flap_reset(&state);
        while (outcome == 0) {
            long deadline;
            int flap = 0;
            flap_draw(&state);
            deadline = tg_now_ms() + 33;
            for (;;) {
                long left = deadline - tg_now_ms();
                int key;
                if (left <= 0)
                    break;
                key = tg_read_key((int)left);
                if (key == TG_KEY_NONE)
                    break;
                if (tg_is_quit(key)) {
                    tg_score_set("flappy", state.score);
                    return 0;
                }
                if (key == 'p' || key == 'P') {
                    if (!flap_pause()) {
                        tg_score_set("flappy", state.score);
                        return 0;
                    }
                    break;
                }
                if (key == ' ' || key == TG_KEY_UP || key == 'w' || key == 'W')
                    flap = 1;
            }
            state.frame++;
            if (!state.started) {
                int bob = flap_mod(state.frame, 40);
                int offset = bob < 20 ? bob - 10 : 30 - bob;
                state.bird_y = state.arena_h / 2 * 1000 + offset * 45;
                if (flap) {
                    state.started = 1;
                    state.velocity = -14800;
                }
                continue;
            }
            if (flap && !state.dead)
                state.velocity = -14800;
            state.velocity += 46000 * 33 / 1000;
            if (state.velocity > 21500)
                state.velocity = 21500;
            state.bird_y += state.velocity * 33 / 1000;
            if (state.bird_y < 0) {
                state.bird_y = 0;
                if (state.velocity < 0)
                    state.velocity = 0;
            }
            if (!state.dead) {
                int i;
                int gap = flap_gap_size(&state);
                int bird_cell_y = (state.bird_y + 500) / 1000;
                state.ground_scroll += state.speed * 33 / 1000;
                for (i = 0; i < FLAP_MAX_PIPES; i++) {
                    FlapPipe *pipe = &state.pipes[i];
                    pipe->x -= state.speed * 33 / 1000;
                    if (!pipe->scored && pipe->x + FLAP_PIPE_W * 1000 <
                        state.bird_x * 1000) {
                        pipe->scored = 1;
                        state.score++;
                        state.speed += 160;
                        if (state.speed > 22500)
                            state.speed = 22500;
                    }
                    if (pipe->x + FLAP_PIPE_W * 1000 < -2000) {
                        int j;
                        int farthest = 0;
                        for (j = 0; j < FLAP_MAX_PIPES; j++) {
                            if (state.pipes[j].x > farthest)
                                farthest = state.pipes[j].x;
                        }
                        pipe->x = farthest + 36000;
                        pipe->gap_y = flap_random_gap_y(&state);
                        pipe->scored = 0;
                    }
                    {
                        int pipe_cell_x = pipe->x / 1000;
                        if (state.bird_x + 2 >= pipe_cell_x &&
                            state.bird_x <= pipe_cell_x + FLAP_PIPE_W - 1 &&
                            (bird_cell_y < pipe->gap_y ||
                             bird_cell_y >= pipe->gap_y + gap)) {
                            state.dead = 1;
                            if (state.velocity < 0)
                                state.velocity = 0;
                        }
                    }
                }
            }
            if (state.bird_y >= (state.arena_h - 3) * 1000) {
                state.bird_y = (state.arena_h - 3) * 1000;
                state.dead = 1;
                flap_draw(&state);
                tg_center(state.arena_y + state.arena_h / 2 - 4,
                          "CRASH!", TG_BRED, TG_BLACK);
                tg_present();
                if (!flap_wait(850)) {
                    tg_score_set("flappy", state.score);
                    return 0;
                }
                outcome = 1;
            }
        }
        tg_score_set("flappy", state.score);
        {
            char line1[96];
            char line2[96];
            const char *medal = "No medal yet - keep flapping!";
            if (state.score >= 40)
                medal = "Platinum medal!";
            else if (state.score >= 30)
                medal = "Gold medal!";
            else if (state.score >= 20)
                medal = "Silver medal!";
            else if (state.score >= 10)
                medal = "Bronze medal!";
            snprintf(line1, sizeof(line1), "Score: %d    Best score: %d",
                     state.score, tg_score_get("flappy"));
            snprintf(line2, sizeof(line2), "%s", medal);
            if (!tg_end_screen("GAME OVER", line1, line2, TG_BYELLOW))
                return 0;
        }
    }
}
