#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/tinygl"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ] || [ ! -f "$JAPOS_DIR/build/libgui.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a build/libgui.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -Wall -Wextra -Wno-unused-parameter -O2 -I$JAPOS_DIR/userland/libc/include -I$SOURCE_DIR/include -I$SOURCE_DIR/src -DBYTE_ORDER=1234 -DLITTLE_ENDIAN=1234 -DBIG_ENDIAN=4321 -Wno-sign-compare -Wno-unused-but-set-variable -Wno-missing-field-initializers -Wno-implicit-fallthrough"
OBJECTS=""
for source in "$SOURCE_DIR"/src/*.c; do
    name=$(basename "$source" .c)
    if [ "$name" = "glx" ] || [ "$name" = "nglx" ]; then
        continue
    fi
    "$CLANG" $CFLAGS -c "$source" -o "$WORK_DIR/$name.o"
    OBJECTS="$OBJECTS $WORK_DIR/$name.o"
done
"$CLANG" $CFLAGS -c "$SOURCE_DIR/glue/japos_tgl.c" -o "$WORK_DIR/japos_tgl.o"
rm -f "$WORK_DIR/libTinyGL.a"
"$AR" rcs "$WORK_DIR/libTinyGL.a" $OBJECTS "$WORK_DIR/japos_tgl.o"
"$CLANG" -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding \
    -fno-stack-protector -mno-red-zone -fno-pic -fno-pie \
    -Wall -Wextra -Wno-unused-parameter -O2 \
    -I"$JAPOS_DIR/userland/libc/include" -I"$SOURCE_DIR/include" \
    -c "$SOURCE_DIR/gldemo.c" -o "$WORK_DIR/gldemo.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/lib" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/include/GL"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/gldemo" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/gldemo.o" \
    "$JAPOS_DIR/build/libgui.a" "$WORK_DIR/libTinyGL.a" \
    "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/gldemo"
cp "$WORK_DIR/libTinyGL.a" "$STAGING_DIR/lib/libTinyGL.a"
cp "$SOURCE_DIR/include/GL/gl.h" "$STAGING_DIR/share/include/GL/gl.h"
cp "$SOURCE_DIR/include/GL/oscontext.h" \
    "$STAGING_DIR/share/include/GL/oscontext.h"
cp "$SOURCE_DIR/licenses/TinyGL.txt" "$STAGING_DIR/licenses/TinyGL.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/gldemo" "$STAGING_DIR/lib/libTinyGL.a"
