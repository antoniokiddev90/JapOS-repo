#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/jap-games"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
TINYGL_SOURCE_DIR="$REPO_DIR/source/tinygl"
LIBTINYGL=${LIBTINYGL:-"$REPO_DIR/src/tinygl/lib/libTinyGL.a"}
if [ ! -f "$LIBTINYGL" ]; then
    echo "jap-games: libTinyGL.a not found, build tinygl first:" >&2
    echo "  sh $TINYGL_SOURCE_DIR/build.sh" >&2
    exit 1
fi
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ] || [ ! -f "$JAPOS_DIR/build/libgui.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a build/libgui.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-target x86_64-elf -std=c11 -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I$JAPOS_DIR/userland/libc/include -I$SOURCE_DIR/src"
rm -rf "$STAGING_DIR"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/applications" "$STAGING_DIR/share/icons"
for game in launcher platformer defense rpg; do
    case "$game" in
        launcher) binary=jap-games ;;
        *) binary="jap-$game" ;;
    esac
    "$CLANG" $BASE_CFLAGS -c "$SOURCE_DIR/src/$game.c" -o "$WORK_DIR/$game.o"
    "$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/$binary" \
        "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/$game.o" \
        "$JAPOS_DIR/build/libgui.a" "$JAPOS_DIR/build/libc.a"
    chmod 755 "$STAGING_DIR/bin/$binary"
    echo "built: $binary"
done
"$CLANG" $BASE_CFLAGS -I"$TINYGL_SOURCE_DIR/include" \
    -c "$SOURCE_DIR/src/racer.c" -o "$WORK_DIR/racer.o"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/jap-racer" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/racer.o" \
    "$JAPOS_DIR/build/libgui.a" "$LIBTINYGL" "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/jap-racer"
echo "built: jap-racer"
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/licenses/TinyGL.txt" "$STAGING_DIR/licenses/TinyGL.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR"/share/applications/*.desktop "$STAGING_DIR/share/applications/"
cp "$SOURCE_DIR"/share/icons/*.png "$STAGING_DIR/share/icons/"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin"
