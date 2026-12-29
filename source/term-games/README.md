# term-games

20 fullscreen terminal games for JapOS, packaged for `pkg` as
`term-games-1.0.0.tar`. One binary holds the menu and every game:
`term-games` opens the menu, `term-games --list` lists the games and
`term-games <game>` plays one directly. High scores persist in
`~/.term-games/scores.txt`.

## Games

| Game | What it is | Controls |
| --- | --- | --- |
| snake | Eat apples, grow, do not bite yourself | Arrows/WASD, p pause |
| pong | First to 7 against the computer paddle | Up/Down or W/S |
| tetris | Falling blocks, ghost and next piece, levels | Arrows, Space hard drop |
| breakout | Smash every brick, 3 lives, levels | Left/Right or A/D |
| invaders | Descending fleet, shields, waves | Left/Right, Space fires |
| asteroids | Rotating ship, splitting rocks, wrap | Arrows, Space fires |
| frogger | Road and river crossing, 5 homes | Arrows hop |
| pacman | Dots, power pellets, 4 ghosts | Arrows steer |
| tron | Light cycles vs the computer, first to 5 | Arrows steer |
| racing | Vertical traffic dodging | Arrows steer and speed |
| flappy | One-key pipe dodging | Space/Up flaps |
| minesweeper | 16x16, 40 mines, first click safe | Arrows, Enter, f flag |
| 2048 | Slide and merge tiles | Arrows |
| sokoban | 6 crate-pushing levels, undo | Arrows, u undo, r restart |
| memory | Matching pairs of cards | Arrows, Enter flips |
| simon | Repeat the color sequence | 1-4 or arrows |
| hangman | Guess the word, 6 mistakes | Letters, Esc quits |
| typing | Type falling words before they land | Letters, Esc quits |
| blackjack | Chips, hit/stand/double, 3:2 blackjack | h/s/d |
| connect4 | Four in a row vs the computer | Left/Right, Enter drops |

General: `q`, Esc or Ctrl+C leaves a game for the menu (Hangman and
Typing quit with Esc/Ctrl+C only, since they read letters), `p` pauses
real-time games, and at the end screen Enter plays again.

## Layout

- `tg.h`, `tg.c` - shared terminal base: raw mode, key decoding,
  double-buffered ANSI drawing with diff rendering, RNG seeded from
  `getrandom`, persistent high scores, end screen.
- `term-games.c` - menu, `--list`, direct launch.
- `games_action_a.c` - snake, pong, tetris, breakout, invaders,
  asteroids.
- `games_action_b.c` - frogger, pacman, tron, racing, flappy.
- `games_puzzle.c` - minesweeper, 2048, sokoban, memory, simon,
  hangman, typing, blackjack, connect4.
- `cfg/term-games.conf` - installed to `/etc/term-games/`.
- `licenses/MIT.txt` - MIT license.
- `share/README.txt` - player documentation installed to
  `/usr/share/term-games/`.

## Build

```
./build.sh        build for JapOS into ../../src/term-games staging
./build.sh host   build a host binary for a quick smoke test
python3 ../../../japos/tools/mkpkg.py ../../src/term-games --repo ../..
```

Designed for the 128x48 JapOS console; adapts to smaller terminals.
No sound.
