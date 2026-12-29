# Lua 5.3.6 for JapOS

This directory holds the unmodified upstream Lua 5.3.6 source tree
(`Makefile`, `README`, `doc/`, `src/`) plus JapOS packaging files:
`build.sh`, `compat/luaconf_japos.h`, `LICENSE-Lua.txt` and this file.
No upstream file was modified.

## Origin

- Upstream: Lua 5.3.6, released 2020-09-14, from
  https://www.lua.org/ftp/lua-5.3.6.tar.gz
- SHA-256 of the tarball:
  `fc5fd69bb8736323f026672b1b7235da613d7177e72558893a0bdcd320466d60`
- License: MIT, Copyright (C) 1994-2020 Lua.org, PUC-Rio. The full
  text is in `LICENSE-Lua.txt` (copied from `doc/readme.html`) and is
  installed by the package as `licenses/Lua.txt`.

## Build

Run `./build.sh`. It builds the JapOS libc (`build/libc.a`,
`build/crt0.o` in the JapOS tree, found at `../../japos` relative to
the repository root or via `JAPOS_DIR`), compiles the library,
`lua` and `luac` with the JapOS userland flags, and assembles the
package staging tree at `src/lua-5.3/` in the repository:

- `bin/lua`, `bin/luac` (installed to `/usr/bin`)
- `lib/liblua.a` and headers `lua.h`, `lauxlib.h`, `lualib.h`,
  `luaconf.h`, `luaconf_japos.h` (installed to `/usr/lib`)
- `licenses/Lua.txt`
- `share/lua.1`, `share/luac.1` (installed to `/usr/share/lua-5.3`)
- `package.txt`, `version.txt`

Then package it with the JapOS tool, for example:
`python3 ~/workspace/japos/tools/mkpkg.py src/lua-5.3 --repo .`
from the repository root.

## Adaptation

Adaptation is by build defines only; upstream sources are untouched:

- `-DLUA_USE_POSIX` (without `LUA_USE_LINUX`, so no dlopen and no
  readline): enables `_setjmp`/`_longjmp`, `io.popen` via `popen`,
  `fseeko`/`ftello`, `getc_unlocked`, `gmtime_r`/`localtime_r`,
  `mkstemp` for `os.tmpname`, `random`/`srandom` for `math.random`,
  and `isatty` detection in the standalone interpreter. The REPL
  reads lines with `fgets`; there is no line editing or history.
- `-DLUA_USER_H="luaconf_japos.h"` with `compat/luaconf_japos.h`:
  points the default module paths at the JapOS layout.
  `package.path` defaults to
  `/usr/share/lua-5.3/?.lua;/usr/share/lua-5.3/?/init.lua;/usr/lib/lua-5.3/?.lua;/usr/lib/lua-5.3/?/init.lua;./?.lua;./?/init.lua`
  and `package.cpath` to
  `/usr/lib/lua-5.3/?.so;/usr/lib/lua-5.3/loadall.so;./?.so`.
  Programs embedding liblua can pass the same define and header to
  get identical defaults.

Libraries opened by `luaL_openlibs`: base, package, coroutine,
table, io, os, string, math, utf8 and debug (the upstream default
set; the deprecated bit32 library is compiled into liblua.a as
`luaopen_bit32` but, as upstream, is not opened by default).

## Limits

- No dynamic loading: JapOS has no `dlopen`, so `package.loadlib`
  and C modules (`.so`) fail with upstream's fallback message
  "dynamic libraries not enabled; check your Lua installation".
  Pure Lua modules via `require` work.
- No readline in the interactive interpreter.
- `os.setlocale` only accepts the "C"/"POSIX" locale (the JapOS
  libc has a single C locale); other locale names return nil.
- `os.time`/`os.date` use UTC (JapOS `localtime` is UTC).
