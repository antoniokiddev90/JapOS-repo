# jap-games

Four complete desktop games for JapOS plus a launcher, packaged as one
local package. All game code is original MIT-licensed code; the racer
statically links TinyGL (MIT, license text included in `licenses/`), so
the package has no runtime dependencies.

| Binary | Game |
| --- | --- |
| `jap-games` | Launcher with four game cards (click or keys 1-4) |
| `jap-platformer` | Jap Jump: 3-level platformer, coins, hearts, patrolling enemies, spikes, stomp attacks, lives and score |
| `jap-racer` | Jap Racer 3D: TinyGL circuit, 5 rival cars, 3 laps, countdown, position, lap timing, podium win |
| `jap-defense` | Jap Defense: tower defense, 3 tower types, upgrades, selling, 10 waves, gold, lives, boss |
| `jap-rpg` | Jap Quest: village RPG, 3 NPCs with dialog, main crystal quest, side quests, sword combat, potions |

Every game has a ready screen, pause (P or the Pause button), restart
(R or the Restart button), score, a win screen and a lose screen, and
short sound effects through the audiod API (`<sys/audio.h>`). Sound is
best-effort: if audiod is not running the games stay silent and never
block. `--mute` disables sound. The racer renders with TinyGL through
libgui (`gui_gl_create`), which presents through VirtioGPU when present
and falls back to CPU rendering otherwise; the other games draw with
libgui primitives, which have the same CPU fallback.

## Build

```sh
sh source/tinygl/build.sh    # once, produces src/tinygl/lib/libTinyGL.a
sh source/jap-games/build.sh # stages into src/jap-games/
```

The build follows the jap-sdk pattern: clang targeting `x86_64-elf`,
`-Wall -Wextra -Werror`, linked with the JapOS `crt0.o`, `libgui.a` and
`libc.a`. `STAGING_DIR`, `JAPOS_DIR` and `LIBTINYGL` can be overridden.

## Controls

- Jap Jump: Left/Right or A/D move, Space/W/Up jump, P pause, R restart.
- Jap Racer 3D: Up/W accelerate, Down/S brake and reverse, Left/Right or
  A/D steer, Space start, P pause, R restart.
- Jap Defense: 1/2/3 pick Arrow/Cannon/Frost, click grass to build,
  click a tower to select it, U upgrade, X or right-click sell, Space
  start wave, F speed 1x/2x/3x, P pause, R restart.
- Jap Quest: Arrows/WASD move, E talk, Space/J sword, H potion, P pause,
  R restart.
- Esc closes any game. Losing window focus auto-pauses.

Movement keys use the same key-expiry approach as the built-in Pong,
because the GUI protocol reports key presses without releases; holding a
key relies on key repeat.

## Self-test and demo modes

Each game accepts `--selftest` and `--frames N`:

- `--selftest` runs headless (no window manager needed): a built-in
  autopilot plays the real game logic to the win or lose screen and
  prints one result line, exiting 0 only on a win. This is the QEMU
  validation path, for example `jap-platformer --selftest`.
- `--frames N` opens the window, lets the autopilot play for N frames,
  prints the final state and exits. Useful for screenshot checks inside
  the desktop.

## Desktop integration notes

Icons are 64x64 transparent PNGs in `share/icons/`, installed to
`/usr/share/jap-games/icons/`; the games pass that absolute path as the
window icon, which the window manager loads directly. The launcher is
the entry point today: run `jap-games` from a terminal inside the
desktop.

`share/applications/*.desktop` files are included for integration, but
note the current limits: `pkg` installs `share/` under
`/usr/share/jap-games/`, while the window manager only scans
`/usr/share/applications` and `~/Desktop` for `.desktop` files. Until
pkg or the WM learns about package application entries, the integrator
can copy `jap-games.desktop` (or all five) to `~/Desktop` to get start
menu entries; their `Exec=` and `Icon=` paths are already absolute and
correct for an installed package.

## Honest limits

- No saved games, high scores or settings; best score lives only for the
  session.
- Sound is short synthesized tones, no music; a missing audiod means
  silence for up to 5 seconds before the next retry.
- The racer has one circuit and simple rival AI (fixed racing line with
  lateral wander and curve braking); collisions slow the player but
  rivals do not react to the player.
- Tower defense has one map and no tower targeting modes.
- The RPG has one village map, fixed quest order and no inventory
  beyond potions.
