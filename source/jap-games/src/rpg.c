#include <errno.h>
#include <math.h>
#include <string.h>
#include "common.h"

#define WIN_W 800
#define WIN_H 592
#define HUD_H 64
#define TILE 32
#define COLS 44
#define ROWS 30
#define MAX_SLIMES 12
#define MAX_CRYSTALS 8
#define CRYSTALS_NEEDED 5

#define ST_READY 0
#define ST_PLAY 1
#define ST_PAUSED 2
#define ST_WIN 3
#define ST_OVER 4

struct npc {
    float x;
    float y;
    const char *name;
    gui_color_t color;
    int id;
};

struct slime {
    float x;
    float y;
    float hp;
    float wander_angle;
    float wander_timer;
    int alive;
    int kind;
};

struct crystal {
    int tx;
    int ty;
    int taken;
};

static gui_t *gui;
static int win;
static char grid[ROWS][COLS];
static int state;
static float px;
static float py;
static int facing_x;
static int facing_y;
static int hp;
static int potions;
static int score;
static int quest;
static int crystals_got;
static int slimes_killed;
static int bram_quest;
static int bram_rewarded;
static int mira_gift;
static float invuln;
static float attack_cooldown;
static float attack_anim;
static float play_time;
static float cam_x;
static float cam_y;
static struct npc npcs[3];
static struct slime slimes[MAX_SLIMES];
static int slime_count;
static struct crystal crystals[MAX_CRYSTALS];
static int crystal_count;
static const char *dialog_lines[6];
static int dialog_count;
static int dialog_index;
static long key_until[4];

static void set_tile(int tx, int ty, char c) {
    if (tx >= 0 && tx < COLS && ty >= 0 && ty < ROWS) grid[ty][tx] = c;
}

static char tile_at(int tx, int ty) {
    if (tx < 0 || tx >= COLS || ty < 0 || ty >= ROWS) return 'T';
    return grid[ty][tx];
}

static int solid_tile(int tx, int ty) {
    char c = tile_at(tx, ty);
    return c == 'T' || c == 'W' || c == '#' || c == 'R';
}

static void house(int x, int y, int w, int h) {
    int i;
    int j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) set_tile(x + i, y + j, '#');
    for (i = -1; i <= w; i++) set_tile(x + i, y - 1, 'R');
    set_tile(x + w / 2, y + h - 1, 'D');
}

static void build_world(void) {
    int x;
    int y;
    int i;
    static const int crystal_spots[MAX_CRYSTALS][2] = {
        {4, 4}, {39, 4}, {40, 25}, {4, 25},
        {22, 3}, {12, 15}, {33, 16}, {22, 26},
    };
    static const int slime_spots[MAX_SLIMES][2] = {
        {10, 6}, {30, 5}, {38, 12}, {8, 20}, {18, 22}, {28, 20},
        {36, 24}, {14, 10}, {24, 12}, {6, 13}, {34, 8}, {20, 17},
    };
    for (y = 0; y < ROWS; y++)
        for (x = 0; x < COLS; x++) grid[y][x] = '.';
    for (x = 0; x < COLS; x++) {
        set_tile(x, 0, 'T');
        set_tile(x, ROWS - 1, 'T');
    }
    for (y = 0; y < ROWS; y++) {
        set_tile(0, y, 'T');
        set_tile(COLS - 1, y, 'T');
    }
    for (x = 3; x < COLS - 3; x++) set_tile(x, 14, 'p');
    for (y = 3; y < ROWS - 3; y++) set_tile(21, y, 'p');
    for (y = 7; y < 12; y++)
        for (x = 30; x < 36; x++) set_tile(x, y, 'W');
    for (y = 18; y < 22; y++)
        for (x = 7; x < 12; x++) set_tile(x, y, 'W');
    house(15, 8, 5, 4);
    house(25, 18, 5, 4);
    house(9, 23, 4, 3);
    for (i = 0; i < 90; i++) {
        x = 1 + jg_rng_range(COLS - 2);
        y = 1 + jg_rng_range(ROWS - 2);
        if (tile_at(x, y) == '.' && !(x >= 18 && x <= 24 && y >= 11 && y <= 17))
            set_tile(x, y, jg_rng_range(3) == 0 ? 'f' : 'T');
    }
    for (y = 11; y <= 17; y++)
        for (x = 18; x <= 24; x++)
            if (tile_at(x, y) == 'T') set_tile(x, y, '.');
    set_tile(21, 13, 'p');
    set_tile(21, 14, 'p');
    set_tile(21, 15, 'p');
    crystal_count = MAX_CRYSTALS;
    for (i = 0; i < MAX_CRYSTALS; i++) {
        crystals[i].tx = crystal_spots[i][0];
        crystals[i].ty = crystal_spots[i][1];
        crystals[i].taken = 0;
        set_tile(crystals[i].tx, crystals[i].ty, '.');
        set_tile(crystals[i].tx + 1, crystals[i].ty, '.');
        set_tile(crystals[i].tx, crystals[i].ty + 1, '.');
    }
    slime_count = MAX_SLIMES;
    for (i = 0; i < MAX_SLIMES; i++) {
        slimes[i].x = (float)(slime_spots[i][0] * TILE + 4);
        slimes[i].y = (float)(slime_spots[i][1] * TILE + 6);
        slimes[i].kind = i % 4 == 3 ? 1 : 0;
        slimes[i].hp = slimes[i].kind ? 55.0f : 32.0f;
        slimes[i].wander_angle = (float)jg_rng_range(628) / 100.0f;
        slimes[i].wander_timer = 1.0f;
        slimes[i].alive = 1;
    }
    npcs[0].x = 21.0f * TILE;
    npcs[0].y = 12.0f * TILE;
    npcs[0].name = "Elder Rowan";
    npcs[0].color = GUI_RGB(147, 51, 234);
    npcs[0].id = 0;
    npcs[1].x = 18.0f * TILE;
    npcs[1].y = 15.0f * TILE;
    npcs[1].name = "Mira";
    npcs[1].color = GUI_RGB(236, 72, 153);
    npcs[1].id = 1;
    npcs[2].x = 24.0f * TILE;
    npcs[2].y = 15.0f * TILE;
    npcs[2].name = "Bram";
    npcs[2].color = GUI_RGB(217, 119, 6);
    npcs[2].id = 2;
}

static void reset_game(void) {
    jg_rng_state = 0x51ab3u;
    build_world();
    px = 21.0f * TILE;
    py = 16.0f * TILE;
    facing_x = 0;
    facing_y = -1;
    hp = 100;
    potions = 1;
    score = 0;
    quest = 0;
    crystals_got = 0;
    slimes_killed = 0;
    bram_quest = 0;
    bram_rewarded = 0;
    mira_gift = 0;
    invuln = 0.0f;
    attack_cooldown = 0.0f;
    attack_anim = 0.0f;
    play_time = 0.0f;
    dialog_count = 0;
    dialog_index = 0;
    state = ST_READY;
}

static int rect_solid(float x, float y) {
    int tx0 = (int)((x + 3.0f) / TILE);
    int tx1 = (int)((x + 21.0f) / TILE);
    int ty0 = (int)((y + 10.0f) / TILE);
    int ty1 = (int)((y + 27.0f) / TILE);
    int tx;
    int ty;
    for (ty = ty0; ty <= ty1; ty++)
        for (tx = tx0; tx <= tx1; tx++)
            if (solid_tile(tx, ty)) return 1;
    return 0;
}

static void start_dialog(int npc_id) {
    dialog_index = 0;
    if (npc_id == 0) {
        if (quest == 0) {
            dialog_lines[0] = "Elder Rowan: The valley crystals have scattered.";
            dialog_lines[1] = "Bring me 5 crystals and the village is safe.";
            dialog_lines[2] = "Slimes guard the wilds. Space swings your sword.";
            dialog_count = 3;
            quest = 1;
            score += 50;
        } else if (quest == 1 && crystals_got < CRYSTALS_NEEDED) {
            dialog_lines[0] = "Elder Rowan: The crystals glow cyan on the grass.";
            dialog_lines[1] = "Check the corners, the lake shore and the south path.";
            dialog_count = 2;
        } else if (quest == 1) {
            dialog_lines[0] = "Elder Rowan: All 5 crystals! The valley shines again.";
            dialog_lines[1] = "You are the hero of Jap Village. Thank you!";
            dialog_count = 2;
            quest = 2;
            score += 1000;
            jg_beep("jap-rpg", 880.0, 120);
        } else {
            dialog_lines[0] = "Elder Rowan: Rest now, hero. The village is safe.";
            dialog_count = 1;
        }
    } else if (npc_id == 1) {
        if (!mira_gift) {
            dialog_lines[0] = "Mira: You look brave. Take this potion, hero.";
            dialog_lines[1] = "Press H to drink it when slimes hurt you.";
            dialog_count = 2;
            mira_gift = 1;
            potions++;
        } else {
            dialog_lines[0] = "Mira: Crystals sparkle near water and old trees.";
            dialog_count = 1;
        }
    } else {
        if (!bram_quest) {
            dialog_lines[0] = "Bram: Slimes keep stealing my carrots!";
            dialog_lines[1] = "Defeat 3 slimes and I will reward you.";
            dialog_count = 2;
            bram_quest = 1;
        } else if (!bram_rewarded && slimes_killed >= 3) {
            dialog_lines[0] = "Bram: Fine sword work! Take a potion and my thanks.";
            dialog_count = 1;
            bram_rewarded = 1;
            potions++;
            score += 300;
            jg_beep("jap-rpg", 784.0, 100);
        } else if (!bram_rewarded) {
            dialog_lines[0] = "Bram: The slimes bounce near the paths. Careful!";
            dialog_count = 1;
        } else {
            dialog_lines[0] = "Bram: My carrots are safe. You are a true friend.";
            dialog_count = 1;
        }
    }
    jg_beep("jap-rpg", 660.0, 45);
}

static int nearest_npc(void) {
    int i;
    int best = -1;
    float best_dist = 52.0f;
    for (i = 0; i < 3; i++) {
        float dx = npcs[i].x + 12.0f - (px + 12.0f);
        float dy = npcs[i].y + 14.0f - (py + 14.0f);
        float dist = sqrtf(dx * dx + dy * dy);
        if (dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return best;
}

static void talk_or_advance(void) {
    int npc;
    if (dialog_count > 0) {
        dialog_index++;
        if (dialog_index >= dialog_count) {
            dialog_count = 0;
            if (quest == 2) state = ST_WIN;
        }
        return;
    }
    npc = nearest_npc();
    if (npc >= 0) start_dialog(npc);
}

static void attack(void) {
    int i;
    float cx;
    float cy;
    if (attack_cooldown > 0.0f || dialog_count > 0) return;
    attack_cooldown = 0.36f;
    attack_anim = 0.18f;
    cx = px + 12.0f + (float)facing_x * 26.0f;
    cy = py + 14.0f + (float)facing_y * 26.0f;
    jg_beep("jap-rpg", 300.0, 40);
    for (i = 0; i < slime_count; i++) {
        float dx;
        float dy;
        if (!slimes[i].alive) continue;
        dx = slimes[i].x + 12.0f - cx;
        dy = slimes[i].y + 12.0f - cy;
        if (dx * dx + dy * dy < 34.0f * 34.0f) {
            slimes[i].hp -= 17.0f;
            slimes[i].x += (float)facing_x * 14.0f;
            slimes[i].y += (float)facing_y * 14.0f;
            if (slimes[i].hp <= 0.0f) {
                slimes[i].alive = 0;
                slimes_killed++;
                score += slimes[i].kind ? 180 : 100;
                if (jg_rng_range(3) == 0) potions++;
                jg_beep("jap-rpg", 523.0, 80);
            } else {
                jg_beep("jap-rpg", 392.0, 50);
            }
        }
    }
}

static void use_potion(void) {
    if (potions <= 0 || hp >= 100) return;
    potions--;
    hp += 45;
    if (hp > 100) hp = 100;
    jg_beep("jap-rpg", 988.0, 90);
}

static void update(float dt, int move_x, int move_y) {
    int i;
    float speed = 172.0f;
    float nx;
    float ny;
    if (state != ST_PLAY || dialog_count > 0) return;
    play_time += dt;
    if (invuln > 0.0f) invuln -= dt;
    if (attack_cooldown > 0.0f) attack_cooldown -= dt;
    if (attack_anim > 0.0f) attack_anim -= dt;
    if (move_x != 0 || move_y != 0) {
        facing_x = move_x;
        facing_y = move_y;
        if (move_x != 0 && move_y != 0) speed *= 0.72f;
        nx = px + (float)move_x * speed * dt;
        if (!rect_solid(nx, py)) px = nx;
        ny = py + (float)move_y * speed * dt;
        if (!rect_solid(px, ny)) py = ny;
    }
    for (i = 0; i < crystal_count; i++) {
        float cx;
        float cy;
        if (crystals[i].taken) continue;
        cx = (float)(crystals[i].tx * TILE + 16);
        cy = (float)(crystals[i].ty * TILE + 16);
        if (fabsf(px + 12.0f - cx) < 24.0f &&
            fabsf(py + 14.0f - cy) < 26.0f) {
            crystals[i].taken = 1;
            crystals_got++;
            score += 200;
            jg_beep("jap-rpg", 1319.0, 90);
        }
    }
    for (i = 0; i < slime_count; i++) {
        struct slime *s = &slimes[i];
        float dx;
        float dy;
        float dist;
        float vx;
        float vy;
        float move_speed;
        if (!s->alive) continue;
        dx = px - s->x;
        dy = py - s->y;
        dist = sqrtf(dx * dx + dy * dy);
        s->wander_timer -= dt;
        if (s->wander_timer <= 0.0f) {
            s->wander_timer = 1.2f + (float)jg_rng_range(120) / 100.0f;
            s->wander_angle = (float)jg_rng_range(628) / 100.0f;
        }
        if (dist < 150.0f && dist > 1.0f) {
            vx = dx / dist;
            vy = dy / dist;
            move_speed = s->kind ? 62.0f : 52.0f;
        } else {
            vx = cosf(s->wander_angle);
            vy = sinf(s->wander_angle);
            move_speed = 26.0f;
        }
        nx = s->x + vx * move_speed * dt;
        if (!rect_solid(nx, s->y)) s->x = nx;
        else s->wander_angle += 2.2f;
        ny = s->y + vy * move_speed * dt;
        if (!rect_solid(s->x, ny)) s->y = ny;
        else s->wander_angle += 2.2f;
        if (dist < 30.0f && invuln <= 0.0f) {
            hp -= s->kind ? 13 : 9;
            invuln = 0.9f;
            px += dx > 0.0f ? 18.0f : -18.0f;
            py += dy > 0.0f ? 18.0f : -18.0f;
            if (rect_solid(px, py)) {
                px -= dx > 0.0f ? 18.0f : -18.0f;
                py -= dy > 0.0f ? 18.0f : -18.0f;
            }
            jg_beep("jap-rpg", 174.0, 100);
            if (hp <= 0) {
                hp = 0;
                state = ST_OVER;
                return;
            }
        }
    }
    cam_x = jg_clampf(px + 12.0f - WIN_W / 2.0f, 0.0f,
                      (float)(COLS * TILE - WIN_W));
    cam_y = jg_clampf(py + 14.0f - (WIN_H - HUD_H) / 2.0f, 0.0f,
                      (float)(ROWS * TILE - (WIN_H - HUD_H)));
}

static void draw_person(int x, int y, gui_color_t body, int is_player) {
    gui_round_rect(gui, win, x, y + 10, 24, 18, 6, body, GUI_TRANSPARENT);
    gui_circle(gui, win, x + 12, y + 8, 9, 1, GUI_RGB(253, 224, 171));
    gui_fill_rect(gui, win, x + 3, y, 18, 6,
                  is_player ? GUI_RGB(22, 163, 74) : GUI_RGB(100, 116, 139));
    gui_circle(gui, win, x + 8, y + 9, 2, 1, GUI_BLACK);
    gui_circle(gui, win, x + 16, y + 9, 2, 1, GUI_BLACK);
}

static void draw(void) {
    char line[192];
    int tx;
    int ty;
    int i;
    int first_x = (int)(cam_x / TILE);
    int first_y = (int)(cam_y / TILE);
    gui_clear(gui, win, GUI_RGB(74, 160, 82));
    for (ty = first_y; ty < first_y + 18 && ty < ROWS; ty++) {
        for (tx = first_x; tx < first_x + 27 && tx < COLS; tx++) {
            char c = tile_at(tx, ty);
            int x = tx * TILE - (int)cam_x;
            int y = HUD_H + ty * TILE - (int)cam_y;
            gui_fill_rect(gui, win, x, y, TILE, TILE,
                          ((tx + ty) & 1) ? GUI_RGB(82, 170, 88)
                                          : GUI_RGB(76, 160, 82));
            if (c == 'p') {
                gui_fill_rect(gui, win, x, y, TILE, TILE,
                              GUI_RGB(203, 178, 128));
            } else if (c == 'W') {
                gui_fill_rect(gui, win, x, y, TILE, TILE,
                              GUI_RGB(37, 120, 210));
                gui_line(gui, win, x + 4, y + 12 + ((tx + ty) & 3) * 3,
                         x + 16, y + 12 + ((tx + ty) & 3) * 3,
                         GUI_RGB(147, 197, 253));
            } else if (c == 'f') {
                gui_circle(gui, win, x + 10, y + 12, 3, 1,
                           GUI_RGB(244, 114, 182));
                gui_circle(gui, win, x + 22, y + 22, 3, 1,
                           GUI_RGB(250, 204, 21));
            } else if (c == 'T') {
                gui_fill_rect(gui, win, x + 13, y + 18, 7, 13,
                              GUI_RGB(110, 72, 40));
                gui_circle(gui, win, x + 16, y + 13, 15, 1,
                           GUI_RGB(27, 110, 52));
                gui_circle(gui, win, x + 10, y + 8, 6, 1,
                           GUI_RGB(42, 140, 66));
            } else if (c == '#') {
                gui_fill_rect(gui, win, x, y, TILE, TILE,
                              GUI_RGB(232, 213, 183));
                gui_fill_rect(gui, win, x + 7, y + 8, 8, 8,
                              GUI_RGB(96, 165, 250));
            } else if (c == 'R') {
                gui_fill_rect(gui, win, x - 2, y + 8, TILE + 4, 20,
                              GUI_RGB(185, 68, 52));
            } else if (c == 'D') {
                gui_fill_rect(gui, win, x, y, TILE, TILE,
                              GUI_RGB(232, 213, 183));
                gui_fill_rect(gui, win, x + 8, y + 6, 16, 26,
                              GUI_RGB(120, 72, 36));
            }
        }
    }
    for (i = 0; i < crystal_count; i++) {
        int x;
        int y;
        if (crystals[i].taken) continue;
        x = crystals[i].tx * TILE + 16 - (int)cam_x;
        y = HUD_H + crystals[i].ty * TILE + 16 - (int)cam_y;
        gui_line(gui, win, x, y - 13, x + 9, y, GUI_RGB(103, 232, 249));
        gui_line(gui, win, x + 9, y, x, y + 13, GUI_RGB(34, 211, 238));
        gui_line(gui, win, x, y + 13, x - 9, y, GUI_RGB(103, 232, 249));
        gui_line(gui, win, x - 9, y, x, y - 13, GUI_RGB(34, 211, 238));
        gui_circle(gui, win, x, y, 4, 1, GUI_WHITE);
    }
    for (i = 0; i < 3; i++) {
        int x = (int)npcs[i].x - (int)cam_x;
        int y = HUD_H + (int)npcs[i].y - (int)cam_y;
        draw_person(x, y, npcs[i].color, 0);
        jg_text_center(gui, win, x + 12, y - 18, 1, GUI_WHITE, npcs[i].name);
        if (i == 0 && quest < 2)
            gui_text(gui, win, x + 8, y - 36, 2, GUI_RGB(250, 204, 21),
                     "!");
    }
    for (i = 0; i < slime_count; i++) {
        int x;
        int y;
        if (!slimes[i].alive) continue;
        x = (int)slimes[i].x - (int)cam_x;
        y = HUD_H + (int)slimes[i].y - (int)cam_y;
        gui_circle(gui, win, x + 12, y + 14, slimes[i].kind ? 15 : 13, 1,
                   slimes[i].kind ? GUI_RGB(168, 85, 247)
                                  : GUI_RGB(74, 222, 128));
        gui_circle(gui, win, x + 7, y + 11, 2, 1, GUI_BLACK);
        gui_circle(gui, win, x + 17, y + 11, 2, 1, GUI_BLACK);
    }
    if (!(invuln > 0.0f && ((int)(play_time * 12.0f) & 1))) {
        int x = (int)px - (int)cam_x;
        int y = HUD_H + (int)py - (int)cam_y;
        draw_person(x, y, GUI_RGB(37, 99, 235), 1);
        if (attack_anim > 0.0f) {
            int sx = x + 12 + facing_x * 18;
            int sy = y + 14 + facing_y * 18;
            gui_line(gui, win, x + 12, y + 14, sx + facing_y * 14,
                     sy - facing_x * 14, GUI_RGB(226, 232, 240));
            gui_line(gui, win, x + 12, y + 14, sx - facing_y * 14,
                     sy + facing_x * 14, GUI_RGB(226, 232, 240));
        }
    }
    gui_fill_rect(gui, win, 0, 0, WIN_W, HUD_H, GUI_RGB(15, 23, 42));
    gui_text(gui, win, 16, 8, 2, GUI_WHITE, "Jap Quest");
    gui_fill_rect(gui, win, 170, 14, 150, 14, GUI_RGB(51, 65, 85));
    gui_fill_rect(gui, win, 172, 16, hp * 146 / 100, 10,
                  hp > 30 ? GUI_RGB(74, 222, 128) : GUI_RGB(239, 68, 68));
    snprintf(line, sizeof(line), "HP %d  Potions %d (H)", hp, potions);
    gui_text(gui, win, 170, 34, 1, GUI_RGB(203, 213, 225), line);
    snprintf(line, sizeof(line), "Crystals %d/%d  Slimes %d  Score %d",
             crystals_got, CRYSTALS_NEEDED, slimes_killed, score);
    gui_text(gui, win, 390, 14, 1, GUI_RGB(203, 213, 225), line);
    if (quest == 0)
        snprintf(line, sizeof(line), "Quest: talk to Elder Rowan (E)");
    else if (quest == 1 && crystals_got < CRYSTALS_NEEDED)
        snprintf(line, sizeof(line), "Quest: find %d more crystals",
                 CRYSTALS_NEEDED - crystals_got);
    else if (quest == 1)
        snprintf(line, sizeof(line), "Quest: return to Elder Rowan");
    else
        snprintf(line, sizeof(line), "Quest complete!");
    gui_text(gui, win, 390, 34, 1, GUI_RGB(250, 204, 21), line);
    gui_round_rect(gui, win, WIN_W - 100, 12, 88, 36, 8,
                   GUI_RGB(38, 48, 68), GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, WIN_W - 56, 22, 1, GUI_WHITE,
                   state == ST_PAUSED ? "Resume" : "Pause");
    if (dialog_count > 0) {
        gui_round_rect(gui, win, 60, WIN_H - 118, WIN_W - 120, 92, 12,
                       GUI_RGBA(8, 12, 22, 232), GUI_RGB(71, 85, 105));
        gui_text(gui, win, 84, WIN_H - 92, 1, GUI_WHITE,
                 dialog_lines[dialog_index]);
        gui_text(gui, win, 84, WIN_H - 52, 1, GUI_RGB(148, 163, 184),
                 "E or Space to continue");
    } else if (state == ST_PLAY && nearest_npc() >= 0) {
        snprintf(line, sizeof(line), "E talk to %s",
                 npcs[nearest_npc()].name);
        jg_text_center(gui, win, WIN_W / 2, WIN_H - 34, 1, GUI_WHITE, line);
    }
    if (state == ST_READY)
        jg_overlay(gui, win, WIN_W, WIN_H, "Jap Quest",
                   "Help Jap Village: gather 5 crystals for Elder Rowan.",
                   "Arrows/WASD move, E talk, Space sword, H potion");
    else if (state == ST_PAUSED)
        jg_overlay(gui, win, WIN_W, WIN_H, "Paused", "The valley waits",
                   "P or Space to continue");
    else if (state == ST_WIN) {
        snprintf(line, sizeof(line), "Score %d in %d:%02d, %d slimes defeated",
                 score, (int)play_time / 60, (int)play_time % 60,
                 slimes_killed);
        jg_overlay(gui, win, WIN_W, WIN_H, "Quest Complete!", line,
                   "Enter or R to play again, Esc to close");
    } else if (state == ST_OVER) {
        snprintf(line, sizeof(line), "Score %d, crystals %d/%d", score,
                 crystals_got, CRYSTALS_NEEDED);
        jg_overlay(gui, win, WIN_W, WIN_H, "You Fell", line,
                   "Enter or R to try again, Esc to close");
    }
    gui_present(gui, win);
}

static void toggle_pause(void) {
    if (state == ST_PLAY) state = ST_PAUSED;
    else if (state == ST_PAUSED || state == ST_READY) state = ST_PLAY;
    else {
        reset_game();
        state = ST_PLAY;
    }
}

static int handle_key(int key) {
    long now = jg_now_ms();
    if (key == GUI_KEY_ESCAPE) return 1;
    if (key == GUI_KEY_UP || key == 'w' || key == 'W')
        key_until[0] = now + 350;
    else if (key == GUI_KEY_DOWN || key == 's' || key == 'S')
        key_until[1] = now + 350;
    else if (key == GUI_KEY_LEFT || key == 'a' || key == 'A')
        key_until[2] = now + 350;
    else if (key == GUI_KEY_RIGHT || key == 'd' || key == 'D')
        key_until[3] = now + 350;
    else if (key == 'e' || key == 'E') {
        if (state == ST_READY) state = ST_PLAY;
        if (state == ST_PLAY) talk_or_advance();
    } else if (key == ' ' || key == 'j' || key == 'J') {
        if (state == ST_READY) state = ST_PLAY;
        else if (state == ST_PAUSED || state == ST_WIN || state == ST_OVER)
            toggle_pause();
        else if (dialog_count > 0)
            talk_or_advance();
        else
            attack();
    } else if (key == 'h' || key == 'H')
        use_potion();
    else if (key == 'p' || key == 'P')
        toggle_pause();
    else if (key == 'r' || key == 'R') {
        reset_game();
        state = ST_PLAY;
    } else if (key == GUI_KEY_ENTER) {
        if (state != ST_PLAY) toggle_pause();
        else talk_or_advance();
    }
    return 0;
}

static int bfs_next(int start_tx, int start_ty, int goal_tx, int goal_ty,
                    int *next_tx, int *next_ty) {
    static int dist[ROWS][COLS];
    static int prev_x[ROWS][COLS];
    static int prev_y[ROWS][COLS];
    static int queue_x[ROWS * COLS];
    static int queue_y[ROWS * COLS];
    static const int dirs[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
    int head = 0;
    int tail = 0;
    int x;
    int y;
    int i;
    for (y = 0; y < ROWS; y++)
        for (x = 0; x < COLS; x++) dist[y][x] = -1;
    if (solid_tile(goal_tx, goal_ty)) return 0;
    dist[start_ty][start_tx] = 0;
    queue_x[tail] = start_tx;
    queue_y[tail] = start_ty;
    tail++;
    while (head < tail) {
        int cx = queue_x[head];
        int cy = queue_y[head];
        head++;
        if (cx == goal_tx && cy == goal_ty) break;
        for (i = 0; i < 4; i++) {
            int nx = cx + dirs[i][0];
            int ny = cy + dirs[i][1];
            if (nx < 0 || nx >= COLS || ny < 0 || ny >= ROWS) continue;
            if (dist[ny][nx] >= 0 || solid_tile(nx, ny)) continue;
            dist[ny][nx] = dist[cy][cx] + 1;
            prev_x[ny][nx] = cx;
            prev_y[ny][nx] = cy;
            queue_x[tail] = nx;
            queue_y[tail] = ny;
            tail++;
        }
    }
    if (dist[goal_ty][goal_tx] < 0) return 0;
    x = goal_tx;
    y = goal_ty;
    if (x == start_tx && y == start_ty) {
        *next_tx = x;
        *next_ty = y;
        return 1;
    }
    while (!(prev_x[y][x] == start_tx && prev_y[y][x] == start_ty)) {
        int tx = prev_x[y][x];
        int ty = prev_y[y][x];
        x = tx;
        y = ty;
    }
    *next_tx = x;
    *next_ty = y;
    return 1;
}

static void ai_step(float dt) {
    int goal_tx;
    int goal_ty;
    int next_tx;
    int next_ty;
    int move_x = 0;
    int move_y = 0;
    int i;
    float target_x;
    float target_y;
    if (dialog_count > 0) {
        talk_or_advance();
        return;
    }
    if (hp < 40 && potions > 0) use_potion();
    for (i = 0; i < slime_count; i++) {
        float dx;
        float dy;
        if (!slimes[i].alive) continue;
        dx = slimes[i].x - px;
        dy = slimes[i].y - py;
        if (dx * dx + dy * dy < 46.0f * 46.0f) {
            facing_x = dx > 14.0f ? 1 : dx < -14.0f ? -1 : 0;
            facing_y = facing_x == 0 ? (dy > 0.0f ? 1 : -1) : 0;
            attack();
            break;
        }
    }
    if (quest == 0 || (quest == 1 && crystals_got >= CRYSTALS_NEEDED)) {
        goal_tx = 21;
        goal_ty = 13;
        if (nearest_npc() == 0) {
            talk_or_advance();
            return;
        }
    } else {
        int best = -1;
        float best_dist = 1.0e9f;
        for (i = 0; i < crystal_count; i++) {
            float dx;
            float dy;
            float d;
            if (crystals[i].taken) continue;
            dx = (float)(crystals[i].tx * TILE) - px;
            dy = (float)(crystals[i].ty * TILE) - py;
            d = dx * dx + dy * dy;
            if (d < best_dist) {
                best_dist = d;
                best = i;
            }
        }
        if (best < 0) return;
        goal_tx = crystals[best].tx;
        goal_ty = crystals[best].ty;
    }
    if (!bfs_next((int)((px + 12.0f) / TILE), (int)((py + 14.0f) / TILE),
                  goal_tx, goal_ty, &next_tx, &next_ty)) {
        update(dt, 0, 0);
        return;
    }
    target_x = (float)(next_tx * TILE + 4);
    target_y = (float)(next_ty * TILE + 2);
    if (px < target_x - 3.0f) move_x = 1;
    else if (px > target_x + 3.0f) move_x = -1;
    if (py < target_y - 3.0f) move_y = 1;
    else if (py > target_y + 3.0f) move_y = -1;
    update(dt, move_x, move_y);
}

static int run_selftest(void) {
    int frames = 0;
    jg_audio_muted = 1;
    reset_game();
    state = ST_PLAY;
    while (state == ST_PLAY && frames < 60 * 600) {
        ai_step(1.0f / 60.0f);
        frames++;
    }
    printf("jap-rpg: selftest result=%s quest=%d crystals=%d slimes=%d "
           "hp=%d score=%d frames=%d\n",
           state == ST_WIN ? "win" : state == ST_OVER ? "lose" : "timeout",
           quest, crystals_got, slimes_killed, hp, score, frames);
    return state == ST_WIN ? 0 : 1;
}

int main(int argc, char **argv) {
    struct jg_options opt;
    long last;
    int rendered = 0;
    if (jg_parse_options(argc, argv, &opt) < 0) {
        fprintf(stderr, "usage: jap-rpg [--selftest] [--frames N] [--mute]\n");
        return 1;
    }
    if (opt.help) {
        printf("usage: jap-rpg [--selftest] [--frames N] [--mute]\n");
        printf("Arrows/WASD move, E talk, Space/J sword, H potion, "
               "P pause, R restart, Esc close\n");
        return 0;
    }
    jg_rng_seed();
    if (opt.selftest) return run_selftest();
    gui = gui_connect("jap-rpg");
    if (!gui) {
        fprintf(stderr, "jap-rpg: start the window manager first (ui)\n");
        return 1;
    }
    win = gui_create_window(gui, "Jap Quest", WIN_W, WIN_H,
                            JG_ICON_DIR "/jap-rpg.png");
    if (win < 0) {
        fprintf(stderr, "jap-rpg: cannot create window: %s\n",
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
        int move_x = 0;
        int move_y = 0;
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
                (event.buttons & GUI_MOUSE_LEFT) &&
                event.x >= WIN_W - 100 && event.y >= 12 && event.y < 48)
                toggle_pause();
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
            ai_step(1.0f / 60.0f);
        } else {
            if (now < key_until[0]) move_y -= 1;
            if (now < key_until[1]) move_y += 1;
            if (now < key_until[2]) move_x -= 1;
            if (now < key_until[3]) move_x += 1;
            update(dt, move_x, move_y);
        }
        draw();
        rendered++;
        if (opt.frames > 0 && rendered >= opt.frames) {
            printf("jap-rpg: frames=%d state=%d quest=%d crystals=%d "
                   "hp=%d score=%d\n",
                   rendered, state, quest, crystals_got, hp, score);
            break;
        }
    }
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    jg_audio_shutdown();
    return 0;
}
