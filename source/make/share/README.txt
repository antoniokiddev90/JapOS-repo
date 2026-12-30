GNU Make 4.4.1 for JapOS

GNU Make by the Free Software Foundation, under the GNU General
Public License version 3. The complete license text is installed
in /usr/share/licenses/make/GPL-3.0.txt and the complete upstream
source is in the package source tree.

Installed files:
  /usr/bin/make                   GNU Make

Try:
  make --version
  make            (in a directory with a Makefile)

Recipes run through /bin/sh, and simple commands are executed
directly. Parallel builds (-j) use the pipe jobserver. Features
that need facilities JapOS does not have are disabled: loadable
extensions (no dlopen), Guile integration, NLS/gettext, the fifo
jobserver (no mkfifo), load limiting (-l, no load average) and
output synchronization to a terminal beyond the basics. File
timestamps have one-second resolution.
