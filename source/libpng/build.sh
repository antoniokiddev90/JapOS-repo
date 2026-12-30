#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/libpng"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wno-unused-parameter -I$JAPOS_DIR/userland/libc/include"

cp "$SOURCE_DIR/upstream/scripts/pnglibconf.h.prebuilt" "$WORK_DIR/pnglibconf.h"
CFLAGS="$BASE_CFLAGS -std=c11 -I$WORK_DIR -I$SOURCE_DIR/../zlib/upstream -I$SOURCE_DIR/upstream"
OBJECTS=""
for source in "$SOURCE_DIR"/upstream/png*.c; do
    name=$(basename "$source" .c)
    "$CLANG" $CFLAGS -c "$source" -o "$WORK_DIR/$name.o"
    OBJECTS="$OBJECTS $WORK_DIR/$name.o"
done
rm -f "$WORK_DIR/libpng.a"
"$AR" rcs "$WORK_DIR/libpng.a" $OBJECTS
mkdir -p "$STAGING_DIR/lib" "$STAGING_DIR/licenses" "$STAGING_DIR/share/include"
cp "$WORK_DIR/libpng.a" "$STAGING_DIR/lib/libpng.a"
cp "$SOURCE_DIR/upstream/png.h" "$STAGING_DIR/share/include/png.h"
cp "$SOURCE_DIR/upstream/pngconf.h" "$STAGING_DIR/share/include/pngconf.h"
cp "$WORK_DIR/pnglibconf.h" "$STAGING_DIR/share/include/pnglibconf.h"
cp "$SOURCE_DIR/licenses/libpng.txt" "$STAGING_DIR/licenses/libpng.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/lib/libpng.a"
