#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/zlib"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wno-unused-parameter -I$JAPOS_DIR/userland/libc/include"

CFLAGS="$BASE_CFLAGS -std=c11 -DHAVE_UNISTD_H -I$SOURCE_DIR/upstream"
OBJECTS=""
for source in "$SOURCE_DIR"/upstream/*.c; do
    name=$(basename "$source" .c)
    "$CLANG" $CFLAGS -c "$source" -o "$WORK_DIR/$name.o"
    OBJECTS="$OBJECTS $WORK_DIR/$name.o"
done
rm -f "$WORK_DIR/libz.a"
"$AR" rcs "$WORK_DIR/libz.a" $OBJECTS
"$CLANG" $CFLAGS -c "$SOURCE_DIR/upstream/test/minigzip.c" -o "$WORK_DIR/minigzip.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/lib" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/include"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/minigzip" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/minigzip.o" \
    "$WORK_DIR/libz.a" "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/minigzip"
cp "$WORK_DIR/libz.a" "$STAGING_DIR/lib/libz.a"
cp "$SOURCE_DIR/upstream/zlib.h" "$STAGING_DIR/share/include/zlib.h"
cp "$SOURCE_DIR/upstream/zconf.h" "$STAGING_DIR/share/include/zconf.h"
cp "$SOURCE_DIR/licenses/zlib.txt" "$STAGING_DIR/licenses/zlib.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/minigzip" "$STAGING_DIR/lib/libz.a"
