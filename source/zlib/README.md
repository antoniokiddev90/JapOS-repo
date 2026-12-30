# zlib package

zlib 1.4 by Jean-loup Gailly and Mark Adler, the latest official
release from https://www.zlib.net/zlib-1.4.tar.gz, licensed under
the zlib license. Release archive `zlib-1.4.tar.gz`, SHA-256
`02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584`.

This directory is the complete source of the package: the upstream
root `*.c`/`*.h` files, `LICENSE`, `README`, `ChangeLog` and
`test/minigzip.c`, all unmodified. The rest of the upstream tree
(contrib, examples, platform makefiles, other tests) is not
vendored; nothing in it is built.

Build and package:

```sh
sh build.sh
python3 ~/workspace/japos/tools/mkpkg.py ~/workspace/japos-repo/src/zlib --repo ~/workspace/japos-repo
```

Adaptations: none to upstream code. Compiled with `-DHAVE_UNISTD_H`
so the gz* file functions use the JapOS libc. Headers install to
`/usr/share/zlib/include`; compile inside JapOS with
`cc -I/usr/share/zlib/include app.c -lz -o app` (the JapOS `cc`
already searches `/usr/lib` for `-l` libraries).
