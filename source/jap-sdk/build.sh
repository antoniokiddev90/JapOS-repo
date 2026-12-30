#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/jap-sdk"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
LUA_SOURCE_DIR="$REPO_DIR/source/lua-5.3"
LIBLUA=${LIBLUA:-"$REPO_DIR/src/lua-5.3/lib/liblua.a"}
if [ ! -f "$LIBLUA" ]; then
    LIBLUA="$LUA_SOURCE_DIR/build/liblua.a"
fi
if [ ! -f "$LIBLUA" ]; then
    echo "jap-sdk: liblua.a not found, build lua-5.3 first:" >&2
    echo "  sh $LUA_SOURCE_DIR/build.sh" >&2
    exit 1
fi
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ] || [ ! -f "$JAPOS_DIR/build/libgui.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a build/libgui.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-target x86_64-elf -std=c11 -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I$JAPOS_DIR/userland/libc/include"
"$CLANG" $BASE_CFLAGS -I"$LUA_SOURCE_DIR/src" -I"$LUA_SOURCE_DIR/compat" \
    -DLUA_USE_POSIX -DLUA_USER_H='"luaconf_japos.h"' \
    -c "$SOURCE_DIR/src/jap_lua.c" -o "$WORK_DIR/jap_lua.o"
"$CLANG" $BASE_CFLAGS -c "$SOURCE_DIR/src/jap_new.c" -o "$WORK_DIR/jap_new.o"
for example in "$SOURCE_DIR"/share/examples/c/*.c; do
    name=$(basename "$example" .c)
    "$CLANG" $BASE_CFLAGS -c "$example" -o "$WORK_DIR/example-$name.o"
    "$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$WORK_DIR/example-$name" \
        "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/example-$name.o" \
        "$JAPOS_DIR/build/libgui.a" "$JAPOS_DIR/build/libc.a"
    echo "checked C example: $name"
done
rm -rf "$STAGING_DIR"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/examples/lua" "$STAGING_DIR/share/examples/c" \
    "$STAGING_DIR/share/include"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/jap-lua" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/jap_lua.o" "$LIBLUA" \
    "$JAPOS_DIR/build/libgui.a" "$JAPOS_DIR/build/libc.a"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/jap-new" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/jap_new.o" \
    "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/jap-lua" "$STAGING_DIR/bin/jap-new"
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/licenses/Lua.txt" "$STAGING_DIR/licenses/Lua.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR"/share/examples/lua/*.lua "$STAGING_DIR/share/examples/lua/"
cp "$SOURCE_DIR"/share/examples/c/*.c "$STAGING_DIR/share/examples/c/"
cp "$JAPOS_DIR/userland/libc/include/gui.h" "$STAGING_DIR/share/include/gui.h"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/jap-lua" "$STAGING_DIR/bin/jap-new"
