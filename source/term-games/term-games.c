#include "tg.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    const char *title;
    const char *description;
    int (*run)(void);
} Game;

static const Game games[] = {
    {"snake", "Snake", "Eat apples, grow long, do not bite yourself", game_snake},
    {"pong", "Pong", "Beat the computer paddle, first to 7", game_pong},
    {"tetris", "Tetris", "Stack the falling blocks and clear lines", game_tetris},
    {"breakout", "Breakout", "Bounce the ball and smash every brick", game_breakout},
    {"invaders", "Invaders", "Defend Earth from the descending fleet", game_invaders},
    {"asteroids", "Asteroids", "Blast the rocks, mind the drifting ship", game_asteroids},
    {"frogger", "Frogger", "Cross the road and the river to get home", game_frogger},
    {"pacman", "Pac-Man", "Eat every dot and dodge the ghosts", game_pacman},
    {"tron", "Tron", "Light cycles duel against the computer", game_tron},
    {"racing", "Racing", "Weave through traffic at full speed", game_racing},
    {"flappy", "Flappy", "Flap through the pipes, one key does it all", game_flappy},
    {"minesweeper", "Minesweeper", "Flag every mine without blowing up", game_minesweeper},
    {"2048", "2048", "Slide and merge tiles up to 2048", game_2048},
    {"sokoban", "Sokoban", "Push every crate onto its target", game_sokoban},
    {"memory", "Memory", "Find all the matching pairs of cards", game_memory},
    {"simon", "Simon", "Repeat the growing sequence of colors", game_simon},
    {"hangman", "Hangman", "Guess the word before the drawing ends", game_hangman},
    {"typing", "Typing", "Type the falling words before they land", game_typing},
    {"blackjack", "Blackjack", "Beat the dealer, closest to 21 wins", game_blackjack},
    {"connect4", "Connect 4", "Four in a row against the computer", game_connect4}
};

#define GAME_COUNT ((int)(sizeof(games) / sizeof(games[0])))

static void print_usage(void)
{
    printf("usage: term-games [--list | <game>]\n");
    printf("  term-games          open the game menu\n");
    printf("  term-games --list   list the 20 games\n");
    printf("  term-games <game>   play one game directly\n");
}

static void print_list(void)
{
    int i;
    for (i = 0; i < GAME_COUNT; i++)
        printf("%-14s %s - %s\n", games[i].name, games[i].title, games[i].description);
}

static const Game *find_game(const char *name)
{
    int i;
    for (i = 0; i < GAME_COUNT; i++) {
        if (strcmp(games[i].name, name) == 0)
            return &games[i];
    }
    return NULL;
}

static void draw_menu(int selected)
{
    int i;
    int columns = 2;
    int rows = (GAME_COUNT + columns - 1) / columns;
    int box_width = 104;
    int box_height = rows * 2 + 7;
    int box_x = (tg_width() - box_width) / 2;
    int box_y = (tg_height() - box_height) / 2;
    if (box_x < 0)
        box_x = 0;
    if (box_y < 0)
        box_y = 0;
    tg_clear(TG_WHITE, TG_BLACK);
    tg_fill(0, 0, tg_width(), 3, ' ', TG_BWHITE, TG_BLUE);
    tg_center(1, "J a p O S   T e r m i n a l   G a m e s", TG_BWHITE, TG_BLUE);
    tg_box(box_x, box_y, box_width, box_height, TG_BCYAN, TG_BLACK, "20 games");
    for (i = 0; i < GAME_COUNT; i++) {
        int column = i / rows;
        int row = i % rows;
        int x = box_x + 3 + column * 50;
        int y = box_y + 2 + row * 2;
        int fg = TG_WHITE;
        int bg = TG_BLACK;
        if (i == selected) {
            fg = TG_BLACK;
            bg = TG_BYELLOW;
            tg_fill(x - 1, y, 48, 1, ' ', fg, bg);
        }
        tg_textf(x, y, fg, bg, "%2d. %-14s %s", i + 1, games[i].title, games[i].name);
    }
    tg_center(box_y + box_height - 3, games[selected].description, TG_BYELLOW, TG_BLACK);
    tg_center(box_y + box_height - 2, "Arrows: choose    Enter: play    q: quit", TG_WHITE, TG_BLACK);
    tg_footer("term-games 1.0.0 - high scores in ~/.term-games/scores.txt");
    tg_present();
}

static int run_menu(void)
{
    int selected = 0;
    int rows = (GAME_COUNT + 1) / 2;
    tg_init();
    for (;;) {
        int key;
        draw_menu(selected);
        key = tg_read_key(-1);
        if (tg_is_quit(key))
            break;
        if (key == TG_KEY_UP || key == 'k')
            selected = (selected + GAME_COUNT - 1) % GAME_COUNT;
        else if (key == TG_KEY_DOWN || key == 'j')
            selected = (selected + 1) % GAME_COUNT;
        else if (key == TG_KEY_LEFT || key == 'h')
            selected = (selected + GAME_COUNT - rows) % GAME_COUNT;
        else if (key == TG_KEY_RIGHT || key == 'l')
            selected = (selected + rows) % GAME_COUNT;
        else if (key == TG_KEY_ENTER || key == ' ') {
            games[selected].run();
            tg_clear(TG_WHITE, TG_BLACK);
            tg_present();
        }
    }
    tg_shutdown();
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && (strcmp(argv[1], "--list") == 0 || strcmp(argv[1], "-l") == 0)) {
        print_list();
        return 0;
    }
    if (argc >= 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        print_usage();
        return 0;
    }
    if (argc >= 2) {
        const Game *game = find_game(argv[1]);
        if (game == NULL) {
            fprintf(stderr, "term-games: unknown game '%s'\n", argv[1]);
            print_list();
            return 1;
        }
        tg_init();
        game->run();
        tg_shutdown();
        return 0;
    }
    return run_menu();
}
