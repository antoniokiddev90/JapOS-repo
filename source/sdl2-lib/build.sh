#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/sdl2-lib"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ] || [ ! -f "$JAPOS_DIR/build/libgui.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a build/libgui.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -Wall -Wextra -Wno-unused-parameter -O2 -DDYNAPI_NEEDS_DLOPEN=1 -I$SOURCE_DIR/glue/include -I$SOURCE_DIR/upstream/include -I$SOURCE_DIR/upstream/src -I$JAPOS_DIR/userland/libc/include -Wno-sign-compare -Wno-missing-field-initializers -Wno-incompatible-pointer-types -Wno-unused-but-set-variable -Wno-implicit-fallthrough -Wno-unused-function -Wno-unused-variable -Wno-unused-local-typedef"
OBJECTS=""
for source in $(find "$SOURCE_DIR/upstream/src" -name '*.c' | grep -v '/dynapi/' | grep -v '/core/' | grep -v 'timer/SDL_timer.c' | sort); do
    name=$(echo "$source" | sed "s|$SOURCE_DIR/upstream/src/||" | tr '/' '_')
    "$CLANG" $CFLAGS -c "$source" -o "$WORK_DIR/$name.o"
    OBJECTS="$OBJECTS $WORK_DIR/$name.o"
done
"$CLANG" $CFLAGS -c "$SOURCE_DIR/glue/japos_video.c" -o "$WORK_DIR/japos_video.o"
"$CLANG" $CFLAGS -c "$SOURCE_DIR/glue/japos_timer.c" -o "$WORK_DIR/japos_timer.o"
rm -f "$WORK_DIR/libSDL2.a"
"$AR" rcs "$WORK_DIR/libSDL2.a" $OBJECTS "$WORK_DIR/japos_video.o" "$WORK_DIR/japos_timer.o"
"$CLANG" -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding \
    -fno-stack-protector -mno-red-zone -fno-pic -fno-pie \
    -Wall -Wextra -Wno-unused-parameter -O2 \
    -I"$SOURCE_DIR/glue/include" -I"$SOURCE_DIR/upstream/include" \
    -I"$JAPOS_DIR/userland/libc/include" \
    -c "$SOURCE_DIR/sdldemo.c" -o "$WORK_DIR/sdldemo.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/lib" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/include/SDL2"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/sdldemo" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/sdldemo.o" \
    "$WORK_DIR/libSDL2.a" "$JAPOS_DIR/build/libgui.a" \
    "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/sdldemo"
cp "$WORK_DIR/libSDL2.a" "$STAGING_DIR/lib/libSDL2.a"
cp "$SOURCE_DIR"/upstream/include/*.h "$STAGING_DIR/share/include/SDL2/"
cp "$SOURCE_DIR/glue/include/SDL_config.h" \
    "$STAGING_DIR/share/include/SDL2/SDL_config.h"
cp "$SOURCE_DIR/glue/include/SDL_endian.h" \
    "$STAGING_DIR/share/include/SDL2/SDL_endian.h"
cp "$SOURCE_DIR/licenses/SDL.txt" "$STAGING_DIR/licenses/SDL.txt"
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/sdldemo" "$STAGING_DIR/lib/libSDL2.a"
