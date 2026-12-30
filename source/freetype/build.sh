#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/freetype"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wno-unused-parameter -I$JAPOS_DIR/userland/libc/include"

CFLAGS="$BASE_CFLAGS -std=c11 -DFT2_BUILD_LIBRARY -I$SOURCE_DIR/upstream/include"
MODULES="base/ftbase base/ftbbox base/ftbdf base/ftbitmap base/ftcid \
base/ftfstype base/ftgasp base/ftglyph base/ftgxval base/ftinit base/ftmm \
base/ftotval base/ftpfr base/ftstroke base/ftsynth base/fttype1 \
base/ftwinfnt base/ftsystem base/ftdebug autofit/autofit bdf/bdf \
cache/ftcache cff/cff cid/type1cid gxvalid/gxvalid gzip/ftgzip hvf/hvf \
lzw/ftlzw otvalid/otvalid pcf/pcf pfr/pfr psaux/psaux pshinter/pshinter \
psnames/psnames raster/raster sdf/sdf sfnt/sfnt smooth/smooth svg/svg \
truetype/truetype type1/type1 type42/type42 winfonts/winfnt"
OBJECTS=""
for module in $MODULES; do
    name=$(echo "$module" | tr / _)
    "$CLANG" $CFLAGS -c "$SOURCE_DIR/upstream/src/$module.c" \
        -o "$WORK_DIR/$name.o"
    OBJECTS="$OBJECTS $WORK_DIR/$name.o"
done
rm -f "$WORK_DIR/libfreetype.a"
"$AR" rcs "$WORK_DIR/libfreetype.a" $OBJECTS
mkdir -p "$STAGING_DIR/lib" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/include/freetype2/freetype/config"
cp "$WORK_DIR/libfreetype.a" "$STAGING_DIR/lib/libfreetype.a"
cp "$SOURCE_DIR/upstream/include/ft2build.h" \
    "$STAGING_DIR/share/include/freetype2/ft2build.h"
cp "$SOURCE_DIR"/upstream/include/freetype/*.h \
    "$STAGING_DIR/share/include/freetype2/freetype/"
cp "$SOURCE_DIR"/upstream/include/freetype/config/*.h \
    "$STAGING_DIR/share/include/freetype2/freetype/config/"
cp "$SOURCE_DIR/licenses/FreeType.txt" "$STAGING_DIR/licenses/FreeType.txt"
cp "$SOURCE_DIR/licenses/GPL-2.0.txt" "$STAGING_DIR/licenses/GPL-2.0.txt"
cp "$SOURCE_DIR/licenses/LICENSE.txt" "$STAGING_DIR/licenses/LICENSE.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/lib/libfreetype.a"
