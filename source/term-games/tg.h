#ifndef TG_H
#define TG_H

#define TG_KEY_NONE 0
#define TG_KEY_CTRL_C 3
#define TG_KEY_ENTER 13
#define TG_KEY_ESC 27
#define TG_KEY_BACKSPACE 127
#define TG_KEY_UP 1001
#define TG_KEY_DOWN 1002
#define TG_KEY_LEFT 1003
#define TG_KEY_RIGHT 1004
#define TG_KEY_HOME 1005
#define TG_KEY_END 1006
#define TG_KEY_PAGE_UP 1007
#define TG_KEY_PAGE_DOWN 1008
#define TG_KEY_DELETE 1009
#define TG_KEY_F1 1010

enum {
    TG_BLACK = 0,
    TG_RED = 1,
    TG_GREEN = 2,
    TG_YELLOW = 3,
    TG_BLUE = 4,
    TG_MAGENTA = 5,
    TG_CYAN = 6,
    TG_WHITE = 7,
    TG_BBLACK = 8,
    TG_BRED = 9,
    TG_BGREEN = 10,
    TG_BYELLOW = 11,
    TG_BBLUE = 12,
    TG_BMAGENTA = 13,
    TG_BCYAN = 14,
    TG_BWHITE = 15
};

int tg_init(void);
void tg_shutdown(void);
int tg_width(void);
int tg_height(void);
void tg_clear(int fg, int bg);
void tg_put(int x, int y, char ch, int fg, int bg);
void tg_text(int x, int y, const char *text, int fg, int bg);
void tg_textf(int x, int y, int fg, int bg, const char *format, ...);
void tg_center(int y, const char *text, int fg, int bg);
void tg_fill(int x, int y, int width, int height, char ch, int fg, int bg);
void tg_box(int x, int y, int width, int height, int fg, int bg, const char *title);
void tg_present(void);
int tg_read_key(int timeout_ms);
int tg_is_quit(int key);
long tg_now_ms(void);
int tg_rand(int range);
int tg_score_get(const char *name);
void tg_score_set(const char *name, int score);
int tg_end_screen(const char *title, const char *line1, const char *line2, int fg);
void tg_header(const char *title, const char *right);
void tg_footer(const char *text);

int game_snake(void);
int game_pong(void);
int game_tetris(void);
int game_breakout(void);
int game_invaders(void);
int game_asteroids(void);
int game_frogger(void);
int game_pacman(void);
int game_tron(void);
int game_racing(void);
int game_flappy(void);
int game_minesweeper(void);
int game_2048(void);
int game_sokoban(void);
int game_memory(void);
int game_simon(void);
int game_hangman(void);
int game_typing(void);
int game_blackjack(void);
int game_connect4(void);

#endif
