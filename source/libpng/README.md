# libpng package

libpng 1.6.59, the latest official release from
https://download.sourceforge.net/libpng/libpng-1.6.59.tar.gz,
licensed under the libpng license (see `licenses/libpng.txt`).
Release archive `libpng-1.6.59.tar.gz`, SHA-256
`86a3e4b501f7f50e392c4e456ea158893e9a595b1c63eb88c7bb9f6cf8772dad`.
Depends on the zlib package.

This directory is the complete source of the package: the upstream
`png*.c`/`png*.h` files (except the `pngtest.c` test program),
`LICENSE`, `README` and `scripts/pnglibconf.h.prebuilt`, all
unmodified. The rest of the upstream tree (contrib, tests,
platform makefiles) is not vendored; nothing in it is built.

Build and package:

```sh
sh build.sh
python3 ~/workspace/japos/tools/mkpkg.py ~/workspace/japos-repo/src/libpng --repo ~/workspace/japos-repo
```

Adaptations: none to upstream code. The shipped
`scripts/pnglibconf.h.prebuilt` is used as `pnglibconf.h` exactly
as upstream intends for builds without configure. zlib headers are
taken from the sibling zlib package source at build time; at
runtime programs link `-lpng -lz`. Headers install to
`/usr/share/libpng/include`; compile inside JapOS with
`cc -I/usr/share/libpng/include -I/usr/share/zlib/include app.c -lpng -lz -o app`.
