# freetype package

FreeType 2.15.0, the latest official release from
https://download.savannah.gnu.org/releases/freetype/freetype-2.15.0.tar.gz,
dual licensed under the FreeType License (FTL) or the GNU General
Public License version 2. Release archive
`freetype-2.15.0.tar.gz`, SHA-256
`9186627467a616d9a9e3e574748ac0c45fa77398e6364edef3041a8ba8d92f64`.

This directory is the complete source of the package: the upstream
`include/` tree and the `src/` module directories that are built
(autofit, base, bdf, cache, cff, cid, gxvalid, gzip, hvf, lzw,
otvalid, pcf, pfr, psaux, pshinter, psnames, raster, sdf, sfnt,
smooth, svg, truetype, type1, type42, winfonts), plus
`LICENSE.TXT`, `README`, `docs/FTL.TXT` and `docs/GPLv2.TXT`, all
unmodified. The bzip2, dlg (debug logging) and tools modules and
the rest of the upstream tree are not vendored; nothing in them is
built.

Build and package:

```sh
sh build.sh
python3 ~/workspace/japos/tools/mkpkg.py ~/workspace/japos-repo/src/freetype --repo ~/workspace/japos-repo
```

Adaptations: none to upstream code or configuration. The shipped
`ftoption.h`/`ftmodule.h` defaults are used: internal gzip support
(its own bundled zlib copy, so no zlib package dependency), no
PNG/HarfBuzz/Brotli/bzip2. Modules are compiled as the upstream
single-object-per-module files listed in docs/INSTALL.ANY.
Headers install to `/usr/share/freetype/include/freetype2`;
compile inside JapOS with
`cc -I/usr/share/freetype/include/freetype2 app.c -lfreetype -o app`.
