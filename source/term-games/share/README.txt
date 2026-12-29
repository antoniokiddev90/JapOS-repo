JapOS term-games 1.0.0

20 fullscreen terminal games for the JapOS console, in one program with
a menu, scores and persistent high scores.

Run it
  term-games            open the game menu
  term-games --list     list the 20 games
  term-games snake      play one game directly

Controls
  Menu: arrow keys or h/j/k/l choose, Enter plays, q quits.
  In a game: q, Esc or Ctrl+C returns to the menu; p pauses real-time
  games. Hangman and Typing read letters, so they quit with Esc or
  Ctrl+C only. At the end screen Enter plays again and q goes back.
  The terminal is always restored when a game or the menu exits.
  High scores live in ~/.term-games/scores.txt.

The games
  snake        Eat apples, grow long, do not bite yourself.
               Arrows or WASD steer; speed rises with every apple.
  pong         Beat the computer paddle, first to 7.
               Up/Down or W/S move; the angle depends on the hit.
  tetris       Stack the falling blocks and clear lines.
               Arrows move and rotate, Down soft drops, Space hard
               drops; ghost piece, next piece, levels and scoring.
  breakout     Bounce the ball and smash every brick.
               Left/Right or A/D move the paddle; 3 lives, levels.
  invaders     Defend Earth from the descending fleet.
               Left/Right move, Space fires; shields, waves.
  asteroids    Blast the rocks, mind the drifting ship.
               Left/Right rotate, Up thrusts, Space fires; rocks
               split into smaller pieces, screen wraps.
  frogger      Cross the road and the river to get home.
               Arrows hop; ride the logs, fill the 5 homes.
  pacman       Eat every dot and dodge the ghosts.
               Arrows steer; power pellets turn the tables.
  tron         Light cycles duel against the computer.
               Arrows steer; first to win 5 rounds.
  racing       Weave through traffic at full speed.
               Arrows steer, accelerate and brake.
  flappy       Flap through the pipes, one key does it all.
               Space or Up flaps.
  minesweeper  Flag every mine without blowing up.
               Arrows move, Enter reveals, f flags; first click safe.
  2048         Slide and merge tiles up to 2048.
               Arrows slide the whole board.
  sokoban      Push every crate onto its target.
               Arrows move, u undoes, r restarts the level; 6 levels.
  memory       Find all the matching pairs of cards.
               Arrows move, Enter flips a card.
  simon        Repeat the growing sequence of colors.
               Keys 1-4 or arrow keys repeat the panels.
  hangman      Guess the word before the drawing ends.
               Type letters; 6 wrong guesses lose.
  typing       Type the falling words before they land.
               Type a word to destroy it; Esc quits.
  blackjack    Beat the dealer, closest to 21 wins.
               h hit, s stand, d double; blackjack pays 3:2.
  connect4     Four in a row against the computer.
               Left/Right choose a column, Enter drops.

Limits
  Designed for the 128x48 JapOS console and adapts to smaller
  terminals. No sound. Scores are local to each user.
