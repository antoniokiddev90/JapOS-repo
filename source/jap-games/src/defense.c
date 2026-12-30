#include <errno.h>
#include <math.h>
#include <string.h>
#include "common.h"

#define WIN_W 800
#define WIN_H 592
#define HUD_H 64
#define BAR_H 48
#define COLS 20
#define ROWS 12
#define CELL 40
#define MAX_TOWERS 64
#define MAX_ENEMIES 96
#define MAX_SHOTS 192
#define WAVES 10

#define ST_READY 0
#define ST_PLAY 1
#define ST_PAUSED 2
#define ST_WIN 3
#define ST_OVER 4

struct tower {
    int gx;
    int gy;
    int type;
    int level;
    float cooldown;
    float angle;
};

struct enemy {
    float x;
    float y;
    float hp;
    float max_hp;
    float speed;
    float slow_until;
    float traveled;
    int waypoint;
    int kind;
    int reward;
    int leak;
    int alive;
};

struct shot {
    float x;
    float y;
    int target;
    float damage;
    int type;
    int alive;
};

static const int tower_cost[3] = {50, 100, 75};
static const float tower_range[3] = {118.0f, 108.0f, 102.0f};
static const float tower_damage[3] = {13.0f, 36.0f, 5.0f};
static const float tower_rate[3] = {2.2f, 0.65f, 1.6f};
static const char *tower_name[3] = {"Arrow", "Cannon", "Frost"};
static const int path_x[6] = {-1, 14, 14, 5, 5, 20};
static const int path_y[6] = {2, 2, 6, 6, 9, 9};

static gui_t *gui;
static int win;
static int state;
static int money;
static int lives;
static int wave;
static int score;
static int kills;
static int leaked;
static int wave_active;
static int to_spawn;
static float spawn_timer;
static float game_time;
static int speed_mult;
static int selected_type;
static int selected_tower;
static int hover_gx;
static int hover_gy;
static struct tower towers[MAX_TOWERS];
static int tower_count;
static struct enemy enemies[MAX_ENEMIES];
static struct shot shots[MAX_SHOTS];

static float cell_cx(int gx) { return (float)(gx * CELL + CELL / 2); }
static float cell_cy(int gy) { return (float)(gy * CELL + CELL / 2); }

static int on_path(int gx, int gy) {
    int i;
    for (i = 0; i < 5; i++) {
        int x0 = path_x[i];
        int y0 = path_y[i];
        int x1 = path_x[i + 1];
        int y1 = path_y[i + 1];
        int lo;
        int hi;
        if (y0 == y1 && gy == y0) {
            lo = x0 < x1 ? x0 : x1;
            hi = x0 < x1 ? x1 : x0;
            if (gx >= lo && gx <= hi) return 1;
        }
        if (x0 == x1 && gx == x0) {
            lo = y0 < y1 ? y0 : y1;
            hi = y0 < y1 ? y1 : y0;
            if (gy >= lo && gy <= hi) return 1;
        }
    }
    return 0;
}

static int tower_at(int gx, int gy) {
    int i;
    for (i = 0; i < tower_count; i++)
        if (towers[i].gx == gx && towers[i].gy == gy) return i;
    return -1;
}

static int can_build(int gx, int gy) {
    if (gx < 0 || gx >= COLS || gy < 0 || gy >= ROWS) return 0;
    if (on_path(gx, gy)) return 0;
    return tower_at(gx, gy) < 0;
}

static int build_tower(int gx, int gy, int type) {
    struct tower *t;
    if (!can_build(gx, gy) || tower_count >= MAX_TOWERS) return 0;
    if (money < tower_cost[type]) return 0;
    money -= tower_cost[type];
    t = &towers[tower_count++];
    t->gx = gx;
    t->gy = gy;
    t->type = type;
    t->level = 1;
    t->cooldown = 0.0f;
    t->angle = 0.0f;
    jg_beep("jap-defense", 440.0, 50);
    return 1;
}

static int upgrade_cost(const struct tower *t) {
    return tower_cost[t->type] * 3 / 5 * t->level;
}

static int upgrade_tower(int index) {
    struct tower *t;
    if (index < 0 || index >= tower_count) return 0;
    t = &towers[index];
    if (t->level >= 3 || money < upgrade_cost(t)) return 0;
    money -= upgrade_cost(t);
    t->level++;
    jg_beep("jap-defense", 760.0, 60);
    return 1;
}

static void sell_tower(int index) {
    int i;
    if (index < 0 || index >= tower_count) return;
    money += tower_cost[towers[index].type] * 7 / 10 * towers[index].level;
    for (i = index; i + 1 < tower_count; i++) towers[i] = towers[i + 1];
    tower_count--;
    selected_tower = -1;
    jg_beep("jap-defense", 330.0, 50);
}

static void reset_game(void) {
    money = 170;
    lives = 20;
    wave = 0;
    score = 0;
    kills = 0;
    leaked = 0;
    wave_active = 0;
    to_spawn = 0;
    spawn_timer = 0.0f;
    game_time = 0.0f;
    speed_mult = 1;
    selected_type = 0;
    selected_tower = -1;
    hover_gx = -1;
    hover_gy = -1;
    tower_count = 0;
    memset(enemies, 0, sizeof(enemies));
    memset(shots, 0, sizeof(shots));
    state = ST_READY;
}

static void start_wave(void) {
    if (wave_active || wave >= WAVES) return;
    if (state == ST_READY) state = ST_PLAY;
    if (state != ST_PLAY) return;
    wave++;
    wave_active = 1;
    to_spawn = 6 + wave * 2;
    if (wave == WAVES) to_spawn += 4;
    spawn_timer = 0.2f;
    jg_beep("jap-defense", 587.0, 80);
}

static void spawn_enemy(void) {
    int i;
    int spawned_total = 6 + wave * 2 + (wave == WAVES ? 4 : 0) - to_spawn;
    for (i = 0; i < MAX_ENEMIES; i++) {
        struct enemy *e = &enemies[i];
        float scale;
        if (e->alive) continue;
        memset(e, 0, sizeof(*e));
        e->alive = 1;
        e->x = cell_cx(path_x[0]);
        e->y = cell_cy(path_y[0]);
        e->waypoint = 1;
        scale = 1.0f + 0.44f * (float)(wave - 1);
        e->kind = 0;
        e->max_hp = 30.0f * scale;
        e->speed = 38.0f;
        e->reward = 5;
        e->leak = 1;
        if (wave >= 3 && spawned_total % 4 == 3) {
            e->kind = 1;
            e->max_hp *= 0.62f;
            e->speed = 62.0f;
            e->reward = 7;
        }
        if (wave >= 5 && spawned_total % 7 == 6) {
            e->kind = 2;
            e->max_hp *= 3.4f;
            e->speed = 27.0f;
            e->reward = 14;
            e->leak = 2;
        }
        if (wave == WAVES && to_spawn == 1) {
            e->kind = 3;
            e->max_hp = 30.0f * scale * 22.0f;
            e->speed = 24.0f;
            e->reward = 150;
            e->leak = 10;
        }
        e->hp = e->max_hp;
        to_spawn--;
        return;
    }
}

static void damage_enemy(int index, float damage, int type) {
    struct enemy *e = &enemies[index];
    if (!e->alive) return;
    e->hp -= damage;
    if (type == 2) e->slow_until = game_time + 1.3f;
    if (e->hp <= 0.0f) {
        e->alive = 0;
        kills++;
        money += e->reward;
        score += e->reward * 10 + wave * 5;
        if (e->kind == 3) jg_beep("jap-defense", 196.0, 120);
    }
}

static void fire_shot(struct tower *t, int target, float damage) {
    int i;
    for (i = 0; i < MAX_SHOTS; i++) {
        if (shots[i].alive) continue;
        shots[i].alive = 1;
        shots[i].x = cell_cx(t->gx);
        shots[i].y = cell_cy(t->gy);
        shots[i].target = target;
        shots[i].damage = damage;
        shots[i].type = t->type;
        return;
    }
}

static int enemies_alive(void) {
    int i;
    int n = 0;
    for (i = 0; i < MAX_ENEMIES; i++)
        if (enemies[i].alive) n++;
    return n;
}

static void update(float dt) {
    int i;
    int j;
    if (state != ST_PLAY) return;
    dt *= (float)speed_mult;
    game_time += dt;
    if (wave_active && to_spawn > 0) {
        spawn_timer -= dt;
        if (spawn_timer <= 0.0f) {
            spawn_enemy();
            spawn_timer = wave >= 7 ? 0.62f : 0.8f;
        }
    }
    for (i = 0; i < MAX_ENEMIES; i++) {
        struct enemy *e = &enemies[i];
        float tx;
        float ty;
        float dx;
        float dy;
        float dist;
        float step;
        if (!e->alive) continue;
        tx = cell_cx(path_x[e->waypoint]);
        ty = cell_cy(path_y[e->waypoint]);
        dx = tx - e->x;
        dy = ty - e->y;
        dist = sqrtf(dx * dx + dy * dy);
        step = e->speed * dt;
        if (game_time < e->slow_until) step *= 0.52f;
        if (dist <= step) {
            e->x = tx;
            e->y = ty;
            e->traveled += dist;
            e->waypoint++;
            if (e->waypoint >= 6) {
                e->alive = 0;
                leaked++;
                lives -= e->leak;
                jg_beep("jap-defense", 147.0, 110);
                if (lives <= 0) {
                    lives = 0;
                    state = ST_OVER;
                    return;
                }
            }
        } else {
            e->x += dx / dist * step;
            e->y += dy / dist * step;
            e->traveled += step;
        }
    }
    for (i = 0; i < tower_count; i++) {
        struct tower *t = &towers[i];
        float range = tower_range[t->type] + (float)(t->level - 1) * 12.0f;
        int best = -1;
        float best_traveled = -1.0f;
        t->cooldown -= dt;
        for (j = 0; j < MAX_ENEMIES; j++) {
            float dx;
            float dy;
            if (!enemies[j].alive) continue;
            dx = enemies[j].x - cell_cx(t->gx);
            dy = enemies[j].y - cell_cy(t->gy);
            if (dx * dx + dy * dy <= range * range &&
                enemies[j].traveled > best_traveled) {
                best = j;
                best_traveled = enemies[j].traveled;
            }
        }
        if (best >= 0) {
            t->angle = atan2f(enemies[best].y - cell_cy(t->gy),
                              enemies[best].x - cell_cx(t->gx));
            if (t->cooldown <= 0.0f) {
                float damage = tower_damage[t->type] *
                               (1.0f + 0.65f * (float)(t->level - 1));
                fire_shot(t, best, damage);
                t->cooldown = 1.0f / tower_rate[t->type];
                if (t->type == 1) jg_beep("jap-defense", 110.0, 45);
            }
        }
    }
    for (i = 0; i < MAX_SHOTS; i++) {
        struct shot *s = &shots[i];
        struct enemy *e;
        float dx;
        float dy;
        float dist;
        float step = 340.0f * dt;
        if (!s->alive) continue;
        e = &enemies[s->target];
        if (!e->alive) {
            s->alive = 0;
            continue;
        }
        dx = e->x - s->x;
        dy = e->y - s->y;
        dist = sqrtf(dx * dx + dy * dy);
        if (dist <= step + 6.0f) {
            float ex = e->x;
            float ey = e->y;
            s->alive = 0;
            if (s->type == 1) {
                for (j = 0; j < MAX_ENEMIES; j++) {
                    float sx;
                    float sy;
                    if (!enemies[j].alive) continue;
                    sx = enemies[j].x - ex;
                    sy = enemies[j].y - ey;
                    if (sx * sx + sy * sy <= 48.0f * 48.0f)
                        damage_enemy(j, s->damage, s->type);
                }
            } else {
                damage_enemy(s->target, s->damage, s->type);
            }
        } else {
            s->x += dx / dist * step;
            s->y += dy / dist * step;
        }
    }
    if (wave_active && to_spawn == 0 && enemies_alive() == 0) {
        wave_active = 0;
        money += 18 + wave * 2;
        score += wave * 100;
        jg_beep("jap-defense", 880.0, 100);
        if (wave >= WAVES) state = ST_WIN;
    }
}

static gui_color_t tower_color(int type) {
    if (type == 0) return GUI_RGB(217, 119, 6);
    if (type == 1) return GUI_RGB(71, 85, 105);
    return GUI_RGB(56, 189, 248);
}

static void draw_tower_shape(int cx, int cy, int type, int level,
                             float angle) {
    gui_round_rect(gui, win, cx - 15, cy - 15, 30, 30, 7,
                   GUI_RGB(100, 116, 139), GUI_RGB(51, 65, 85));
    gui_circle(gui, win, cx, cy, 12, 1, tower_color(type));
    gui_line(gui, win, cx, cy, cx + (int)(cosf(angle) * 17.0f),
             cy + (int)(sinf(angle) * 17.0f), GUI_RGB(15, 23, 42));
    gui_circle(gui, win, cx, cy, 5, 1, GUI_RGB(241, 245, 249));
    if (level > 1)
        gui_text(gui, win, cx + 7, cy + 5, 1, GUI_WHITE,
                 level == 2 ? "2" : "3");
}

static void draw(void) {
    char line[160];
    int gx;
    int gy;
    int i;
    gui_clear(gui, win, GUI_RGB(34, 92, 46));
    for (gy = 0; gy < ROWS; gy++) {
        for (gx = 0; gx < COLS; gx++) {
            int x = gx * CELL;
            int y = HUD_H + gy * CELL;
            if (on_path(gx, gy)) {
                gui_fill_rect(gui, win, x, y, CELL, CELL,
                              GUI_RGB(176, 141, 96));
                gui_fill_rect(gui, win, x + 4, y + 4, CELL - 8, CELL - 8,
                              GUI_RGB(194, 160, 110));
            } else {
                gui_fill_rect(gui, win, x, y, CELL, CELL,
                              ((gx + gy) & 1) ? GUI_RGB(43, 112, 56)
                                              : GUI_RGB(38, 102, 50));
            }
        }
    }
    gui_circle(gui, win, 20, HUD_H + cell_cy(2), 17, 1,
               GUI_RGB(124, 58, 237));
    gui_circle(gui, win, 20, HUD_H + cell_cy(2), 10, 1,
               GUI_RGB(196, 181, 253));
    gui_round_rect(gui, win, WIN_W - 38, HUD_H + cell_cy(9) - 24, 36, 48, 5,
                   GUI_RGB(148, 163, 184), GUI_RGB(71, 85, 105));
    gui_fill_rect(gui, win, WIN_W - 34, HUD_H + cell_cy(9) - 34, 10, 12,
                  GUI_RGB(148, 163, 184));
    gui_fill_rect(gui, win, WIN_W - 18, HUD_H + cell_cy(9) - 34, 10, 12,
                  GUI_RGB(148, 163, 184));
    gui_fill_rect(gui, win, WIN_W - 27, HUD_H + cell_cy(9) + 8, 14, 16,
                  GUI_RGB(51, 65, 85));
    if (hover_gx >= 0 && state == ST_PLAY) {
        int x = hover_gx * CELL;
        int y = HUD_H + hover_gy * CELL;
        int ok = can_build(hover_gx, hover_gy) &&
                 money >= tower_cost[selected_type];
        gui_round_rect(gui, win, x + 2, y + 2, CELL - 4, CELL - 4, 6,
                       GUI_TRANSPARENT,
                       ok ? GUI_RGB(250, 204, 21) : GUI_RGB(239, 68, 68));
        if (can_build(hover_gx, hover_gy))
            gui_circle(gui, win, (int)cell_cx(hover_gx),
                       HUD_H + (int)cell_cy(hover_gy),
                       (int)tower_range[selected_type], 0,
                       GUI_RGBA(250, 204, 21, 160));
    }
    if (selected_tower >= 0 && selected_tower < tower_count) {
        struct tower *t = &towers[selected_tower];
        gui_circle(gui, win, (int)cell_cx(t->gx),
                   HUD_H + (int)cell_cy(t->gy),
                   (int)(tower_range[t->type] +
                         (float)(t->level - 1) * 12.0f),
                   0, GUI_WHITE);
    }
    for (i = 0; i < tower_count; i++)
        draw_tower_shape((int)cell_cx(towers[i].gx),
                         HUD_H + (int)cell_cy(towers[i].gy), towers[i].type,
                         towers[i].level, towers[i].angle);
    for (i = 0; i < MAX_ENEMIES; i++) {
        struct enemy *e = &enemies[i];
        int x;
        int y;
        int r;
        gui_color_t color;
        if (!e->alive) continue;
        x = (int)e->x;
        y = HUD_H + (int)e->y;
        r = e->kind == 3 ? 19 : e->kind == 2 ? 15 : 12;
        color = e->kind == 1   ? GUI_RGB(250, 204, 21)
                : e->kind == 2 ? GUI_RGB(168, 85, 247)
                : e->kind == 3 ? GUI_RGB(190, 18, 60)
                               : GUI_RGB(220, 70, 70);
        if (game_time < e->slow_until) color = GUI_RGB(125, 211, 252);
        gui_circle(gui, win, x, y, r, 1, color);
        gui_circle(gui, win, x - 4, y - 3, 2, 1, GUI_WHITE);
        gui_circle(gui, win, x + 4, y - 3, 2, 1, GUI_WHITE);
        gui_fill_rect(gui, win, x - 14, y - r - 9, 28, 5,
                      GUI_RGB(15, 23, 42));
        gui_fill_rect(gui, win, x - 13, y - r - 8,
                      (int)(26.0f * jg_clampf(e->hp / e->max_hp, 0.0f, 1.0f)),
                      3, GUI_RGB(74, 222, 128));
    }
    for (i = 0; i < MAX_SHOTS; i++) {
        if (!shots[i].alive) continue;
        gui_circle(gui, win, (int)shots[i].x, HUD_H + (int)shots[i].y,
                   shots[i].type == 1 ? 5 : 3, 1,
                   shots[i].type == 2 ? GUI_RGB(186, 230, 253)
                                      : GUI_RGB(254, 240, 138));
    }
    gui_fill_rect(gui, win, 0, 0, WIN_W, HUD_H, GUI_RGB(15, 23, 42));
    gui_text(gui, win, 16, 8, 2, GUI_WHITE, "Jap Defense");
    snprintf(line, sizeof(line),
             "Gold %d   Lives %d   Wave %d/%d   Score %d   Kills %d", money,
             lives, wave, WAVES, score, kills);
    gui_text(gui, win, 16, 40, 1, GUI_RGB(203, 213, 225), line);
    gui_round_rect(gui, win, WIN_W - 286, 12, 128, 36, 8,
                   wave_active ? GUI_RGB(38, 48, 68) : GUI_RGB(22, 163, 74),
                   GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, WIN_W - 222, 22, 1, GUI_WHITE,
                   wave_active ? "Wave running" : "Start wave");
    gui_round_rect(gui, win, WIN_W - 148, 12, 62, 36, 8,
                   GUI_RGB(38, 48, 68), GUI_RGB(71, 85, 105));
    snprintf(line, sizeof(line), "%dx", speed_mult);
    jg_text_center(gui, win, WIN_W - 117, 22, 1, GUI_WHITE, line);
    gui_round_rect(gui, win, WIN_W - 76, 12, 62, 36, 8,
                   GUI_RGB(38, 48, 68), GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, WIN_W - 45, 22, 1, GUI_WHITE,
                   state == ST_PAUSED ? "Resume" : "Pause");
    gui_fill_rect(gui, win, 0, WIN_H - BAR_H, WIN_W, BAR_H,
                  GUI_RGB(15, 23, 42));
    for (i = 0; i < 3; i++) {
        int x = 12 + i * 168;
        gui_round_rect(gui, win, x, WIN_H - BAR_H + 6, 158, 36, 8,
                       selected_type == i ? GUI_RGB(37, 99, 235)
                                          : GUI_RGB(38, 48, 68),
                       GUI_RGB(71, 85, 105));
        snprintf(line, sizeof(line), "%d %s  %dg", i + 1, tower_name[i],
                 tower_cost[i]);
        jg_text_center(gui, win, x + 79, WIN_H - BAR_H + 16, 1, GUI_WHITE,
                       line);
    }
    if (selected_tower >= 0 && selected_tower < tower_count) {
        struct tower *t = &towers[selected_tower];
        if (t->level < 3)
            snprintf(line, sizeof(line), "%s Lv%d  U upgrade %dg  X sell",
                     tower_name[t->type], t->level, upgrade_cost(t));
        else
            snprintf(line, sizeof(line), "%s Lv3 max  X sell",
                     tower_name[t->type]);
    } else {
        snprintf(line, sizeof(line), "Click grass to build");
    }
    gui_text(gui, win, 528, WIN_H - BAR_H + 16, 1,
             GUI_RGB(203, 213, 225), line);
    if (state == ST_READY)
        jg_overlay(gui, win, WIN_W, WIN_H, "Jap Defense",
                   "Build towers, stop 10 waves from reaching the castle.",
                   "1/2/3 pick tower, click build, Space start wave");
    else if (state == ST_PAUSED)
        jg_overlay(gui, win, WIN_W, WIN_H, "Paused", "The horde waits",
                   "P or Space to continue");
    else if (state == ST_WIN) {
        snprintf(line, sizeof(line), "Score %d   Lives left %d   Kills %d",
                 score, lives, kills);
        jg_overlay(gui, win, WIN_W, WIN_H, "Victory!", line,
                   "Enter or R to play again, Esc to close");
    } else if (state == ST_OVER) {
        snprintf(line, sizeof(line), "Score %d   Fell on wave %d", score,
                 wave);
        jg_overlay(gui, win, WIN_W, WIN_H, "Castle Fallen", line,
                   "Enter or R to try again, Esc to close");
    }
    gui_present(gui, win);
}

static void toggle_pause(void) {
    if (state == ST_PLAY) state = ST_PAUSED;
    else if (state == ST_PAUSED) state = ST_PLAY;
    else if (state == ST_READY) state = ST_PLAY;
    else {
        reset_game();
        state = ST_PLAY;
    }
}

static int handle_key(int key) {
    if (key == GUI_KEY_ESCAPE) return 1;
    if (key >= '1' && key <= '3') selected_type = key - '1';
    else if (key == ' ') {
        if (state == ST_PAUSED || state == ST_WIN || state == ST_OVER)
            toggle_pause();
        else
            start_wave();
    } else if (key == 'p' || key == 'P')
        toggle_pause();
    else if (key == 'r' || key == 'R') {
        reset_game();
        state = ST_PLAY;
    } else if (key == GUI_KEY_ENTER) {
        if (state == ST_WIN || state == ST_OVER || state == ST_PAUSED)
            toggle_pause();
        else
            start_wave();
    } else if (key == 'f' || key == 'F') {
        speed_mult = speed_mult >= 3 ? 1 : speed_mult + 1;
    } else if (key == 'u' || key == 'U') {
        upgrade_tower(selected_tower);
    } else if (key == 'x' || key == 'X') {
        sell_tower(selected_tower);
    }
    return 0;
}

static void handle_click(int x, int y, int right) {
    int i;
    if (y < HUD_H) {
        if (x >= WIN_W - 286 && x < WIN_W - 158 && y >= 12 && y < 48)
            start_wave();
        else if (x >= WIN_W - 148 && x < WIN_W - 86 && y >= 12 && y < 48)
            speed_mult = speed_mult >= 3 ? 1 : speed_mult + 1;
        else if (x >= WIN_W - 76 && x < WIN_W - 14 && y >= 12 && y < 48)
            toggle_pause();
        return;
    }
    if (y >= WIN_H - BAR_H) {
        for (i = 0; i < 3; i++) {
            int bx = 12 + i * 168;
            if (x >= bx && x < bx + 158) selected_type = i;
        }
        return;
    }
    if (state == ST_READY) state = ST_PLAY;
    if (state != ST_PLAY) return;
    {
        int gx = x / CELL;
        int gy = (y - HUD_H) / CELL;
        int existing = tower_at(gx, gy);
        if (right) {
            if (existing >= 0) sell_tower(existing);
            return;
        }
        if (existing >= 0) {
            selected_tower = existing;
            return;
        }
        if (build_tower(gx, gy, selected_type))
            selected_tower = tower_count - 1;
    }
}

static const int ai_spots[][2] = {
    {12, 1}, {13, 3}, {12, 5}, {7, 5},  {6, 7},  {7, 8},  {10, 8},
    {13, 7}, {15, 3}, {15, 5}, {4, 5},  {4, 7},  {9, 1},  {9, 3},
    {11, 7}, {16, 8}, {3, 1},  {3, 3},  {6, 3},  {10, 5}, {17, 5},
    {17, 8}, {13, 10}, {8, 10}, {4, 10}, {16, 1}, {6, 1},  {11, 3},
};

static void ai_act(void) {
    static const int pattern[6] = {0, 1, 0, 2, 1, 0};
    int i;
    int built = 1;
    while (built) {
        built = 0;
        for (i = 0; i < (int)(sizeof(ai_spots) / sizeof(ai_spots[0])); i++) {
            int type;
            if (!can_build(ai_spots[i][0], ai_spots[i][1])) continue;
            type = pattern[tower_count % 6];
            if (money < tower_cost[type]) type = 0;
            if (build_tower(ai_spots[i][0], ai_spots[i][1], type)) {
                built = 1;
                break;
            }
        }
        if (!built && money >= 220) {
            int best = -1;
            for (i = 0; i < tower_count; i++) {
                if (towers[i].level < 3 &&
                    (best < 0 || towers[i].type == 1))
                    best = i;
            }
            if (best >= 0 && upgrade_tower(best)) built = 1;
        }
    }
    if (!wave_active && state == ST_PLAY) start_wave();
}

static int run_selftest(void) {
    int frames = 0;
    jg_audio_muted = 1;
    reset_game();
    state = ST_PLAY;
    speed_mult = 3;
    while ((state == ST_PLAY) && frames < 60 * 900) {
        ai_act();
        update(1.0f / 30.0f);
        frames++;
    }
    printf("jap-defense: selftest result=%s wave=%d score=%d lives=%d "
           "kills=%d leaked=%d towers=%d frames=%d\n",
           state == ST_WIN ? "win" : state == ST_OVER ? "lose" : "timeout",
           wave, score, lives, kills, leaked, tower_count, frames);
    return state == ST_WIN ? 0 : 1;
}

int main(int argc, char **argv) {
    struct jg_options opt;
    long last;
    int rendered = 0;
    if (jg_parse_options(argc, argv, &opt) < 0) {
        fprintf(stderr,
                "usage: jap-defense [--selftest] [--frames N] [--mute]\n");
        return 1;
    }
    if (opt.help) {
        printf("usage: jap-defense [--selftest] [--frames N] [--mute]\n");
        printf("1/2/3 pick tower, click build, right-click sell, U upgrade, "
               "Space wave, F speed, P pause, R restart, Esc close\n");
        return 0;
    }
    jg_rng_seed();
    if (opt.selftest) return run_selftest();
    gui = gui_connect("jap-defense");
    if (!gui) {
        fprintf(stderr,
                "jap-defense: start the window manager first (ui)\n");
        return 1;
    }
    win = gui_create_window(gui, "Jap Defense", WIN_W, WIN_H,
                            JG_ICON_DIR "/jap-defense.png");
    if (win < 0) {
        fprintf(stderr, "jap-defense: cannot create window: %s\n",
                strerror(errno));
        gui_disconnect(gui);
        return 1;
    }
    reset_game();
    if (opt.frames > 0) {
        state = ST_PLAY;
        speed_mult = 3;
    }
    draw();
    last = jg_now_ms();
    for (;;) {
        struct gui_event event;
        int result = gui_poll_event(gui, &event, 16);
        int drained;
        long now;
        float dt;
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
            if (event.type == GUI_EV_MOUSE) {
                if (event.kind == GUI_MOUSE_MOVE ||
                    event.kind == GUI_MOUSE_DOWN) {
                    if (event.y >= HUD_H && event.y < WIN_H - BAR_H) {
                        hover_gx = event.x / CELL;
                        hover_gy = (event.y - HUD_H) / CELL;
                    } else {
                        hover_gx = -1;
                        hover_gy = -1;
                    }
                }
                if (event.kind == GUI_MOUSE_DOWN &&
                    (event.buttons & GUI_MOUSE_LEFT))
                    handle_click(event.x, event.y, 0);
                else if (event.kind == GUI_MOUSE_DOWN &&
                         (event.buttons & GUI_MOUSE_RIGHT))
                    handle_click(event.x, event.y, 1);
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
            ai_act();
            update(1.0f / 30.0f);
        } else {
            update(dt);
        }
        draw();
        rendered++;
        if (opt.frames > 0 && rendered >= opt.frames) {
            printf("jap-defense: frames=%d state=%d wave=%d score=%d "
                   "lives=%d towers=%d\n",
                   rendered, state, wave, score, lives, tower_count);
            break;
        }
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    jg_audio_shutdown();
    return 0;
}
