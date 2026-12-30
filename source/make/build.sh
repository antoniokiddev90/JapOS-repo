#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/make"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wno-unused-parameter -I$JAPOS_DIR/userland/libc/include"

CFLAGS="$BASE_CFLAGS -std=gnu11 -DHAVE_CONFIG_H -I$SOURCE_DIR/glue -I$SOURCE_DIR/upstream/src -I$SOURCE_DIR/upstream/lib"
SOURCES="ar arscan commands default dir expand file function getopt getopt1 \
guile hash implicit job load main misc output posixos read remake \
remote-stub rule shuffle signame strcache variable version vpath"
OBJECTS=""
for name in $SOURCES; do
    "$CLANG" $CFLAGS -c "$SOURCE_DIR/upstream/src/$name.c" \
        -o "$WORK_DIR/$name.o"
    OBJECTS="$OBJECTS $WORK_DIR/$name.o"
done
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" "$STAGING_DIR/share"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/make" \
    "$JAPOS_DIR/build/crt0.o" $OBJECTS "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/make"
cp "$SOURCE_DIR/licenses/GPL-3.0.txt" "$STAGING_DIR/licenses/GPL-3.0.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/make"
