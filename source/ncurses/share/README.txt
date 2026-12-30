ncurses 6.6 for JapOS

ncurses by Thomas E. Dickey and the Free Software Foundation,
under the MIT-like license in
/usr/share/licenses/ncurses/ncurses.txt. The complete upstream
source is in the package source tree.

Installed files:
  /usr/lib/libncurses.a           curses and terminfo library
  /usr/lib/libpanel.a             panel library
  /usr/lib/libmenu.a              menu library
  /usr/lib/libform.a              form library
  /usr/share/ncurses/include/     curses.h, term.h, termcap.h,
                                  unctrl.h, panel.h, menu.h, form.h
  /usr/share/ncurses/terminfo/    compiled terminfo entries for
                                  xterm, xterm-256color, linux,
                                  vt100, ansi, screen,
                                  screen-256color, tmux-256color
                                  and dumb

Compile a program inside JapOS with:

  cc -I/usr/share/ncurses/include app.c -lncurses -o app

The xterm, xterm-256color, linux, vt100 and ansi entries are also
compiled into the library as fallbacks, so curses works even
without the terminfo files. This is the narrow-character build:
the wide-character (ncursesw) API is not included. The JapOS
console only implements canonical/raw mode and echo through
termios, so VMIN/VTIME timing (halfdelay) is approximated by the
library's own input polling; nodelay mode works through
O_NONBLOCK.
