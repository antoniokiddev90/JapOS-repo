# JapOS-repo

Package repository for the JapOS 1.5 `pkg` package manager, served with GitHub Pages at
https://antoniokiddev90.github.io/JapOS-repo/

JapOS itself lives at https://github.com/antoniokiddev90/JapOS — start with the
[JapOS Handbook](https://github.com/antoniokiddev90/JapOS/tree/main/docs/handbook)
(installation, live session, desktop, browser, packages, drivers, development
and honest limits), which also ships inside the system at
`/usr/share/doc/handbook/`.

## Using it from JapOS

The repository URL above is the default in `/etc/pkg.conf`, so inside JapOS:

```
pkg update
pkg list
pkg search lua
pkg info ssh
pkg install browser jap-games jap-sdk zepto
pkg upgrade
pkg remove zepto
```

The `browser` package opens on JapSearch, the local start page shipped in the
base system at `/usr/share/browser/japsearch.html`, so it loads with no
network; its search form sends the query to English Wikipedia, and bookmarks
and history live on the built-in `about:home` page.

`pkg update` downloads `index.txt` over HTTPS with certificate verification.
`pkg install` downloads the package `.tar`, checks its size and SHA-256 against
the index before installing anything, validates the archive, and only then
installs it. A checksum mismatch installs nothing.

## Layout

- `index.txt` - package index, one line per package:
  `name|version|file|size|sha256|depends|description`
- `packages/<name>-<version>.tar.b64` - uncompressed ustar packages, base64-encoded
  in git because the publishing path cannot carry binary files; `pkg` first tries
  `packages/<name>-<version>.tar` and falls back to the `.tar.b64` (or numbered
  `.tar.b64.00`, `.01`, ... parts for large packages such as sdl2-lib), decoding it
  and checking size and SHA-256 of the real `.tar` against `index.txt`
- `source/<name>/` - package sources and `build.sh` used to build each package
- `index.html` - human-readable page for the GitHub Pages site

The `src/` staging directories used while building are not published. For the
large upstream ports added in 1.5 (browser/QuickJS, make, zlib, sqlite,
ncurses, libpng, freetype, git) the published `source/` tree carries the JapOS
glue, `build.sh`, licenses and a README with the official upstream archive URL
and SHA-256; the upstream tree itself is not mirrored because of its size, so
download and verify that archive into `source/<name>/upstream/` (or
`source/browser/quickjs/`) before rebuilding. Own packages (jap-sdk, jap-games,
zepto) are published in full.

## Package format

A package is an uncompressed ustar file named `<name>-<version>.tar`:

```
hello-1.0.0.tar
  licenses/*.txt    required, installed to /usr/share/licenses/<name>/
  bin/*             executables, installed to /usr/bin/
  lib/*             libraries, installed to /usr/lib/
  cfg/*             default configuration, installed to /etc/<name>/
  share/*           data files, installed to /usr/share/<name>/
  package.txt       name, version, description, depends
  version.txt       package version, must match the index
```

Edited configuration under `/etc/<name>/` is never overwritten by an upgrade or
reinstall; the new default is written next to it as `<file>.pkgnew`.
Archives with absolute paths, `..`, symlinks, hardlinks or device entries are
rejected. See `docs/pkg.md` in the JapOS repository for the full specification.

## Packages

20 packages in release 1.5:

| Package | Version | Description | License |
| --- | --- | --- | --- |
| browser | 1.5.0 | JapOS web browser with QuickJS JavaScript, HTML/CSS, tabs, bookmarks and downloads | MIT (browser and QuickJS) |
| driver-base | 1.0.0 | 30 loadable .jmod hardware drivers for JapOS (network, disk, filesystem, display, keyboard, pci, custom) | MIT |
| freetype | 2.15.0 | FreeType 2.15.0 font rendering library with headers | FreeType License (FTL) or GPLv2 |
| git | 2.56.1 | Git 2.56.1 distributed version control system (depends on zlib) | GPLv2 (some parts LGPL-2.1) |
| hello | 1.0.0 | Hello world test package for the JapOS pkg manager | MIT |
| jap-games | 1.0.0 | Jap Games: platformer, TinyGL 3D racer, tower defense and village RPG with launcher | MIT (includes TinyGL, MIT) |
| jap-sdk | 1.5.0 | JapOS SDK: jap-lua interpreter with desktop API, jap-new templates and Lua/C examples (depends on lua-5.3) | MIT, Lua license for liblua |
| japbasic | 1.0.0 | Simple BASIC interpreter with interactive mode and examples | MIT |
| libpng | 1.6.59 | libpng 1.6.59 PNG image library with headers (depends on zlib) | libpng license |
| lua-5.3 | 5.3.6 | Lua 5.3.6 interpreter, compiler and static library | MIT (Lua.org, PUC-Rio) |
| make | 4.4.1 | GNU Make 4.4.1 build automation tool | GPLv3 |
| ncurses | 6.6 | ncurses 6.6 terminal UI libraries with headers and terminfo entries | MIT-like ncurses license |
| sdl2-lib | 2.32.10 | SDL 2.32.10 minimal JapOS port with libgui window, VirtioGPU and framebuffer fallback, software renderer and sdldemo | zlib |
| server | 1.0.0 | Static HTTP/1.1 file server with a configuration file | MIT |
| sqlite | 3.55.0 | SQLite 3.55.0 embedded database library and sqlite3 shell | Public domain |
| ssh | 1.0.0 | SSH-2 client with password and public key authentication | MIT, Mbed TLS Apache-2.0 |
| term-games | 1.0.0 | 20 fullscreen terminal games with a menu, scores and high scores | MIT |
| tinygl | 0.4.1 | TinyGL 0.4.1 software OpenGL subset with JapOS GPU present backend and gldemo | MIT (Fabrice Bellard) |
| zepto | 1.1.0 | Fullscreen text editor and light IDE with project files, build output and configurable syntax highlighting | MIT |
| zlib | 1.4 | zlib 1.4 compression library with libz.a, headers and minigzip | zlib license |

Every package carries its license texts in `licenses/` inside the `.tar`.
Lua 5.3.6 is the unmodified upstream release from PUC-Rio under the MIT
license; see `source/lua-5.3/README.japos.md` and `source/lua-5.3/LICENSE-Lua.txt`.
The ssh client uses Mbed TLS 3.6.8 under the Apache License 2.0 for its
cryptography; see `licenses/MbedTLS.txt` inside the ssh package.
TinyGL 0.4.1 is by Fabrice Bellard under the MIT license; see
`source/tinygl/README.md`. SDL 2.32.10 is under the zlib license; see
`source/sdl2-lib/README.md` and `licenses/SDL.txt` inside the package.
Both fall back to CPU rendering when no VirtioGPU device is present.
driver-base installs its modules to `/usr/lib/modules`, which `modctl`
searches before `/lib/modules`, so they load without rebooting and
override the base copies; removing the package leaves the base modules
working. See `source/driver-base/README.md`.
QuickJS in the browser package is MIT (Fabrice Bellard and Charlie Gordon);
GNU Make is GPLv3 and Git is GPLv2 (some parts LGPL-2.1); FreeType is dual
licensed under the FreeType License (FTL) or GPLv2; SQLite is public domain;
ncurses, libpng and zlib carry their own permissive licenses. Upstream
versions and hashes are recorded in `NOTICE` in the JapOS tree and in each
package source README under `source/`.

## Building a package

With a JapOS checkout next to this repository:

```
sh source/zepto/build.sh
python3 ../japos/tools/mkpkg.py src/zepto --repo .
```

`mkpkg.py` validates the layout, licenses and metadata, writes a deterministic
ustar to `packages/` and updates `index.txt` with the size and SHA-256.
