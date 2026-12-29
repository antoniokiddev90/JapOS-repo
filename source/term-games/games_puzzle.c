#include "tg.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int puzzle_center(int total, int size)
{
    int value = (total - size) / 2;
    return value < 0 ? 0 : value;
}

static int puzzle_clamp(int value, int low, int high)
{
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

static int puzzle_wait(int ms)
{
    long deadline = tg_now_ms() + ms;
    for (;;) {
        long left = deadline - tg_now_ms();
        int key;
        if (left <= 0)
            return 0;
        key = tg_read_key((int)left);
        if (key == TG_KEY_NONE)
            return 0;
        if (tg_is_quit(key))
            return 1;
    }
}

static void puzzle_time_text(char *buffer, int size, int seconds)
{
    snprintf(buffer, (size_t)size, "%02d:%02d", seconds / 60, seconds % 60);
}

#define MS_W 16
#define MS_H 16
#define MS_CELLS (MS_W * MS_H)
#define MS_MINES 40

typedef struct {
    unsigned char mine[MS_CELLS];
    unsigned char revealed[MS_CELLS];
    unsigned char flagged[MS_CELLS];
    unsigned char adjacent[MS_CELLS];
    int cursor_x;
    int cursor_y;
    int placed;
    int flags;
    int revealed_count;
    int exploded;
    int best_seconds;
    long start_ms;
    int final_seconds;
} MsGame;

static int ms_index(int x, int y)
{
    return y * MS_W + x;
}

static void ms_init(MsGame *game)
{
    memset(game, 0, sizeof(*game));
    game->cursor_x = MS_W / 2;
    game->cursor_y = MS_H / 2;
    game->exploded = -1;
    if (tg_score_get("minesweeper") > 0)
        game->best_seconds = 10000 - tg_score_get("minesweeper");
}

static void ms_place(MsGame *game, int safe_x, int safe_y)
{
    int placed = 0;
    int x;
    int y;
    int dx;
    int dy;
    while (placed < MS_MINES) {
        x = tg_rand(MS_W);
        y = tg_rand(MS_H);
        if (game->mine[ms_index(x, y)])
            continue;
        if (x >= safe_x - 1 && x <= safe_x + 1 && y >= safe_y - 1 && y <= safe_y + 1)
            continue;
        game->mine[ms_index(x, y)] = 1;
        placed++;
    }
    for (y = 0; y < MS_H; y++) {
        for (x = 0; x < MS_W; x++) {
            int count = 0;
            for (dy = -1; dy <= 1; dy++) {
                for (dx = -1; dx <= 1; dx++) {
                    int nx = x + dx;
                    int ny = y + dy;
                    if (nx >= 0 && nx < MS_W && ny >= 0 && ny < MS_H &&
                        game->mine[ms_index(nx, ny)])
                        count++;
                }
            }
            game->adjacent[ms_index(x, y)] = (unsigned char)count;
        }
    }
    game->placed = 1;
    game->start_ms = tg_now_ms();
}

static void ms_reveal(MsGame *game, int x, int y)
{
    int stack[MS_CELLS];
    int top = 0;
    stack[top++] = ms_index(x, y);
    while (top > 0) {
        int cell = stack[--top];
        int cx = cell % MS_W;
        int cy = cell / MS_W;
        int dx;
        int dy;
        if (game->revealed[cell] || game->flagged[cell] || game->mine[cell])
            continue;
        game->revealed[cell] = 1;
        game->revealed_count++;
        if (game->adjacent[cell] != 0)
            continue;
        for (dy = -1; dy <= 1; dy++) {
            for (dx = -1; dx <= 1; dx++) {
                int nx = cx + dx;
                int ny = cy + dy;
                if (nx >= 0 && nx < MS_W && ny >= 0 && ny < MS_H && top < MS_CELLS)
                    stack[top++] = ms_index(nx, ny);
            }
        }
    }
}

static int ms_chord(MsGame *game, int x, int y)
{
    int flags = 0;
    int dx;
    int dy;
    for (dy = -1; dy <= 1; dy++) {
        for (dx = -1; dx <= 1; dx++) {
            int nx = x + dx;
            int ny = y + dy;
            if (nx >= 0 && nx < MS_W && ny >= 0 && ny < MS_H &&
                game->flagged[ms_index(nx, ny)])
                flags++;
        }
    }
    if (flags != game->adjacent[ms_index(x, y)])
        return 0;
    for (dy = -1; dy <= 1; dy++) {
        for (dx = -1; dx <= 1; dx++) {
            int nx = x + dx;
            int ny = y + dy;
            int cell;
            if (nx < 0 || nx >= MS_W || ny < 0 || ny >= MS_H)
                continue;
            cell = ms_index(nx, ny);
            if (game->flagged[cell] || game->revealed[cell])
                continue;
            if (game->mine[cell]) {
                game->exploded = cell;
                return -1;
            }
            ms_reveal(game, nx, ny);
        }
    }
    return 1;
}

static int ms_seconds(MsGame *game)
{
    if (!game->placed)
        return 0;
    if (game->final_seconds > 0)
        return game->final_seconds;
    return (int)((tg_now_ms() - game->start_ms) / 1000L);
}

static void ms_draw(MsGame *game, int show_mines)
{
    static const int number_colors[9] = {
        TG_BBLACK, TG_BBLUE, TG_BGREEN, TG_BRED, TG_BMAGENTA,
        TG_BYELLOW, TG_BCYAN, TG_BWHITE, TG_WHITE
    };
    int cell_w = tg_width() >= 76 ? 4 : 3;
    int cell_h = tg_height() >= 40 ? 2 : 1;
    int board_w = MS_W * cell_w;
    int board_h = MS_H * cell_h;
    int ox = puzzle_center(tg_width(), board_w);
    int oy = 4 + puzzle_center(tg_height() - 6, board_h);
    char right[64];
    char best[16];
    char now[16];
    int x;
    int y;
    if (game->best_seconds > 0)
        puzzle_time_text(best, sizeof(best), game->best_seconds);
    else
        snprintf(best, sizeof(best), "--:--");
    puzzle_time_text(now, sizeof(now), ms_seconds(game));
    snprintf(right, sizeof(right), "Best time %s", best);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("MINESWEEPER", right);
    tg_textf(ox, oy - 2, TG_BWHITE, TG_BLACK,
             "Mines left: %d    Flags: %d    Time: %s    Revealed: %d/%d",
             MS_MINES - game->flags, game->flags, now,
             game->revealed_count, MS_CELLS - MS_MINES);
    tg_box(ox - 1, oy - 1, board_w + 2, board_h + 2, TG_BBLUE, TG_BLACK, NULL);
    for (y = 0; y < MS_H; y++) {
        for (x = 0; x < MS_W; x++) {
            int cell = ms_index(x, y);
            int px = ox + x * cell_w;
            int py = oy + y * cell_h;
            int cursor = x == game->cursor_x && y == game->cursor_y && !show_mines;
            int bg;
            char mark = ' ';
            int fg = TG_BWHITE;
            if (game->revealed[cell]) {
                bg = TG_BLACK;
                if (game->adjacent[cell] > 0) {
                    mark = (char)('0' + game->adjacent[cell]);
                    fg = number_colors[game->adjacent[cell]];
                } else {
                    mark = '.';
                    fg = TG_BBLACK;
                }
            } else if (show_mines && game->mine[cell]) {
                bg = cell == game->exploded ? TG_BRED : TG_RED;
                mark = '*';
                fg = TG_BWHITE;
                if (game->flagged[cell]) {
                    bg = TG_GREEN;
                    mark = 'F';
                }
            } else if (show_mines && game->flagged[cell]) {
                bg = TG_BBLACK;
                mark = 'X';
                fg = TG_BRED;
            } else {
                bg = (x + y) % 2 == 0 ? TG_BBLACK : TG_BLACK;
                if (game->flagged[cell]) {
                    mark = 'F';
                    fg = TG_BRED;
                }
            }
            if (cursor)
                bg = TG_BYELLOW;
            tg_fill(px, py, cell_w, cell_h, ' ', fg, bg);
            if (mark != ' ')
                tg_put(px + cell_w / 2, py, mark, cursor ? TG_BLACK : fg, bg);
            if (cursor && cell_h == 2)
                tg_put(px + cell_w / 2, py + 1, '^', TG_BLACK, bg);
        }
    }
    if (show_mines)
        tg_footer("Press any key to continue");
    else
        tg_footer("Arrows/WASD: move    Enter/Space: reveal (again = chord)    f: flag    r: restart    q: menu");
    tg_present();
}

static int ms_round(void)
{
    MsGame game;
    int finished = 0;
    int won = 0;
    char line1[64];
    char line2[64];
    char time_text[16];
    ms_init(&game);
    while (!finished) {
        int key;
        int cell;
        ms_draw(&game, 0);
        key = tg_read_key(200);
        if (key == TG_KEY_NONE)
            continue;
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_UP || key == 'w' || key == 'W')
            game.cursor_y = puzzle_clamp(game.cursor_y - 1, 0, MS_H - 1);
        else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
            game.cursor_y = puzzle_clamp(game.cursor_y + 1, 0, MS_H - 1);
        else if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
            game.cursor_x = puzzle_clamp(game.cursor_x - 1, 0, MS_W - 1);
        else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
            game.cursor_x = puzzle_clamp(game.cursor_x + 1, 0, MS_W - 1);
        else if (key == 'r' || key == 'R')
            ms_init(&game);
        else if (key == 'f' || key == 'F') {
            cell = ms_index(game.cursor_x, game.cursor_y);
            if (!game.revealed[cell]) {
                game.flagged[cell] = game.flagged[cell] ? 0 : 1;
                game.flags += game.flagged[cell] ? 1 : -1;
            }
        } else if (key == TG_KEY_ENTER || key == ' ') {
            cell = ms_index(game.cursor_x, game.cursor_y);
            if (game.flagged[cell])
                continue;
            if (!game.placed)
                ms_place(&game, game.cursor_x, game.cursor_y);
            if (game.revealed[cell]) {
                if (game.adjacent[cell] > 0 && ms_chord(&game, game.cursor_x, game.cursor_y) < 0)
                    finished = 1;
            } else if (game.mine[cell]) {
                game.exploded = cell;
                finished = 1;
            } else {
                ms_reveal(&game, game.cursor_x, game.cursor_y);
            }
            if (!finished && game.revealed_count >= MS_CELLS - MS_MINES) {
                won = 1;
                finished = 1;
            }
        }
    }
    game.final_seconds = ms_seconds(&game);
    if (game.final_seconds < 1)
        game.final_seconds = 1;
    if (won && game.final_seconds < 10000) {
        tg_score_set("minesweeper", 10000 - game.final_seconds);
        if (game.best_seconds == 0 || game.final_seconds < game.best_seconds)
            game.best_seconds = game.final_seconds;
    }
    ms_draw(&game, 1);
    if (tg_is_quit(tg_read_key(-1)))
        return 0;
    puzzle_time_text(time_text, sizeof(time_text), game.final_seconds);
    if (won) {
        snprintf(line1, sizeof(line1), "Field cleared in %s", time_text);
        if (game.best_seconds > 0) {
            char best[16];
            puzzle_time_text(best, sizeof(best), game.best_seconds);
            snprintf(line2, sizeof(line2), "Best time: %s", best);
        } else {
            snprintf(line2, sizeof(line2), "16x16 field, 40 mines");
        }
        return tg_end_screen("YOU WIN", line1, line2, TG_BGREEN);
    }
    snprintf(line1, sizeof(line1), "You hit a mine after %s", time_text);
    snprintf(line2, sizeof(line2), "Revealed %d of %d safe cells",
             game.revealed_count, MS_CELLS - MS_MINES);
    return tg_end_screen("BOOM", line1, line2, TG_BRED);
}

int game_minesweeper(void)
{
    while (ms_round())
        ;
    return 0;
}

typedef struct {
    int cell[16];
    int score;
    int best;
    int won;
    int keep_going;
    int moves;
} G2048;

static void g2048_spawn(G2048 *game)
{
    int empty[16];
    int count = 0;
    int i;
    for (i = 0; i < 16; i++) {
        if (game->cell[i] == 0)
            empty[count++] = i;
    }
    if (count == 0)
        return;
    game->cell[empty[tg_rand(count)]] = tg_rand(10) == 0 ? 4 : 2;
}

static void g2048_init(G2048 *game)
{
    memset(game, 0, sizeof(*game));
    game->best = tg_score_get("2048");
    g2048_spawn(game);
    g2048_spawn(game);
}

static int g2048_can_move(G2048 *game)
{
    int x;
    int y;
    for (y = 0; y < 4; y++) {
        for (x = 0; x < 4; x++) {
            int value = game->cell[y * 4 + x];
            if (value == 0)
                return 1;
            if (x < 3 && game->cell[y * 4 + x + 1] == value)
                return 1;
            if (y < 3 && game->cell[(y + 1) * 4 + x] == value)
                return 1;
        }
    }
    return 0;
}

static int g2048_move(G2048 *game, int dir)
{
    int before[16];
    int line;
    int i;
    memcpy(before, game->cell, sizeof(before));
    for (line = 0; line < 4; line++) {
        int values[4];
        int merged[4] = {0, 0, 0, 0};
        int count = 0;
        int out = 0;
        for (i = 0; i < 4; i++) {
            int x;
            int y;
            if (dir == 0) { x = line; y = i; }
            else if (dir == 1) { x = line; y = 3 - i; }
            else if (dir == 2) { x = i; y = line; }
            else { x = 3 - i; y = line; }
            if (game->cell[y * 4 + x] != 0)
                values[count++] = game->cell[y * 4 + x];
        }
        for (i = 0; i < count; i++) {
            if (i + 1 < count && values[i] == values[i + 1]) {
                merged[out] = values[i] * 2;
                game->score += merged[out];
                if (merged[out] >= 2048)
                    game->won = 1;
                i++;
            } else {
                merged[out] = values[i];
            }
            out++;
        }
        for (i = 0; i < 4; i++) {
            int x;
            int y;
            if (dir == 0) { x = line; y = i; }
            else if (dir == 1) { x = line; y = 3 - i; }
            else if (dir == 2) { x = i; y = line; }
            else { x = 3 - i; y = line; }
            game->cell[y * 4 + x] = merged[i];
        }
    }
    if (memcmp(before, game->cell, sizeof(before)) == 0)
        return 0;
    game->moves++;
    g2048_spawn(game);
    return 1;
}

static void g2048_colors(int value, int *fg, int *bg)
{
    *fg = TG_BWHITE;
    switch (value) {
    case 0: *bg = TG_BBLACK; *fg = TG_BBLACK; break;
    case 2: *bg = TG_WHITE; *fg = TG_BLACK; break;
    case 4: *bg = TG_BYELLOW; *fg = TG_BLACK; break;
    case 8: *bg = TG_YELLOW; *fg = TG_BLACK; break;
    case 16: *bg = TG_BRED; break;
    case 32: *bg = TG_RED; break;
    case 64: *bg = TG_BMAGENTA; break;
    case 128: *bg = TG_MAGENTA; break;
    case 256: *bg = TG_BBLUE; break;
    case 512: *bg = TG_BLUE; break;
    case 1024: *bg = TG_BCYAN; *fg = TG_BLACK; break;
    case 2048: *bg = TG_BGREEN; *fg = TG_BLACK; break;
    default: *bg = TG_BWHITE; *fg = TG_BLACK; break;
    }
}

static void g2048_draw(G2048 *game)
{
    int cell_w = tg_width() >= 70 ? 11 : 8;
    int cell_h = tg_height() >= 36 ? 5 : 3;
    int board_w = 4 * cell_w + 3;
    int board_h = 4 * cell_h + 3;
    int panel_w = tg_width() >= 92 ? 26 : 0;
    int ox = puzzle_center(tg_width(), board_w + (panel_w > 0 ? panel_w + 3 : 0));
    int oy = 3 + puzzle_center(tg_height() - 5, board_h);
    char right[64];
    int x;
    int y;
    snprintf(right, sizeof(right), "Score %d   Best %d", game->score,
             game->score > game->best ? game->score : game->best);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("2048", right);
    tg_box(ox - 1, oy - 1, board_w + 2, board_h + 2, TG_BYELLOW, TG_BLACK, NULL);
    for (y = 0; y < 4; y++) {
        for (x = 0; x < 4; x++) {
            int value = game->cell[y * 4 + x];
            int px = ox + x * (cell_w + 1);
            int py = oy + y * (cell_h + 1);
            int fg;
            int bg;
            char text[16];
            g2048_colors(value, &fg, &bg);
            tg_fill(px, py, cell_w, cell_h, ' ', fg, bg);
            if (value > 0) {
                snprintf(text, sizeof(text), "%d", value);
                tg_text(px + (cell_w - (int)strlen(text)) / 2, py + cell_h / 2,
                        text, fg, bg);
            } else {
                tg_put(px + cell_w / 2, py + cell_h / 2, '.', TG_WHITE, bg);
            }
        }
    }
    if (panel_w > 0) {
        int px = ox + board_w + 3;
        tg_box(px, oy - 1, panel_w, 13, TG_BBLUE, TG_BLACK, "SCORE");
        tg_textf(px + 2, oy + 1, TG_BWHITE, TG_BLACK, "Score: %d", game->score);
        tg_textf(px + 2, oy + 2, TG_WHITE, TG_BLACK, "Best:  %d",
                 game->score > game->best ? game->score : game->best);
        tg_textf(px + 2, oy + 3, TG_WHITE, TG_BLACK, "Moves: %d", game->moves);
        tg_text(px + 2, oy + 5, "Slide tiles with the", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 6, "arrow keys. Equal tiles", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 7, "merge into one.", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 9, "Reach the 2048 tile!", TG_BYELLOW, TG_BLACK);
    }
    tg_footer("Arrows/WASD: slide    r: restart    q: menu");
    tg_present();
}

static int g2048_win_prompt(G2048 *game)
{
    int width = 52;
    int height = 11;
    int x = puzzle_center(tg_width(), width);
    int y = puzzle_center(tg_height(), height);
    g2048_draw(game);
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BGREEN, TG_BLACK, NULL);
    tg_center(y + 2, "YOU MADE 2048!", TG_BGREEN, TG_BLACK);
    tg_center(y + 4, "Keep going for a higher score?", TG_BWHITE, TG_BLACK);
    tg_center(y + 7, "Enter: keep going    q: back to menu", TG_BYELLOW, TG_BLACK);
    tg_present();
    for (;;) {
        int key = tg_read_key(-1);
        if (key == TG_KEY_ENTER || key == ' ')
            return 1;
        if (tg_is_quit(key))
            return 0;
    }
}

static int g2048_round(void)
{
    G2048 game;
    char line1[64];
    char line2[64];
    g2048_init(&game);
    for (;;) {
        int key;
        int dir = -1;
        g2048_draw(&game);
        key = tg_read_key(-1);
        if (tg_is_quit(key)) {
            tg_score_set("2048", game.score);
            return 0;
        }
        if (key == 'r' || key == 'R') {
            tg_score_set("2048", game.score);
            g2048_init(&game);
            continue;
        }
        if (key == TG_KEY_UP || key == 'w' || key == 'W')
            dir = 0;
        else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
            dir = 1;
        else if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
            dir = 2;
        else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
            dir = 3;
        if (dir < 0)
            continue;
        if (!g2048_move(&game, dir))
            continue;
        if (game.won && !game.keep_going) {
            tg_score_set("2048", game.score);
            if (!g2048_win_prompt(&game))
                return 0;
            game.keep_going = 1;
        }
        if (!g2048_can_move(&game)) {
            tg_score_set("2048", game.score);
            if (game.score > game.best)
                game.best = game.score;
            g2048_draw(&game);
            snprintf(line1, sizeof(line1), "Final score: %d in %d moves",
                     game.score, game.moves);
            snprintf(line2, sizeof(line2), "Best score: %d", game.best);
            return tg_end_screen(game.won ? "2048 CHAMPION" : "GAME OVER",
                                 line1, line2, game.won ? TG_BGREEN : TG_BRED);
        }
    }
}

int game_2048(void)
{
    while (g2048_round())
        ;
    return 0;
}

#define SK_MAX_W 20
#define SK_MAX_H 14
#define SK_CELLS (SK_MAX_W * SK_MAX_H)
#define SK_UNDO_MAX 600

static const char *const sk_level_text[] = {
    "#######\n"
    "#     #\n"
    "#  $  #\n"
    "#  .  #\n"
    "#  @  #\n"
    "#######\n",
    "#########\n"
    "#       #\n"
    "# $   $ #\n"
    "#   #   #\n"
    "# .   . #\n"
    "#   @   #\n"
    "#########\n",
    "##########\n"
    "#        #\n"
    "#  $  .  #\n"
    "#  ##    #\n"
    "#  $  .  #\n"
    "#    @   #\n"
    "##########\n",
    "##########\n"
    "# .    . #\n"
    "#  $  $  #\n"
    "#   ##   #\n"
    "#  $  $  #\n"
    "# . @  . #\n"
    "##########\n",
    "############\n"
    "#          #\n"
    "#  $    $  #\n"
    "#  ##  ##  #\n"
    "#          #\n"
    "#  .    .  #\n"
    "#     @    #\n"
    "#  $    $  #\n"
    "#  .    .  #\n"
    "############\n",
    "##############\n"
    "#            #\n"
    "#  $  ##  $  #\n"
    "#     ##     #\n"
    "#  .      .  #\n"
    "#     @      #\n"
    "#  $      $  #\n"
    "#  .  ##  .  #\n"
    "#     ##     #\n"
    "##############\n"
};

#define SK_LEVELS ((int)(sizeof(sk_level_text) / sizeof(sk_level_text[0])))

typedef struct {
    unsigned char wall[SK_CELLS];
    unsigned char target[SK_CELLS];
    unsigned char box[SK_CELLS];
    int width;
    int height;
    int px;
    int py;
    int moves;
    int pushes;
    int boxes_total;
} SkGame;

typedef struct {
    unsigned char box[SK_CELLS];
    short px;
    short py;
    int moves;
    int pushes;
} SkUndo;

static SkUndo sk_undo_stack[SK_UNDO_MAX];
static int sk_undo_count;

static int sk_index(SkGame *game, int x, int y)
{
    return y * game->width + x;
}

static void sk_load(SkGame *game, int level)
{
    const char *text = sk_level_text[level];
    int x = 0;
    int y = 0;
    int i;
    memset(game, 0, sizeof(*game));
    sk_undo_count = 0;
    for (i = 0; text[i] != '\0'; i++) {
        if (text[i] == '\n') {
            if (x > game->width)
                game->width = x;
            x = 0;
            y++;
        } else {
            x++;
        }
    }
    game->height = y;
    x = 0;
    y = 0;
    for (i = 0; text[i] != '\0'; i++) {
        char ch = text[i];
        int cell;
        if (ch == '\n') {
            x = 0;
            y++;
            continue;
        }
        cell = y * game->width + x;
        if (ch == '#')
            game->wall[cell] = 1;
        else if (ch == '.')
            game->target[cell] = 1;
        else if (ch == '$') {
            game->box[cell] = 1;
            game->boxes_total++;
        } else if (ch == '*') {
            game->box[cell] = 1;
            game->target[cell] = 1;
            game->boxes_total++;
        } else if (ch == '@') {
            game->px = x;
            game->py = y;
        } else if (ch == '+') {
            game->px = x;
            game->py = y;
            game->target[cell] = 1;
        }
        x++;
    }
}

static int sk_boxes_placed(SkGame *game)
{
    int count = 0;
    int i;
    for (i = 0; i < game->width * game->height; i++) {
        if (game->box[i] && game->target[i])
            count++;
    }
    return count;
}

static int sk_solved(SkGame *game)
{
    return sk_boxes_placed(game) >= game->boxes_total;
}

static void sk_push_undo(SkGame *game)
{
    SkUndo *entry;
    if (sk_undo_count >= SK_UNDO_MAX) {
        memmove(&sk_undo_stack[0], &sk_undo_stack[1],
                sizeof(SkUndo) * (SK_UNDO_MAX - 1));
        sk_undo_count = SK_UNDO_MAX - 1;
    }
    entry = &sk_undo_stack[sk_undo_count++];
    memcpy(entry->box, game->box, SK_CELLS);
    entry->px = (short)game->px;
    entry->py = (short)game->py;
    entry->moves = game->moves;
    entry->pushes = game->pushes;
}

static void sk_undo(SkGame *game)
{
    SkUndo *entry;
    if (sk_undo_count <= 0)
        return;
    entry = &sk_undo_stack[--sk_undo_count];
    memcpy(game->box, entry->box, SK_CELLS);
    game->px = entry->px;
    game->py = entry->py;
    game->moves = entry->moves;
    game->pushes = entry->pushes;
}

static int sk_move(SkGame *game, int dx, int dy)
{
    int nx = game->px + dx;
    int ny = game->py + dy;
    int cell;
    if (nx < 0 || ny < 0 || nx >= game->width || ny >= game->height)
        return 0;
    cell = sk_index(game, nx, ny);
    if (game->wall[cell])
        return 0;
    if (game->box[cell]) {
        int bx = nx + dx;
        int by = ny + dy;
        int beyond;
        if (bx < 0 || by < 0 || bx >= game->width || by >= game->height)
            return 0;
        beyond = sk_index(game, bx, by);
        if (game->wall[beyond] || game->box[beyond])
            return 0;
        sk_push_undo(game);
        game->box[cell] = 0;
        game->box[beyond] = 1;
        game->pushes++;
    } else {
        sk_push_undo(game);
    }
    game->px = nx;
    game->py = ny;
    game->moves++;
    return 1;
}

static void sk_draw_cell(SkGame *game, int x, int y, int px, int py, int cw, int ch)
{
    int cell = sk_index(game, x, y);
    if (game->wall[cell]) {
        tg_fill(px, py, cw, ch, '#', TG_BBLUE, TG_BLUE);
        return;
    }
    tg_fill(px, py, cw, ch, ' ', TG_WHITE, TG_BLACK);
    if (game->box[cell]) {
        int bg = game->target[cell] ? TG_GREEN : TG_YELLOW;
        int fg = TG_BLACK;
        if (ch == 1) {
            tg_text(px, py, game->target[cell] ? "[*]" : "[$]", fg, bg);
            if (cw > 3)
                tg_put(px + 3, py, ' ', fg, bg);
        } else {
            int i;
            tg_put(px, py, '+', fg, bg);
            tg_put(px + cw - 1, py, '+', fg, bg);
            for (i = 1; i < cw - 1; i++)
                tg_put(px + i, py, '-', fg, bg);
            tg_put(px, py + 1, '|', fg, bg);
            tg_put(px + cw - 1, py + 1, '|', fg, bg);
            for (i = 1; i < cw - 1; i++)
                tg_put(px + i, py + 1, '$', fg, bg);
            if (game->target[cell] && cw > 2)
                tg_put(px + cw / 2, py + 1, '*', fg, bg);
        }
        return;
    }
    if (game->target[cell])
        tg_put(px + cw / 2, py + ch - 1, '.', TG_BRED, TG_BLACK);
    if (x == game->px && y == game->py) {
        if (ch == 2 && cw >= 4) {
            tg_text(px, py, "  O ", TG_BCYAN, TG_BLACK);
            tg_text(px, py + 1, " /|\\", TG_BCYAN, TG_BLACK);
        } else {
            tg_put(px + cw / 2, py, '@', TG_BCYAN, TG_BLACK);
        }
    }
}

static void sk_draw(SkGame *game, int level, int total_moves)
{
    int cw = tg_width() >= 84 ? 4 : 3;
    int ch = tg_height() >= 32 ? 2 : 1;
    int board_w = game->width * cw;
    int board_h = game->height * ch;
    int panel_w = tg_width() >= 96 ? 28 : 0;
    int ox = puzzle_center(tg_width(), board_w + (panel_w > 0 ? panel_w + 3 : 0));
    int oy = 3 + puzzle_center(tg_height() - 5, board_h);
    char right[64];
    int x;
    int y;
    snprintf(right, sizeof(right), "Level %d of %d", level + 1, SK_LEVELS);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("SOKOBAN", right);
    for (y = 0; y < game->height; y++)
        for (x = 0; x < game->width; x++)
            sk_draw_cell(game, x, y, ox + x * cw, oy + y * ch, cw, ch);
    if (panel_w > 0) {
        int px = ox + board_w + 3;
        tg_box(px, oy, panel_w, 15, TG_BBLUE, TG_BLACK, "WAREHOUSE");
        tg_textf(px + 2, oy + 2, TG_BWHITE, TG_BLACK, "Level:  %d / %d",
                 level + 1, SK_LEVELS);
        tg_textf(px + 2, oy + 3, TG_WHITE, TG_BLACK, "Boxes:  %d / %d placed",
                 sk_boxes_placed(game), game->boxes_total);
        tg_textf(px + 2, oy + 4, TG_WHITE, TG_BLACK, "Moves:  %d", game->moves);
        tg_textf(px + 2, oy + 5, TG_WHITE, TG_BLACK, "Pushes: %d", game->pushes);
        tg_textf(px + 2, oy + 6, TG_WHITE, TG_BLACK, "Total moves: %d", total_moves);
        tg_text(px + 2, oy + 8, "Push every box ($) onto", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 9, "a target (.). Boxes on", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 10, "target turn green.", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 12, "u: undo    r: restart", TG_BYELLOW, TG_BLACK);
    } else {
        tg_textf(ox, oy - 2, TG_BWHITE, TG_BLACK,
                 "Boxes %d/%d  Moves %d  Pushes %d",
                 sk_boxes_placed(game), game->boxes_total,
                 game->moves, game->pushes);
    }
    tg_footer("Arrows/WASD: move and push    u: undo    r: restart level    q: menu");
    tg_present();
}

static int sk_level_done_prompt(SkGame *game, int level)
{
    int width = 52;
    int height = 11;
    int x = puzzle_center(tg_width(), width);
    int y = puzzle_center(tg_height(), height);
    char line[64];
    tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
    tg_box(x, y, width, height, TG_BGREEN, TG_BLACK, NULL);
    tg_center(y + 2, "LEVEL COMPLETE!", TG_BGREEN, TG_BLACK);
    snprintf(line, sizeof(line), "Level %d solved in %d moves, %d pushes",
             level + 1, game->moves, game->pushes);
    tg_center(y + 4, line, TG_BWHITE, TG_BLACK);
    tg_center(y + 7, "Enter: next level    q: back to menu", TG_BYELLOW, TG_BLACK);
    tg_present();
    for (;;) {
        int key = tg_read_key(-1);
        if (key == TG_KEY_ENTER || key == ' ')
            return 1;
        if (tg_is_quit(key))
            return 0;
    }
}

static int sk_round(void)
{
    int level;
    int total_moves = 0;
    char line1[64];
    char line2[64];
    for (level = 0; level < SK_LEVELS; level++) {
        SkGame game;
        sk_load(&game, level);
        tg_score_set("sokoban", level + 1);
        for (;;) {
            int key;
            int dx = 0;
            int dy = 0;
            sk_draw(&game, level, total_moves + game.moves);
            key = tg_read_key(-1);
            if (tg_is_quit(key))
                return 0;
            if (key == 'u' || key == 'U') {
                sk_undo(&game);
                continue;
            }
            if (key == 'r' || key == 'R') {
                sk_load(&game, level);
                continue;
            }
            if (key == TG_KEY_UP || key == 'w' || key == 'W')
                dy = -1;
            else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
                dy = 1;
            else if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
                dx = -1;
            else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
                dx = 1;
            if (dx == 0 && dy == 0)
                continue;
            if (!sk_move(&game, dx, dy))
                continue;
            if (sk_solved(&game)) {
                total_moves += game.moves;
                sk_draw(&game, level, total_moves);
                if (level == SK_LEVELS - 1) {
                    tg_score_set("sokoban", SK_LEVELS);
                    snprintf(line1, sizeof(line1), "All %d levels solved!", SK_LEVELS);
                    snprintf(line2, sizeof(line2), "Total moves: %d", total_moves);
                    return tg_end_screen("WAREHOUSE MASTER", line1, line2, TG_BGREEN);
                }
                if (!sk_level_done_prompt(&game, level))
                    return 0;
                break;
            }
        }
    }
    return 0;
}

int game_sokoban(void)
{
    while (sk_round())
        ;
    return 0;
}

#define MEM_COLS 6
#define MEM_ROWS 4
#define MEM_CARDS (MEM_COLS * MEM_ROWS)
#define MEM_PAIRS (MEM_CARDS / 2)

typedef struct {
    int pair[MEM_CARDS];
    unsigned char state[MEM_CARDS];
    int cursor;
    int first_pick;
    int attempts;
    int pairs_found;
    int best;
    long start_ms;
    int started;
} MemGame;

static const char mem_symbols[MEM_PAIRS + 1] = "ABCDEFGHJKLM";
static const int mem_colors[MEM_PAIRS] = {
    TG_BRED, TG_BGREEN, TG_BYELLOW, TG_BBLUE, TG_BMAGENTA, TG_BCYAN,
    TG_RED, TG_GREEN, TG_YELLOW, TG_BLUE, TG_MAGENTA, TG_CYAN
};

static void mem_init(MemGame *game)
{
    int i;
    memset(game, 0, sizeof(*game));
    game->first_pick = -1;
    game->best = tg_score_get("memory");
    for (i = 0; i < MEM_CARDS; i++)
        game->pair[i] = i / 2;
    for (i = MEM_CARDS - 1; i > 0; i--) {
        int j = tg_rand(i + 1);
        int tmp = game->pair[i];
        game->pair[i] = game->pair[j];
        game->pair[j] = tmp;
    }
}

static int mem_seconds(MemGame *game)
{
    if (!game->started)
        return 0;
    return (int)((tg_now_ms() - game->start_ms) / 1000L);
}

static void mem_draw(MemGame *game)
{
    int card_w = tg_width() >= 96 ? 8 : 6;
    int card_h = tg_height() >= 38 ? 5 : 3;
    int gap = 2;
    int board_w = MEM_COLS * card_w + (MEM_COLS - 1) * gap;
    int board_h = MEM_ROWS * card_h + (MEM_ROWS - 1) * gap;
    int panel_w = tg_width() >= 104 ? 26 : 0;
    int ox = puzzle_center(tg_width(), board_w + (panel_w > 0 ? panel_w + 3 : 0));
    int oy = 3 + puzzle_center(tg_height() - 5, board_h);
    char right[64];
    char time_text[16];
    int i;
    puzzle_time_text(time_text, sizeof(time_text), mem_seconds(game));
    snprintf(right, sizeof(right), "Pairs %d/%d   Time %s",
             game->pairs_found, MEM_PAIRS, time_text);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("MEMORY", right);
    for (i = 0; i < MEM_CARDS; i++) {
        int cx = i % MEM_COLS;
        int cy = i / MEM_COLS;
        int px = ox + cx * (card_w + gap);
        int py = oy + cy * (card_h + gap);
        int cursor = i == game->cursor;
        if (game->state[i] == 0) {
            tg_fill(px, py, card_w, card_h, ' ', TG_BWHITE, TG_BLUE);
            tg_box(px, py, card_w, card_h, cursor ? TG_BYELLOW : TG_BBLUE,
                   TG_BLUE, NULL);
            tg_put(px + card_w / 2, py + card_h / 2, '?',
                   cursor ? TG_BYELLOW : TG_BWHITE, TG_BLUE);
        } else {
            int color = mem_colors[game->pair[i]];
            int bg = game->state[i] == 2 ? TG_GREEN : TG_BLACK;
            int fg = game->state[i] == 2 ? TG_BWHITE : color;
            char symbol = mem_symbols[game->pair[i]];
            tg_fill(px, py, card_w, card_h, ' ', fg, bg);
            tg_box(px, py, card_w, card_h, cursor ? TG_BYELLOW : color, bg, NULL);
            tg_put(px + 1, py + 1, symbol, fg, bg);
            tg_put(px + card_w - 2, py + card_h - 2, symbol, fg, bg);
            tg_put(px + card_w / 2, py + card_h / 2, symbol, fg, bg);
            if (card_w >= 8) {
                tg_put(px + card_w / 2 - 1, py + card_h / 2, symbol, fg, bg);
                tg_put(px + card_w / 2 + 1, py + card_h / 2, symbol, fg, bg);
            }
        }
        if (cursor) {
            tg_put(px - 1, py + card_h / 2, '>', TG_BYELLOW, TG_BLACK);
            tg_put(px + card_w, py + card_h / 2, '<', TG_BYELLOW, TG_BLACK);
        }
    }
    if (panel_w > 0) {
        int px = ox + board_w + 3;
        tg_box(px, oy, panel_w, 14, TG_BBLUE, TG_BLACK, "MATCH PAIRS");
        tg_textf(px + 2, oy + 2, TG_BWHITE, TG_BLACK, "Pairs:    %d / %d",
                 game->pairs_found, MEM_PAIRS);
        tg_textf(px + 2, oy + 3, TG_WHITE, TG_BLACK, "Attempts: %d", game->attempts);
        tg_textf(px + 2, oy + 4, TG_WHITE, TG_BLACK, "Time:     %s", time_text);
        tg_textf(px + 2, oy + 5, TG_WHITE, TG_BLACK, "Best score: %d", game->best);
        tg_text(px + 2, oy + 7, "Flip two cards. Matching", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 8, "pairs stay face up.", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 10, "Fewer attempts and a", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 11, "faster time score more.", TG_WHITE, TG_BLACK);
    }
    tg_footer("Arrows/WASD: move    Enter/Space: flip card    r: restart    q: menu");
    tg_present();
}

static int mem_round(void)
{
    MemGame game;
    char line1[64];
    char line2[64];
    char time_text[16];
    int seconds;
    int score;
    mem_init(&game);
    for (;;) {
        int key;
        int cx;
        int cy;
        mem_draw(&game);
        key = tg_read_key(250);
        if (key == TG_KEY_NONE)
            continue;
        if (tg_is_quit(key))
            return 0;
        cx = game.cursor % MEM_COLS;
        cy = game.cursor / MEM_COLS;
        if (key == TG_KEY_UP || key == 'w' || key == 'W')
            cy = puzzle_clamp(cy - 1, 0, MEM_ROWS - 1);
        else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
            cy = puzzle_clamp(cy + 1, 0, MEM_ROWS - 1);
        else if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
            cx = puzzle_clamp(cx - 1, 0, MEM_COLS - 1);
        else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
            cx = puzzle_clamp(cx + 1, 0, MEM_COLS - 1);
        else if (key == 'r' || key == 'R') {
            mem_init(&game);
            continue;
        } else if (key == TG_KEY_ENTER || key == ' ') {
            int card = game.cursor;
            if (game.state[card] != 0)
                continue;
            if (!game.started) {
                game.started = 1;
                game.start_ms = tg_now_ms();
            }
            game.state[card] = 1;
            if (game.first_pick < 0) {
                game.first_pick = card;
            } else {
                int first = game.first_pick;
                game.first_pick = -1;
                game.attempts++;
                mem_draw(&game);
                if (game.pair[first] == game.pair[card]) {
                    if (puzzle_wait(350))
                        return 0;
                    game.state[first] = 2;
                    game.state[card] = 2;
                    game.pairs_found++;
                } else {
                    if (puzzle_wait(900))
                        return 0;
                    game.state[first] = 0;
                    game.state[card] = 0;
                }
                if (game.pairs_found >= MEM_PAIRS)
                    break;
            }
            continue;
        } else {
            continue;
        }
        game.cursor = cy * MEM_COLS + cx;
    }
    seconds = mem_seconds(&game);
    score = 6000 - seconds * 10 - game.attempts * 50;
    if (score < 100)
        score = 100;
    tg_score_set("memory", score);
    if (score > game.best)
        game.best = score;
    mem_draw(&game);
    puzzle_time_text(time_text, sizeof(time_text), seconds);
    snprintf(line1, sizeof(line1), "All pairs in %d attempts, %s",
             game.attempts, time_text);
    snprintf(line2, sizeof(line2), "Score: %d    Best: %d", score, game.best);
    return tg_end_screen("PERFECT MEMORY", line1, line2, TG_BGREEN);
}

int game_memory(void)
{
    while (mem_round())
        ;
    return 0;
}

#define SIMON_MAX 128

typedef struct {
    int sequence[SIMON_MAX];
    int length;
    int best;
    int selector;
} SimonGame;

static const int simon_dim[4] = {TG_GREEN, TG_RED, TG_YELLOW, TG_BLUE};
static const int simon_bright[4] = {TG_BGREEN, TG_BRED, TG_BYELLOW, TG_BBLUE};
static const char *const simon_names[4] = {"GREEN", "RED", "YELLOW", "BLUE"};

static void simon_draw(SimonGame *game, int lit, int show_selector, const char *status)
{
    int panel_w = tg_width() >= 76 ? 26 : 18;
    int panel_h = tg_height() >= 34 ? 10 : 7;
    int gap = 3;
    int board_w = panel_w * 2 + gap;
    int board_h = panel_h * 2 + gap;
    int ox = puzzle_center(tg_width(), board_w);
    int oy = 4 + puzzle_center(tg_height() - 7, board_h);
    char right[64];
    int i;
    snprintf(right, sizeof(right), "Round %d   Best %d",
             game->length, game->best);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("SIMON", right);
    tg_center(oy - 2, status, TG_BYELLOW, TG_BLACK);
    for (i = 0; i < 4; i++) {
        int px = ox + (i % 2) * (panel_w + gap);
        int py = oy + (i / 2) * (panel_h + gap);
        int bg = i == lit ? simon_bright[i] : simon_dim[i];
        int fg = i == lit ? TG_BLACK : TG_BWHITE;
        char label[32];
        tg_fill(px, py, panel_w, panel_h, ' ', fg, bg);
        tg_box(px, py, panel_w, panel_h, simon_bright[i], bg, NULL);
        if (show_selector && i == game->selector)
            tg_box(px - 1, py - 1, panel_w + 2, panel_h + 2, TG_BYELLOW, TG_BLACK, NULL);
        snprintf(label, sizeof(label), "[ %d ]  %s", i + 1, simon_names[i]);
        tg_text(px + (panel_w - (int)strlen(label)) / 2, py + panel_h / 2,
                label, fg, bg);
        if (i == lit)
            tg_text(px + (panel_w - 5) / 2, py + panel_h / 2 + 2, "* * *", fg, bg);
    }
    tg_footer("Keys 1-4: press panel    Arrows + Enter: select and press    q: menu");
    tg_present();
}

static int simon_flash(SimonGame *game, int panel, int on_ms, const char *status)
{
    simon_draw(game, panel, 0, status);
    if (puzzle_wait(on_ms))
        return 1;
    simon_draw(game, -1, 0, status);
    return 0;
}

static int simon_round(void)
{
    SimonGame game;
    char status[64];
    char line1[64];
    char line2[64];
    int score;
    memset(&game, 0, sizeof(game));
    game.best = tg_score_get("simon");
    game.length = 1;
    game.sequence[0] = tg_rand(4);
    simon_draw(&game, -1, 0, "Watch the sequence, then repeat it. Press Enter to start.");
    for (;;) {
        int key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_ENTER || key == ' ')
            break;
    }
    for (;;) {
        int i;
        int on_ms = 460 - game.length * 18;
        if (on_ms < 180)
            on_ms = 180;
        snprintf(status, sizeof(status), "Watch...  (round %d)", game.length);
        simon_draw(&game, -1, 0, status);
        if (puzzle_wait(550))
            return 0;
        for (i = 0; i < game.length; i++) {
            if (simon_flash(&game, game.sequence[i], on_ms, status))
                return 0;
            if (puzzle_wait(150))
                return 0;
        }
        for (i = 0; i < game.length; i++) {
            int pressed = -1;
            snprintf(status, sizeof(status), "Your turn: %d of %d",
                     i + 1, game.length);
            while (pressed < 0) {
                int key;
                simon_draw(&game, -1, 1, status);
                key = tg_read_key(-1);
                if (tg_is_quit(key))
                    return 0;
                if (key >= '1' && key <= '4')
                    pressed = key - '1';
                else if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
                    game.selector &= ~1;
                else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
                    game.selector |= 1;
                else if (key == TG_KEY_UP || key == 'w' || key == 'W')
                    game.selector &= ~2;
                else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
                    game.selector |= 2;
                else if (key == TG_KEY_ENTER || key == ' ')
                    pressed = game.selector;
            }
            game.selector = pressed;
            if (pressed != game.sequence[i]) {
                int flash;
                score = game.length - 1;
                tg_score_set("simon", score);
                if (score > game.best)
                    game.best = score;
                simon_draw(&game, pressed, 0, "Wrong panel!");
                if (puzzle_wait(700))
                    return 0;
                for (flash = 0; flash < 3; flash++) {
                    if (simon_flash(&game, game.sequence[i], 300,
                                    "That was the right panel."))
                        return 0;
                    if (puzzle_wait(180))
                        return 0;
                }
                snprintf(line1, sizeof(line1), "You repeated %d in a row", score);
                snprintf(line2, sizeof(line2), "Best sequence: %d", game.best);
                return tg_end_screen("GAME OVER", line1, line2, TG_BRED);
            }
            if (simon_flash(&game, pressed, 220, status))
                return 0;
        }
        score = game.length;
        tg_score_set("simon", score);
        if (score > game.best)
            game.best = score;
        if (game.length >= SIMON_MAX) {
            snprintf(line1, sizeof(line1), "You repeated all %d panels!", SIMON_MAX);
            snprintf(line2, sizeof(line2), "Best sequence: %d", game.best);
            return tg_end_screen("SIMON MASTER", line1, line2, TG_BGREEN);
        }
        simon_draw(&game, -1, 0, "Correct! One more panel joins the sequence.");
        if (puzzle_wait(700))
            return 0;
        game.sequence[game.length] = tg_rand(4);
        game.length++;
    }
}

int game_simon(void)
{
    while (simon_round())
        ;
    return 0;
}

typedef struct {
    const char *word;
    const char *hint;
} HangWord;

static const HangWord hang_words[] = {
    {"ELEPHANT", "animal"}, {"PENGUIN", "animal"}, {"GIRAFFE", "animal"},
    {"DOLPHIN", "animal"}, {"OCTOPUS", "animal"}, {"BUTTERFLY", "animal"},
    {"KANGAROO", "animal"}, {"CROCODILE", "animal"}, {"HEDGEHOG", "animal"},
    {"BANANA", "food"}, {"CHOCOLATE", "food"}, {"SPAGHETTI", "food"},
    {"PINEAPPLE", "food"}, {"STRAWBERRY", "food"}, {"CUCUMBER", "food"},
    {"AVOCADO", "food"}, {"PANCAKE", "food"}, {"MUSHROOM", "food"},
    {"COMPUTER", "technology"}, {"KEYBOARD", "technology"},
    {"INTERNET", "technology"}, {"SOFTWARE", "technology"},
    {"ROBOT", "technology"}, {"SATELLITE", "technology"},
    {"TELESCOPE", "technology"}, {"BATTERY", "technology"},
    {"MOUNTAIN", "nature"}, {"RAINBOW", "nature"}, {"WATERFALL", "nature"},
    {"VOLCANO", "nature"}, {"LIGHTNING", "nature"}, {"SNOWFLAKE", "nature"},
    {"DESERT", "nature"}, {"JUNGLE", "nature"}, {"OCEAN", "nature"},
    {"GUITAR", "music"}, {"PIANO", "music"}, {"TRUMPET", "music"},
    {"VIOLIN", "music"}, {"ORCHESTRA", "music"}, {"MELODY", "music"},
    {"LIBRARY", "place"}, {"CASTLE", "place"}, {"AIRPORT", "place"},
    {"MUSEUM", "place"}, {"PYRAMID", "place"}, {"LIGHTHOUSE", "place"},
    {"BICYCLE", "vehicle"}, {"AIRPLANE", "vehicle"}, {"SUBMARINE", "vehicle"},
    {"HELICOPTER", "vehicle"}, {"TRAIN", "vehicle"}, {"SAILBOAT", "vehicle"},
    {"ADVENTURE", "idea"}, {"MYSTERY", "idea"}, {"TREASURE", "idea"},
    {"JOURNEY", "idea"}, {"FRIENDSHIP", "idea"}, {"COURAGE", "idea"},
    {"WIZARD", "story"}, {"DRAGON", "story"}, {"PRINCESS", "story"},
    {"PIRATE", "story"}, {"KNIGHT", "story"}, {"UNICORN", "story"}
};

#define HANG_WORD_COUNT ((int)(sizeof(hang_words) / sizeof(hang_words[0])))
#define HANG_MAX_ERRORS 6

typedef struct {
    int wins;
    int losses;
    int streak;
    int best_wins;
    int last_index;
} HangSession;

typedef struct {
    const HangWord *entry;
    unsigned char guessed[26];
    int errors;
    int revealed;
} HangGame;

static void hang_draw(HangSession *session, HangGame *game, int finished)
{
    int word_len = (int)strlen(game->entry->word);
    int gallows_x = puzzle_center(tg_width(), 84);
    int gallows_y = 5 + puzzle_center(tg_height() - 24, 10);
    int word_x = gallows_x + 26;
    int word_y = gallows_y + 4;
    int letters_y = gallows_y + 15;
    char right[64];
    int i;
    snprintf(right, sizeof(right), "Wins %d   Losses %d   Streak %d",
             session->wins, session->losses, session->streak);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("HANGMAN", right);
    tg_text(gallows_x, gallows_y, "   +------+", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 1, "   |      |", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 2, "   |", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 3, "   |", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 4, "   |", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 5, "   |", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 6, "   |", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 7, "   |", TG_BWHITE, TG_BLACK);
    tg_text(gallows_x, gallows_y + 8, "  ==========", TG_BWHITE, TG_BLACK);
    if (game->errors >= 1)
        tg_put(gallows_x + 10, gallows_y + 2, 'O', TG_BYELLOW, TG_BLACK);
    if (game->errors >= 2)
        tg_put(gallows_x + 10, gallows_y + 3, '|', TG_BYELLOW, TG_BLACK);
    if (game->errors >= 3)
        tg_put(gallows_x + 9, gallows_y + 3, '/', TG_BYELLOW, TG_BLACK);
    if (game->errors >= 4)
        tg_put(gallows_x + 11, gallows_y + 3, '\\', TG_BYELLOW, TG_BLACK);
    if (game->errors >= 2)
        tg_put(gallows_x + 10, gallows_y + 4, '|', TG_BYELLOW, TG_BLACK);
    if (game->errors >= 5)
        tg_put(gallows_x + 9, gallows_y + 5, '/', TG_BYELLOW, TG_BLACK);
    if (game->errors >= 6)
        tg_put(gallows_x + 11, gallows_y + 5, '\\', TG_BYELLOW, TG_BLACK);
    tg_textf(word_x, gallows_y, TG_BCYAN, TG_BLACK, "Hint: %s (%d letters)",
             game->entry->hint, word_len);
    tg_textf(word_x, gallows_y + 1, game->errors >= 5 ? TG_BRED : TG_WHITE,
             TG_BLACK, "Wrong guesses: %d / %d", game->errors, HANG_MAX_ERRORS);
    for (i = 0; i < word_len; i++) {
        char letter = game->entry->word[i];
        int known = game->guessed[letter - 'A'];
        int px = word_x + i * 4;
        if (known)
            tg_put(px + 1, word_y, letter, TG_BGREEN, TG_BLACK);
        else if (finished)
            tg_put(px + 1, word_y, letter, TG_BRED, TG_BLACK);
        tg_text(px, word_y + 1, "___", TG_BWHITE, TG_BLACK);
    }
    tg_center(letters_y - 2, "Letters:", TG_WHITE, TG_BLACK);
    for (i = 0; i < 26; i++) {
        int row = i / 13;
        int col = i % 13;
        int px = puzzle_center(tg_width(), 13 * 4) + col * 4;
        int py = letters_y + row * 2;
        int fg = TG_WHITE;
        int bg = TG_BLACK;
        if (game->guessed[i]) {
            if (strchr(game->entry->word, 'A' + i) != NULL) {
                fg = TG_BLACK;
                bg = TG_GREEN;
            } else {
                fg = TG_BLACK;
                bg = TG_RED;
            }
        }
        tg_fill(px, py, 3, 1, ' ', fg, bg);
        tg_put(px + 1, py, (char)('A' + i), fg, bg);
    }
    if (finished)
        tg_footer("Press any key to continue");
    else
        tg_footer("Type a letter to guess (q is a guess!)    Esc: back to menu");
    tg_present();
}

static int hang_round(HangSession *session)
{
    HangGame game;
    int index;
    int won;
    char line1[64];
    char line2[64];
    memset(&game, 0, sizeof(game));
    do {
        index = tg_rand(HANG_WORD_COUNT);
    } while (index == session->last_index && HANG_WORD_COUNT > 1);
    session->last_index = index;
    game.entry = &hang_words[index];
    for (;;) {
        int key;
        int letter;
        hang_draw(session, &game, 0);
        key = tg_read_key(-1);
        if (key == TG_KEY_ESC || key == TG_KEY_CTRL_C)
            return 0;
        if (key < 32 || key > 126 || !isalpha(key))
            continue;
        letter = toupper(key) - 'A';
        if (game.guessed[letter])
            continue;
        game.guessed[letter] = 1;
        if (strchr(game.entry->word, 'A' + letter) != NULL) {
            int i;
            game.revealed = 0;
            for (i = 0; game.entry->word[i] != '\0'; i++) {
                if (game.guessed[game.entry->word[i] - 'A'])
                    game.revealed++;
            }
            if (game.revealed >= (int)strlen(game.entry->word)) {
                won = 1;
                break;
            }
        } else {
            game.errors++;
            if (game.errors >= HANG_MAX_ERRORS) {
                won = 0;
                break;
            }
        }
    }
    if (won) {
        session->wins++;
        session->streak++;
        tg_score_set("hangman", session->wins);
        if (session->wins > session->best_wins)
            session->best_wins = session->wins;
    } else {
        session->losses++;
        session->streak = 0;
    }
    hang_draw(session, &game, 1);
    {
        int key = tg_read_key(-1);
        if (key == TG_KEY_ESC || key == TG_KEY_CTRL_C)
            return 0;
    }
    snprintf(line1, sizeof(line1), "The word was %s", game.entry->word);
    snprintf(line2, sizeof(line2), "Session: %d wins, %d losses, best %d wins",
             session->wins, session->losses, session->best_wins);
    return tg_end_screen(won ? "YOU SAVED HIM" : "HANGED", line1, line2,
                         won ? TG_BGREEN : TG_BRED);
}

int game_hangman(void)
{
    HangSession session;
    memset(&session, 0, sizeof(session));
    session.best_wins = tg_score_get("hangman");
    session.last_index = -1;
    while (hang_round(&session))
        ;
    return 0;
}

#define TYPE_MAX_ACTIVE 10

static const char *const type_words[] = {
    "cat", "dog", "sun", "moon", "star", "tree", "fish", "bird",
    "code", "game", "jump", "run", "fast", "blue", "red", "green",
    "apple", "house", "water", "light", "music", "happy", "quick",
    "brown", "jumps", "lazy", "river", "stone", "cloud", "storm",
    "keyboard", "computer", "terminal", "program", "window", "screen",
    "puzzle", "dragon", "castle", "forest", "planet", "rocket",
    "banana", "orange", "purple", "silver", "golden", "winter",
    "summer", "spring", "autumn", "garden", "bridge", "tunnel",
    "wizard", "knight", "pirate", "treasure", "journey", "mystery",
    "velocity", "gravity", "quantum", "network", "database", "function",
    "variable", "compiler", "hardware", "software", "internet", "security",
    "adventure", "butterfly", "chocolate", "elephant", "pineapple",
    "strawberry", "waterfall", "lightning", "mountain", "telescope"
};

#define TYPE_WORD_COUNT ((int)(sizeof(type_words) / sizeof(type_words[0])))

typedef struct {
    int active;
    char text[16];
    int len;
    int x;
    int y_milli;
    int speed_milli;
} TypeWord;

typedef struct {
    TypeWord words[TYPE_MAX_ACTIVE];
    int target;
    int progress;
    int score;
    int best;
    int lives;
    int destroyed;
    int missed;
    int correct_keys;
    int wrong_keys;
    long spawn_at_ms;
    long error_until_ms;
    char message[64];
} TypeGame;

static int type_level(TypeGame *game)
{
    return game->destroyed / 8 + 1;
}

static int type_accuracy(TypeGame *game)
{
    int total = game->correct_keys + game->wrong_keys;
    if (total == 0)
        return 100;
    return game->correct_keys * 100 / total;
}

static void type_spawn(TypeGame *game, int field_x, int field_w)
{
    int slot = -1;
    int i;
    int attempt;
    for (i = 0; i < TYPE_MAX_ACTIVE; i++) {
        if (!game->words[i].active) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return;
    for (attempt = 0; attempt < 24; attempt++) {
        const char *word = type_words[tg_rand(TYPE_WORD_COUNT)];
        int clash = 0;
        int len = (int)strlen(word);
        int x;
        for (i = 0; i < TYPE_MAX_ACTIVE; i++) {
            if (game->words[i].active && game->words[i].text[0] == word[0])
                clash = 1;
        }
        if (clash && attempt < 16)
            continue;
        x = field_x + tg_rand(field_w - len > 0 ? field_w - len : 1);
        for (i = 0; i < TYPE_MAX_ACTIVE; i++) {
            if (game->words[i].active && game->words[i].y_milli < 3000 &&
                x < game->words[i].x + game->words[i].len + 2 &&
                game->words[i].x < x + len + 2)
                clash = 1;
        }
        if (clash && attempt < 16)
            continue;
        game->words[slot].active = 1;
        snprintf(game->words[slot].text, sizeof(game->words[slot].text),
                 "%s", word);
        game->words[slot].len = len;
        game->words[slot].x = x;
        game->words[slot].y_milli = 3000;
        game->words[slot].speed_milli =
            2400 + type_level(game) * 320 + tg_rand(700);
        if (game->words[slot].speed_milli > 7200)
            game->words[slot].speed_milli = 7200;
        return;
    }
}

static void type_draw(TypeGame *game, int field_x, int field_w, int ground_y)
{
    char right[80];
    int i;
    snprintf(right, sizeof(right), "Score %d   Best %d   Lives %d",
             game->score, game->score > game->best ? game->score : game->best,
             game->lives);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("TYPING RAIN", right);
    tg_textf(field_x, 2, TG_WHITE, TG_BLACK,
             "Level %d    Destroyed %d    Missed %d    Accuracy %d%%",
             type_level(game), game->destroyed, game->missed,
             type_accuracy(game));
    if (game->message[0] != '\0')
        tg_text(field_x + 52, 2, game->message, TG_BRED, TG_BLACK);
    tg_fill(field_x - 1, 3, 1, ground_y - 3, '|', TG_BBLUE, TG_BLACK);
    tg_fill(field_x + field_w, 3, 1, ground_y - 3, '|', TG_BBLUE, TG_BLACK);
    for (i = 0; i < TYPE_MAX_ACTIVE; i++) {
        TypeWord *word = &game->words[i];
        int row;
        int fg;
        int bg = TG_BLACK;
        if (!word->active)
            continue;
        row = word->y_milli / 1000;
        fg = row >= ground_y - 8 ? TG_BRED : TG_BWHITE;
        if (i == game->target)
            bg = TG_BBLACK;
        tg_text(word->x, row, word->text, fg, bg);
        if (i == game->target && game->progress > 0) {
            int j;
            for (j = 0; j < game->progress && j < word->len; j++)
                tg_put(word->x + j, row, word->text[j], TG_BGREEN, bg);
        }
    }
    tg_fill(field_x - 1, ground_y, field_w + 2, 1, '=', TG_BYELLOW, TG_BLACK);
    tg_text(field_x, ground_y + 1, "Type: ", TG_BCYAN, TG_BLACK);
    if (game->target >= 0) {
        TypeWord *word = &game->words[game->target];
        int j;
        for (j = 0; j < game->progress && j < word->len; j++)
            tg_put(field_x + 6 + j, ground_y + 1, word->text[j],
                   TG_BGREEN, TG_BLACK);
        tg_put(field_x + 6 + game->progress, ground_y + 1, '_',
               TG_BYELLOW, TG_BLACK);
    } else {
        tg_put(field_x + 6, ground_y + 1, '_', TG_BYELLOW, TG_BLACK);
    }
    if (tg_now_ms() < game->error_until_ms)
        tg_text(field_x + 24, ground_y + 1, "wrong key!", TG_BRED, TG_BLACK);
    tg_footer("Type the falling words to destroy them (q is a letter!)    Esc: back to menu");
    tg_present();
}

static int type_round(void)
{
    TypeGame game;
    int field_w = tg_width() - 16;
    int field_x;
    int ground_y = tg_height() - 4;
    long last_ms;
    char line1[64];
    char line2[64];
    if (field_w > 104)
        field_w = 104;
    if (field_w < 40)
        field_w = 40;
    field_x = puzzle_center(tg_width(), field_w);
    memset(&game, 0, sizeof(game));
    game.target = -1;
    game.lives = 5;
    game.best = tg_score_get("typing");
    type_draw(&game, field_x, field_w, ground_y);
    {
        int width = 58;
        int height = 11;
        int x = puzzle_center(tg_width(), width);
        int y = puzzle_center(tg_height(), height);
        tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
        tg_box(x, y, width, height, TG_BCYAN, TG_BLACK, NULL);
        tg_center(y + 2, "TYPING RAIN", TG_BCYAN, TG_BLACK);
        tg_center(y + 4, "Words fall from the sky. Type a word", TG_BWHITE, TG_BLACK);
        tg_center(y + 5, "to destroy it before it lands. You have 5 lives.", TG_WHITE, TG_BLACK);
        tg_center(y + 8, "Enter: start    Esc: back to menu", TG_BYELLOW, TG_BLACK);
        tg_present();
        for (;;) {
            int key = tg_read_key(-1);
            if (key == TG_KEY_ESC || key == TG_KEY_CTRL_C)
                return 0;
            if (key == TG_KEY_ENTER || key == ' ')
                break;
        }
    }
    game.spawn_at_ms = tg_now_ms();
    last_ms = tg_now_ms();
    while (game.lives > 0) {
        int key;
        long now;
        long dt;
        int i;
        int active_count = 0;
        type_draw(&game, field_x, field_w, ground_y);
        key = tg_read_key(40);
        now = tg_now_ms();
        dt = now - last_ms;
        last_ms = now;
        if (dt > 250)
            dt = 250;
        if (key == TG_KEY_ESC || key == TG_KEY_CTRL_C) {
            tg_score_set("typing", game.score);
            return 0;
        }
        if (key == TG_KEY_BACKSPACE || key == 8) {
            if (game.progress > 0)
                game.progress--;
            else
                game.target = -1;
        } else if (key >= 32 && key < 127 && isalpha(key)) {
            int letter = tolower(key);
            if (game.target < 0) {
                int best_slot = -1;
                int best_y = -1;
                for (i = 0; i < TYPE_MAX_ACTIVE; i++) {
                    if (game.words[i].active &&
                        game.words[i].text[0] == letter &&
                        game.words[i].y_milli > best_y) {
                        best_y = game.words[i].y_milli;
                        best_slot = i;
                    }
                }
                if (best_slot >= 0) {
                    game.target = best_slot;
                    game.progress = 1;
                    game.correct_keys++;
                } else {
                    game.wrong_keys++;
                    game.error_until_ms = now + 500;
                }
            } else {
                TypeWord *word = &game.words[game.target];
                if (game.progress < word->len &&
                    word->text[game.progress] == letter) {
                    game.progress++;
                    game.correct_keys++;
                } else {
                    game.wrong_keys++;
                    game.error_until_ms = now + 500;
                }
            }
            if (game.target >= 0 &&
                game.progress >= game.words[game.target].len) {
                TypeWord *word = &game.words[game.target];
                game.score += word->len * 10 + type_level(&game) * 5;
                game.destroyed++;
                snprintf(game.message, sizeof(game.message), "+%d",
                         word->len * 10 + type_level(&game) * 5);
                word->active = 0;
                game.target = -1;
                game.progress = 0;
            }
        }
        for (i = 0; i < TYPE_MAX_ACTIVE; i++) {
            if (game.words[i].active)
                active_count++;
        }
        if (now >= game.spawn_at_ms &&
            active_count < 3 + type_level(&game) &&
            active_count < TYPE_MAX_ACTIVE) {
            int interval = 1900 - type_level(&game) * 150;
            if (interval < 700)
                interval = 700;
            type_spawn(&game, field_x, field_w);
            game.spawn_at_ms = now + interval + tg_rand(400);
        }
        for (i = 0; i < TYPE_MAX_ACTIVE; i++) {
            TypeWord *word = &game.words[i];
            if (!word->active)
                continue;
            word->y_milli += (int)((long)word->speed_milli * dt / 1000L);
            if (word->y_milli / 1000 >= ground_y) {
                word->active = 0;
                game.lives--;
                game.missed++;
                snprintf(game.message, sizeof(game.message),
                         "Landed: %s", word->text);
                if (game.target == i) {
                    game.target = -1;
                    game.progress = 0;
                }
            }
        }
    }
    tg_score_set("typing", game.score);
    if (game.score > game.best)
        game.best = game.score;
    type_draw(&game, field_x, field_w, ground_y);
    snprintf(line1, sizeof(line1), "Score: %d   Words destroyed: %d",
             game.score, game.destroyed);
    snprintf(line2, sizeof(line2), "Accuracy: %d%%   Best score: %d",
             type_accuracy(&game), game.best);
    return tg_end_screen("THE RAIN WINS", line1, line2, TG_BRED);
}

int game_typing(void)
{
    while (type_round())
        ;
    return 0;
}

typedef struct {
    int deck[52];
    int deck_pos;
    int player[12];
    int player_count;
    int dealer[12];
    int dealer_count;
    int chips;
    int bet;
    int best_chips;
    int hands;
    int won;
    int lost;
    int pushed;
    int blackjacks;
    int dealer_hidden;
    char message[80];
} BjGame;

static void bj_shuffle(BjGame *game)
{
    int i;
    for (i = 0; i < 52; i++)
        game->deck[i] = i;
    for (i = 51; i > 0; i--) {
        int j = tg_rand(i + 1);
        int tmp = game->deck[i];
        game->deck[i] = game->deck[j];
        game->deck[j] = tmp;
    }
    game->deck_pos = 0;
}

static int bj_deal_card(BjGame *game)
{
    if (game->deck_pos >= 52)
        bj_shuffle(game);
    return game->deck[game->deck_pos++];
}

static int bj_hand_value(int *cards, int count, int *soft)
{
    int total = 0;
    int aces = 0;
    int i;
    for (i = 0; i < count; i++) {
        int rank = cards[i] % 13;
        if (rank == 0) {
            total += 11;
            aces++;
        } else if (rank >= 10) {
            total += 10;
        } else {
            total += rank + 1;
        }
    }
    if (soft != NULL)
        *soft = 0;
    while (total > 21 && aces > 0) {
        total -= 10;
        aces--;
    }
    if (soft != NULL && aces > 0)
        *soft = 1;
    return total;
}

static void bj_rank_text(int card, char *buffer, int size)
{
    static const char *const ranks[13] = {
        "A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"
    };
    snprintf(buffer, (size_t)size, "%s", ranks[card % 13]);
}

static void bj_draw_card(int x, int y, int card, int face_up, int height)
{
    int width = 9;
    char rank[4];
    char suit;
    int fg;
    if (!face_up) {
        int i;
        int j;
        tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLUE);
        tg_box(x, y, width, height, TG_BWHITE, TG_BLUE, NULL);
        for (j = 1; j < height - 1; j++)
            for (i = 1; i < width - 1; i++)
                tg_put(x + i, y + j, (i + j) % 2 == 0 ? '#' : '+',
                       TG_BCYAN, TG_BLUE);
        return;
    }
    suit = "SHDC"[card / 13];
    fg = (suit == 'H' || suit == 'D') ? TG_BRED : TG_BLACK;
    bj_rank_text(card, rank, sizeof(rank));
    tg_fill(x, y, width, height, ' ', fg, TG_BWHITE);
    tg_box(x, y, width, height, TG_BLACK, TG_BWHITE, NULL);
    tg_text(x + 1, y + 1, rank, fg, TG_BWHITE);
    tg_put(x + 2, y + 1, suit, fg, TG_BWHITE);
    if (height >= 7) {
        tg_put(x + width / 2, y + height / 2, suit, fg, TG_BWHITE);
        tg_text(x + width - 1 - (int)strlen(rank), y + height - 2,
                rank, fg, TG_BWHITE);
    } else {
        tg_put(x + width / 2, y + height / 2, suit, fg, TG_BWHITE);
    }
}

static void bj_draw_hand(BjGame *game, int *cards, int count, int y,
                         int hide_second, int card_h)
{
    int total_w = count * 10 - 1;
    int ox = puzzle_center(tg_width(), total_w);
    int i;
    (void)game;
    for (i = 0; i < count; i++)
        bj_draw_card(ox + i * 10, y, cards[i],
                     !(hide_second && i == 1), card_h);
}

static void bj_draw(BjGame *game, const char *footer)
{
    int card_h = tg_height() >= 38 ? 7 : 5;
    int dealer_y = 5;
    int player_y = dealer_y + card_h + 4;
    char right[80];
    int dealer_value;
    int player_value;
    int soft = 0;
    snprintf(right, sizeof(right), "Chips %d   Bet %d   Best %d",
             game->chips, game->bet, game->best_chips);
    tg_clear(TG_WHITE, TG_GREEN);
    tg_header("BLACKJACK", right);
    tg_textf(4, 2, TG_BWHITE, TG_GREEN,
             "Hands %d   Won %d   Lost %d   Push %d   Blackjacks %d",
             game->hands, game->won, game->lost, game->pushed,
             game->blackjacks);
    tg_center(dealer_y - 1, "DEALER", TG_BYELLOW, TG_GREEN);
    if (game->dealer_count > 0) {
        bj_draw_hand(game, game->dealer, game->dealer_count, dealer_y,
                     game->dealer_hidden, card_h);
        if (game->dealer_hidden) {
            int shown[1];
            shown[0] = game->dealer[0];
            dealer_value = bj_hand_value(shown, 1, NULL);
            tg_textf(puzzle_center(tg_width(), 24), dealer_y + card_h + 1,
                     TG_BWHITE, TG_GREEN, "Dealer shows %d", dealer_value);
        } else {
            dealer_value = bj_hand_value(game->dealer, game->dealer_count, &soft);
            tg_textf(puzzle_center(tg_width(), 24), dealer_y + card_h + 1,
                     TG_BWHITE, TG_GREEN, "Dealer has %s%d%s",
                     soft ? "soft " : "", dealer_value,
                     dealer_value > 21 ? " - bust!" : "");
        }
    }
    tg_center(player_y - 1, "YOUR HAND", TG_BYELLOW, TG_GREEN);
    if (game->player_count > 0) {
        bj_draw_hand(game, game->player, game->player_count, player_y, 0, card_h);
        player_value = bj_hand_value(game->player, game->player_count, &soft);
        tg_textf(puzzle_center(tg_width(), 24), player_y + card_h + 1,
                 TG_BWHITE, TG_GREEN, "You have %s%d%s",
                 soft ? "soft " : "", player_value,
                 player_value > 21 ? " - bust!" : "");
    }
    if (game->message[0] != '\0')
        tg_center(player_y + card_h + 3, game->message, TG_BYELLOW, TG_GREEN);
    tg_footer(footer);
    tg_present();
}

static int bj_wait_next(BjGame *game)
{
    bj_draw(game, "Enter: next hand    q: cash out to menu");
    for (;;) {
        int key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_ENTER || key == ' ')
            return 1;
    }
}

static int bj_place_bet(BjGame *game)
{
    if (game->bet > game->chips)
        game->bet = game->chips;
    if (game->bet < 10)
        game->bet = game->chips < 10 ? game->chips : 10;
    snprintf(game->message, sizeof(game->message),
             "Place your bet: %d chips", game->bet);
    for (;;) {
        int key;
        int width = 46;
        int height = 9;
        int x = puzzle_center(tg_width(), width);
        int y = puzzle_center(tg_height(), height);
        char line[64];
        bj_draw(game, "Left/Right: bet -/+ 10    Up/Down: bet +/- 50    Enter: deal    q: menu");
        tg_fill(x, y, width, height, ' ', TG_BWHITE, TG_BLACK);
        tg_box(x, y, width, height, TG_BYELLOW, TG_BLACK, NULL);
        tg_center(y + 2, "PLACE YOUR BET", TG_BYELLOW, TG_BLACK);
        snprintf(line, sizeof(line), "Bet: %d      Chips: %d",
                 game->bet, game->chips);
        tg_center(y + 4, line, TG_BWHITE, TG_BLACK);
        tg_center(y + 6, "Blackjack pays 3:2, dealer stands on 17",
                  TG_WHITE, TG_BLACK);
        tg_present();
        key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_ENTER || key == ' ')
            return 1;
        if (key == TG_KEY_LEFT || key == 'a' || key == 'A')
            game->bet -= 10;
        else if (key == TG_KEY_RIGHT || key == 'd' || key == 'D')
            game->bet += 10;
        else if (key == TG_KEY_UP || key == 'w' || key == 'W')
            game->bet += 50;
        else if (key == TG_KEY_DOWN || key == 's' || key == 'S')
            game->bet -= 50;
        if (game->bet < 10)
            game->bet = game->chips < 10 ? game->chips : 10;
        if (game->bet > game->chips)
            game->bet = game->chips;
        snprintf(game->message, sizeof(game->message),
                 "Place your bet: %d chips", game->bet);
    }
}

static int bj_play_hand(BjGame *game)
{
    int player_value;
    int dealer_value;
    int player_blackjack;
    int dealer_blackjack;
    int first_decision = 1;
    if (52 - game->deck_pos < 20)
        bj_shuffle(game);
    game->player_count = 0;
    game->dealer_count = 0;
    game->dealer_hidden = 1;
    game->chips -= game->bet;
    game->player[game->player_count++] = bj_deal_card(game);
    game->dealer[game->dealer_count++] = bj_deal_card(game);
    game->player[game->player_count++] = bj_deal_card(game);
    game->dealer[game->dealer_count++] = bj_deal_card(game);
    game->hands++;
    player_value = bj_hand_value(game->player, game->player_count, NULL);
    dealer_value = bj_hand_value(game->dealer, game->dealer_count, NULL);
    player_blackjack = player_value == 21;
    dealer_blackjack = dealer_value == 21;
    if (player_blackjack || dealer_blackjack) {
        game->dealer_hidden = 0;
        if (player_blackjack && dealer_blackjack) {
            game->chips += game->bet;
            game->pushed++;
            snprintf(game->message, sizeof(game->message),
                     "Both blackjack - push, bet returned.");
        } else if (player_blackjack) {
            int profit = game->bet * 3 / 2;
            game->chips += game->bet + profit;
            game->won++;
            game->blackjacks++;
            snprintf(game->message, sizeof(game->message),
                     "BLACKJACK! You win %d chips.", profit);
        } else {
            game->lost++;
            snprintf(game->message, sizeof(game->message),
                     "Dealer blackjack. You lose %d chips.", game->bet);
        }
        return bj_wait_next(game);
    }
    snprintf(game->message, sizeof(game->message), "Your move.");
    for (;;) {
        int key;
        bj_draw(game, first_decision && game->chips >= game->bet ?
                "h: hit    s: stand    d: double down    q: menu" :
                "h: hit    s: stand    q: menu");
        key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == 'h' || key == 'H') {
            game->player[game->player_count++] = bj_deal_card(game);
            first_decision = 0;
            player_value = bj_hand_value(game->player, game->player_count, NULL);
            if (player_value > 21) {
                game->dealer_hidden = 0;
                game->lost++;
                snprintf(game->message, sizeof(game->message),
                         "Bust with %d. You lose %d chips.",
                         player_value, game->bet);
                return bj_wait_next(game);
            }
            if (player_value == 21)
                break;
            snprintf(game->message, sizeof(game->message), "Your move.");
        } else if (key == 's' || key == 'S') {
            break;
        } else if ((key == 'd' || key == 'D') && first_decision &&
                   game->chips >= game->bet) {
            game->chips -= game->bet;
            game->bet *= 2;
            game->player[game->player_count++] = bj_deal_card(game);
            player_value = bj_hand_value(game->player, game->player_count, NULL);
            if (player_value > 21) {
                game->dealer_hidden = 0;
                game->lost++;
                snprintf(game->message, sizeof(game->message),
                         "Doubled and bust with %d. You lose %d chips.",
                         player_value, game->bet);
                return bj_wait_next(game);
            }
            break;
        }
    }
    game->dealer_hidden = 0;
    snprintf(game->message, sizeof(game->message), "Dealer reveals...");
    bj_draw(game, "Dealer plays...");
    if (puzzle_wait(800))
        return 0;
    while (bj_hand_value(game->dealer, game->dealer_count, NULL) < 17) {
        game->dealer[game->dealer_count++] = bj_deal_card(game);
        snprintf(game->message, sizeof(game->message), "Dealer hits.");
        bj_draw(game, "Dealer plays...");
        if (puzzle_wait(800))
            return 0;
    }
    player_value = bj_hand_value(game->player, game->player_count, NULL);
    dealer_value = bj_hand_value(game->dealer, game->dealer_count, NULL);
    if (dealer_value > 21 || player_value > dealer_value) {
        game->chips += game->bet * 2;
        game->won++;
        snprintf(game->message, sizeof(game->message),
                 "%s You win %d chips.",
                 dealer_value > 21 ? "Dealer busts!" : "You beat the dealer!",
                 game->bet);
    } else if (player_value < dealer_value) {
        game->lost++;
        snprintf(game->message, sizeof(game->message),
                 "Dealer wins %d to %d. You lose %d chips.",
                 dealer_value, player_value, game->bet);
    } else {
        game->chips += game->bet;
        game->pushed++;
        snprintf(game->message, sizeof(game->message),
                 "Push at %d. Bet returned.", player_value);
    }
    return bj_wait_next(game);
}

int game_blackjack(void)
{
    BjGame game;
    char line1[64];
    char line2[64];
    memset(&game, 0, sizeof(game));
    game.chips = 500;
    game.bet = 50;
    game.best_chips = tg_score_get("blackjack");
    if (game.best_chips < game.chips)
        game.best_chips = game.chips;
    bj_shuffle(&game);
    for (;;) {
        game.player_count = 0;
        game.dealer_count = 0;
        game.dealer_hidden = 0;
        if (!bj_place_bet(&game))
            break;
        if (!bj_play_hand(&game))
            break;
        tg_score_set("blackjack", game.chips);
        if (game.chips > game.best_chips)
            game.best_chips = game.chips;
        if (game.chips <= 0) {
            snprintf(line1, sizeof(line1), "Out of chips after %d hands",
                     game.hands);
            snprintf(line2, sizeof(line2),
                     "Won %d, lost %d, best stack %d chips",
                     game.won, game.lost, game.best_chips);
            if (!tg_end_screen("BROKE", line1, line2, TG_BRED))
                break;
            game.chips = 500;
            game.bet = 50;
            bj_shuffle(&game);
        }
    }
    tg_score_set("blackjack", game.chips);
    return 0;
}

#define C4_COLS 7
#define C4_ROWS 6
#define C4_CELLS (C4_COLS * C4_ROWS)

typedef struct {
    unsigned char cell[C4_CELLS];
    int cursor;
    int wins;
    int losses;
    int draws;
    int best_wins;
    int win_cells[4];
    int has_win_line;
} C4Game;

static int c4_index(int x, int y)
{
    return y * C4_COLS + x;
}

static int c4_drop_row(unsigned char *board, int col)
{
    int y;
    for (y = C4_ROWS - 1; y >= 0; y--) {
        if (board[c4_index(col, y)] == 0)
            return y;
    }
    return -1;
}

static int c4_check_win(unsigned char *board, int x, int y, int *win_cells)
{
    static const int dirs[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
    int who = board[c4_index(x, y)];
    int d;
    if (who == 0)
        return 0;
    for (d = 0; d < 4; d++) {
        int count = 1;
        int back = 0;
        int step;
        for (step = 1; step < 4; step++) {
            int nx = x + dirs[d][0] * step;
            int ny = y + dirs[d][1] * step;
            if (nx < 0 || nx >= C4_COLS || ny < 0 || ny >= C4_ROWS ||
                board[c4_index(nx, ny)] != who)
                break;
            count++;
        }
        for (step = 1; step < 4; step++) {
            int nx = x - dirs[d][0] * step;
            int ny = y - dirs[d][1] * step;
            if (nx < 0 || nx >= C4_COLS || ny < 0 || ny >= C4_ROWS ||
                board[c4_index(nx, ny)] != who)
                break;
            count++;
            back++;
        }
        if (count >= 4) {
            if (win_cells != NULL) {
                int start = back > 3 ? 3 : back;
                int i;
                if (count - start < 4)
                    start = count - 4;
                for (i = 0; i < 4; i++) {
                    int offset = i - start;
                    win_cells[i] = c4_index(x + dirs[d][0] * offset,
                                            y + dirs[d][1] * offset);
                }
            }
            return 1;
        }
    }
    return 0;
}

static int c4_board_full(unsigned char *board)
{
    int i;
    for (i = 0; i < C4_CELLS; i++) {
        if (board[i] == 0)
            return 0;
    }
    return 1;
}

static int c4_winning_column(unsigned char *board, int who)
{
    int col;
    for (col = 0; col < C4_COLS; col++) {
        int row = c4_drop_row(board, col);
        int wins;
        if (row < 0)
            continue;
        board[c4_index(col, row)] = (unsigned char)who;
        wins = c4_check_win(board, col, row, NULL);
        board[c4_index(col, row)] = 0;
        if (wins)
            return col;
    }
    return -1;
}

static int c4_evaluate(unsigned char *board)
{
    static const int ai_table[5] = {0, 2, 14, 130, 100000};
    static const int player_table[5] = {0, 2, 12, 115, 100000};
    static const int dirs[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
    int score = 0;
    int x;
    int y;
    int d;
    for (y = 0; y < C4_ROWS; y++) {
        for (x = 0; x < C4_COLS; x++) {
            if (board[c4_index(x, y)] == 2)
                score += 3 - (x > 3 ? x - 3 : 3 - x);
            for (d = 0; d < 4; d++) {
                int end_x = x + dirs[d][0] * 3;
                int end_y = y + dirs[d][1] * 3;
                int ai = 0;
                int player = 0;
                int i;
                if (end_x < 0 || end_x >= C4_COLS || end_y < 0 || end_y >= C4_ROWS)
                    continue;
                for (i = 0; i < 4; i++) {
                    int value = board[c4_index(x + dirs[d][0] * i,
                                                y + dirs[d][1] * i)];
                    if (value == 2)
                        ai++;
                    else if (value == 1)
                        player++;
                }
                if (ai > 0 && player == 0)
                    score += ai_table[ai];
                else if (player > 0 && ai == 0)
                    score -= player_table[player];
            }
        }
    }
    return score;
}

static int c4_ai_choose(unsigned char *board)
{
    int col;
    int best_col = 3;
    int best_score = -2000000000;
    col = c4_winning_column(board, 2);
    if (col >= 0)
        return col;
    col = c4_winning_column(board, 1);
    if (col >= 0)
        return col;
    for (col = 0; col < C4_COLS; col++) {
        int row = c4_drop_row(board, col);
        int score;
        if (row < 0)
            continue;
        board[c4_index(col, row)] = 2;
        score = c4_evaluate(board);
        score += (3 - (col > 3 ? col - 3 : 3 - col)) * 6;
        score += tg_rand(5);
        if (c4_winning_column(board, 1) >= 0)
            score -= 6000;
        if (c4_winning_column(board, 2) >= 0)
            score += 900;
        board[c4_index(col, row)] = 0;
        if (score > best_score) {
            best_score = score;
            best_col = col;
        }
    }
    return best_col;
}

static void c4_draw(C4Game *game, const char *status, int falling_col,
                    int falling_row, int falling_who)
{
    int cell_w = tg_width() >= 70 ? 7 : 5;
    int cell_h = tg_height() >= 34 ? 3 : 2;
    int board_w = C4_COLS * cell_w;
    int board_h = C4_ROWS * cell_h;
    int panel_w = tg_width() >= 100 ? 28 : 0;
    int ox = puzzle_center(tg_width(), board_w + (panel_w > 0 ? panel_w + 4 : 0));
    int oy = 5 + puzzle_center(tg_height() - 9, board_h);
    char right[64];
    int x;
    int y;
    snprintf(right, sizeof(right), "You %d   Computer %d   Draws %d",
             game->wins, game->losses, game->draws);
    tg_clear(TG_WHITE, TG_BLACK);
    tg_header("CONNECT FOUR", right);
    tg_center(oy - 3, status, TG_BYELLOW, TG_BLACK);
    tg_put(ox + game->cursor * cell_w + cell_w / 2, oy - 1, 'v',
           TG_BYELLOW, TG_BLACK);
    tg_box(ox - 1, oy - 1, board_w + 2, board_h + 2, TG_BBLUE, TG_BLACK, NULL);
    tg_put(ox + game->cursor * cell_w + cell_w / 2, oy - 1, 'v',
           TG_BYELLOW, TG_BLACK);
    for (y = 0; y < C4_ROWS; y++) {
        for (x = 0; x < C4_COLS; x++) {
            int cell = c4_index(x, y);
            int value = game->cell[cell];
            int px = ox + x * cell_w;
            int py = oy + y * cell_h;
            int fg = TG_BBLACK;
            int bg = TG_BLACK;
            int i;
            if (x == falling_col && y == falling_row)
                value = falling_who;
            if (game->has_win_line) {
                for (i = 0; i < 4; i++) {
                    if (game->win_cells[i] == cell)
                        bg = TG_BWHITE;
                }
            }
            if (value == 1)
                fg = TG_BRED;
            else if (value == 2)
                fg = TG_BYELLOW;
            tg_fill(px, py, cell_w, cell_h, ' ', fg, bg);
            if (cell_w >= 7) {
                tg_text(px, py + cell_h / 2,
                        value == 0 ? " (   ) " : " (###) ", fg, bg);
            } else {
                tg_text(px, py + cell_h / 2,
                        value == 0 ? "(   )" : "(###)", fg, bg);
            }
        }
    }
    for (x = 0; x < C4_COLS; x++)
        tg_put(ox + x * cell_w + cell_w / 2, oy + board_h + 1,
               (char)('1' + x), TG_WHITE, TG_BLACK);
    if (panel_w > 0) {
        int px = ox + board_w + 4;
        tg_box(px, oy, panel_w, 14, TG_BBLUE, TG_BLACK, "SESSION");
        tg_text(px + 2, oy + 2, "You:      red discs", TG_BRED, TG_BLACK);
        tg_text(px + 2, oy + 3, "Computer: yellow discs", TG_BYELLOW, TG_BLACK);
        tg_textf(px + 2, oy + 5, TG_WHITE, TG_BLACK, "Your wins: %d", game->wins);
        tg_textf(px + 2, oy + 6, TG_WHITE, TG_BLACK, "Computer:  %d", game->losses);
        tg_textf(px + 2, oy + 7, TG_WHITE, TG_BLACK, "Draws:     %d", game->draws);
        tg_textf(px + 2, oy + 8, TG_WHITE, TG_BLACK, "Best session: %d wins",
                 game->best_wins);
        tg_text(px + 2, oy + 10, "Connect four discs in a", TG_WHITE, TG_BLACK);
        tg_text(px + 2, oy + 11, "row, column or diagonal.", TG_WHITE, TG_BLACK);
    }
    tg_footer("Left/Right or 1-7: choose column    Enter/Down/Space: drop    q: menu");
    tg_present();
}

static int c4_animate_drop(C4Game *game, int col, int row, int who,
                           const char *status)
{
    int y;
    for (y = 0; y < row; y++) {
        c4_draw(game, status, col, y, who);
        if (puzzle_wait(55))
            return 1;
    }
    game->cell[c4_index(col, row)] = (unsigned char)who;
    c4_draw(game, status, -1, -1, 0);
    return 0;
}

static int c4_round(C4Game *game)
{
    char line1[64];
    char line2[64];
    memset(game->cell, 0, sizeof(game->cell));
    game->cursor = 3;
    game->has_win_line = 0;
    for (;;) {
        int key;
        int row;
        c4_draw(game, "Your turn - drop a red disc.", -1, -1, 0);
        key = tg_read_key(-1);
        if (tg_is_quit(key))
            return 0;
        if (key == TG_KEY_LEFT || key == 'a' || key == 'A') {
            game->cursor = puzzle_clamp(game->cursor - 1, 0, C4_COLS - 1);
            continue;
        }
        if (key == TG_KEY_RIGHT || key == 'd' || key == 'D') {
            game->cursor = puzzle_clamp(game->cursor + 1, 0, C4_COLS - 1);
            continue;
        }
        if (key >= '1' && key <= '7') {
            game->cursor = key - '1';
            continue;
        }
        if (key != TG_KEY_ENTER && key != ' ' && key != TG_KEY_DOWN &&
            key != 's' && key != 'S')
            continue;
        row = c4_drop_row(game->cell, game->cursor);
        if (row < 0)
            continue;
        if (c4_animate_drop(game, game->cursor, row, 1,
                            "Your turn - drop a red disc."))
            return 0;
        if (c4_check_win(game->cell, game->cursor, row, game->win_cells)) {
            game->has_win_line = 1;
            game->wins++;
            tg_score_set("connect4", game->wins);
            if (game->wins > game->best_wins)
                game->best_wins = game->wins;
            c4_draw(game, "Four in a row - you win!", -1, -1, 0);
            snprintf(line1, sizeof(line1), "Session: you %d, computer %d, draws %d",
                     game->wins, game->losses, game->draws);
            snprintf(line2, sizeof(line2), "Best session: %d wins", game->best_wins);
            return tg_end_screen("YOU WIN", line1, line2, TG_BGREEN);
        }
        if (c4_board_full(game->cell)) {
            game->draws++;
            c4_draw(game, "The board is full.", -1, -1, 0);
            snprintf(line1, sizeof(line1), "Session: you %d, computer %d, draws %d",
                     game->wins, game->losses, game->draws);
            snprintf(line2, sizeof(line2), "Best session: %d wins", game->best_wins);
            return tg_end_screen("DRAW", line1, line2, TG_BYELLOW);
        }
        c4_draw(game, "Computer is thinking...", -1, -1, 0);
        if (puzzle_wait(420))
            return 0;
        {
            int ai_col = c4_ai_choose(game->cell);
            int ai_row = c4_drop_row(game->cell, ai_col);
            if (ai_row < 0)
                continue;
            if (c4_animate_drop(game, ai_col, ai_row, 2,
                                "Computer drops a yellow disc."))
                return 0;
            if (c4_check_win(game->cell, ai_col, ai_row, game->win_cells)) {
                game->has_win_line = 1;
                game->losses++;
                c4_draw(game, "The computer connected four.", -1, -1, 0);
                snprintf(line1, sizeof(line1),
                         "Session: you %d, computer %d, draws %d",
                         game->wins, game->losses, game->draws);
                snprintf(line2, sizeof(line2), "Best session: %d wins",
                         game->best_wins);
                return tg_end_screen("COMPUTER WINS", line1, line2, TG_BRED);
            }
            if (c4_board_full(game->cell)) {
                game->draws++;
                c4_draw(game, "The board is full.", -1, -1, 0);
                snprintf(line1, sizeof(line1),
                         "Session: you %d, computer %d, draws %d",
                         game->wins, game->losses, game->draws);
                snprintf(line2, sizeof(line2), "Best session: %d wins",
                         game->best_wins);
                return tg_end_screen("DRAW", line1, line2, TG_BYELLOW);
            }
        }
    }
}

int game_connect4(void)
{
    C4Game game;
    memset(&game, 0, sizeof(game));
    game.best_wins = tg_score_get("connect4");
    while (c4_round(&game))
        ;
    return 0;
}
