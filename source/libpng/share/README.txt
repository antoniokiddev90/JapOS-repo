libpng 1.6.59 for JapOS

libpng by the PNG Development Group, under the libpng license.
The complete license text is installed in
/usr/share/licenses/libpng/libpng.txt and the complete upstream
source is in the package source tree. This package depends on the
zlib package.

Installed files:
  /usr/lib/libpng.a               libpng static library
  /usr/share/libpng/include/      png.h, pngconf.h and pnglibconf.h

Compile a program inside JapOS with:

  cc -I/usr/share/libpng/include -I/usr/share/zlib/include app.c -lpng -lz -o app
