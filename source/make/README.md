# make package

GNU Make 4.4.1, the latest official release from
https://ftp.gnu.org/gnu/make/make-4.4.1.tar.gz, licensed under
the GNU General Public License version 3 (see
`licenses/GPL-3.0.txt`). Release archive `make-4.4.1.tar.gz`,
SHA-256
`dd16fb1d67bfab79a72f5e8390735c49e3e8e70b4945a15ab1f81ddb78658fb3`.

This directory is the complete source of the package: the upstream
`src/*.c` and `src/*.h` files, `COPYING`, `README`, `NEWS` and
`AUTHORS`, all unmodified, plus the JapOS configuration in
`glue/config.h`. The rest of the upstream tree (doc, tests, po,
lib gnulib replacements, platform ports) is not vendored; the
JapOS libc provides fnmatch, glob (including GLOB_ALTDIRFUNC),
getloadavg and the other functions gnulib would replace, so
only the gnulib headers `lib/intprops.h`,
`lib/intprops-internal.h` and `lib/filename.h` are vendored and used.

Build and package:

```sh
sh build.sh
python3 ~/workspace/japos/tools/mkpkg.py ~/workspace/japos-repo/src/make --repo ~/workspace/japos-repo
```

Adaptations: no upstream edits. `glue/config.h` is a hand-written
configure result for the JapOS libc: jobserver (pipe style) and
symlinks enabled; loadable extensions, Guile, NLS, posix_spawn,
pselect, wait3, seteuid/setegid and high-resolution timestamps
disabled because JapOS does not provide them. Recipes run through
`/bin/sh` (the JapOS shell supports `-c`), simple commands exec
directly, and `$(shell ...)` works through fork/exec pipes.
