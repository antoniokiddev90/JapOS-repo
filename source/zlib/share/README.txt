zlib 1.4 for JapOS

zlib by Jean-loup Gailly and Mark Adler, under the zlib license.
The complete license text is installed in
/usr/share/licenses/zlib/zlib.txt and the complete upstream source
is in the package source tree.

Installed files:
  /usr/bin/minigzip               gzip/unzip demo from the zlib test suite
  /usr/lib/libz.a                 zlib static library
  /usr/share/zlib/include/        zlib.h and zconf.h

Compile a program inside JapOS with:

  cc -I/usr/share/zlib/include app.c -lz -o app

Try:
  echo hello > hello.txt
  minigzip hello.txt
  minigzip -d hello.txt.gz
