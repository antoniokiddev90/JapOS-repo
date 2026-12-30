FreeType 2.15.0 for JapOS

FreeType by the FreeType Project, under the FreeType License
(FTL) or the GNU General Public License version 2, at your
choice. The complete license texts are installed in
/usr/share/licenses/freetype/ and the complete upstream source is
in the package source tree.

Installed files:
  /usr/lib/libfreetype.a          FreeType static library
  /usr/share/freetype/include/freetype2/
                                  ft2build.h and freetype/*.h headers

Compile a program inside JapOS with:

  cc -I/usr/share/freetype/include/freetype2 app.c -lfreetype -o app

All font drivers are included (TrueType, Type 1, CFF, CID, PFR,
Type 42, Windows FNT, PCF, BDF, HVF), plus autofit, cache, gzip
and LZW compressed font support, and the smooth, raster and SDF
renderers. PNG-compressed color bitmaps, HarfBuzz, Brotli and
bzip2 support are not compiled in.
