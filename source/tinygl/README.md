# tinygl package

TinyGL 0.4.1 by Fabrice Bellard, the latest official release
(March 5, 2022) from https://bellard.org/TinyGL/, licensed under the
MIT License. Release archive `TinyGL-0.4.1.tar.gz`, SHA-256
`b314f019a778d583a3778cb14bcc2a57626a8f866cbed0693705bb1bb785b16f`.

This directory is the complete source of the package: the upstream
`include/` and `src/` trees unmodified except one Latin-1 comment
character in `src/zmath.c` re-encoded as UTF-8 for publication, the
upstream `LICENSE`,
`README.upstream`, `Changelog` and `LIMITATIONS`, plus JapOS code in
`glue/japos_tgl.c` (surface, damage conversion, VirtioGPU/framebuffer/
CPU present), `gui_tgl.c` (libgui window integration, also built into
the base system `libgui.a`) and `gldemo.c`. The X11 GLX and NanoX
layers are present but not compiled. The MIT license imposes no
source or relink obligation; the source is published here regardless.

Build and package:

```sh
sh build.sh
python3 ~/workspace/japos/tools/mkpkg.py ~/workspace/japos-repo/src/tinygl --repo ~/workspace/japos-repo
```

The same upstream source is vendored in the JapOS tree at
`userland/tinygl`, so the base-system library and this package are
built from identical files. Design and API: `docs/tinygl.md` in the
JapOS tree.
