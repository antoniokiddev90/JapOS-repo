# JapOS-repo

Package repository for the JapOS `pkg` package manager, served with GitHub Pages at
https://antoniokiddev90.github.io/JapOS-repo/

JapOS itself lives at https://github.com/antoniokiddev90/JapOS

## Using it from JapOS

The repository URL above is the default in `/etc/pkg.conf`, so inside JapOS:

```
pkg update
pkg list
pkg search lua
pkg info ssh
pkg install lua-5.3 japbasic zepto ssh server term-games tinygl sdl2-lib driver-base
pkg upgrade
pkg remove zepto
```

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

The `src/` staging directories used while building are not published; the
published `source/` tree plus a JapOS checkout is enough to rebuild a package.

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

| Package | Version | Description | License |
| --- | --- | --- | --- |
| driver-base | 1.0.0 | 30 loadable .jmod hardware drivers (network, disk, filesystem, display, keyboard, pci, custom) installing to /usr/lib/modules | MIT |
| hello | 1.0.0 | Hello world test package for the JapOS pkg manager | MIT |
| japbasic | 1.0.0 | Simple BASIC interpreter with interactive mode and examples | MIT |
| lua-5.3 | 5.3.6 | Lua 5.3.6 interpreter, compiler and static library | MIT (Lua.org, PUC-Rio) |
| sdl2-lib | 2.32.10 | SDL 2.32.10 minimal JapOS port: libgui window, VirtioGPU and framebuffer fallback, software renderer, sdldemo | zlib |
| server | 1.0.0 | Static HTTP/1.1 file server with a configuration file | MIT |
| ssh | 1.0.0 | SSH-2 client with password and public key authentication | MIT, Mbed TLS Apache-2.0 |
| term-games | 1.0.0 | 20 fullscreen terminal games with a menu, scores and high scores | MIT |
| tinygl | 0.4.1 | TinyGL 0.4.1 software OpenGL subset with JapOS GPU present backend and gldemo | MIT (Fabrice Bellard) |
| zepto | 1.0.0 | Fullscreen text editor with configurable syntax highlighting for C, ASM, Lua and Basic | MIT |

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

## Building a package

With a JapOS checkout next to this repository:

```
sh source/zepto/build.sh
python3 ../japos/tools/mkpkg.py src/zepto --repo .
```

`mkpkg.py` validates the layout, licenses and metadata, writes a deterministic
ustar to `packages/` and updates `index.txt` with the size and SHA-256.
