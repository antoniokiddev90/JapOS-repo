#!/bin/sh
set -eu
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo_dir=$(CDPATH= cd -- "$script_dir/../.." && pwd)
japos_dir=${JAPOS_DIR:-"$repo_dir/../japos"}
build_dir="$script_dir/build"
staging_dir="$repo_dir/src/lua-5.3"
clang=${CLANG:-clang}
ld=${LD:-ld.lld}
ar=${AR:-llvm-ar}
make -C "$japos_dir" build/libc.a build/crt0.o
mkdir -p "$build_dir"
cflags="-target x86_64-elf -std=c11 -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wextra -Wno-unused-parameter -I$japos_dir/userland/libc/include -I$script_dir/compat -DLUA_USE_POSIX -DLUA_USER_H=\"luaconf_japos.h\""
lib_sources="lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser lstate lstring ltable ltm lundump lvm lzio lauxlib lbaselib lbitlib lcorolib ldblib liolib lmathlib loslib lstrlib ltablib lutf8lib loadlib linit"
lib_objects=""
for name in $lib_sources lua luac; do
    echo "CC src/$name.c"
    $clang $cflags -c "$script_dir/src/$name.c" -o "$build_dir/$name.o"
done
for name in $lib_sources; do
    lib_objects="$lib_objects $build_dir/$name.o"
done
rm -f "$build_dir/liblua.a"
$ar rcs "$build_dir/liblua.a" $lib_objects
$ld -T "$japos_dir/userland/linker.ld" -o "$build_dir/lua" \
    "$japos_dir/build/crt0.o" "$build_dir/lua.o" "$build_dir/liblua.a" \
    "$japos_dir/build/libc.a"
$ld -T "$japos_dir/userland/linker.ld" -o "$build_dir/luac" \
    "$japos_dir/build/crt0.o" "$build_dir/luac.o" "$build_dir/liblua.a" \
    "$japos_dir/build/libc.a"
rm -rf "$staging_dir"
mkdir -p "$staging_dir/bin" "$staging_dir/lib" "$staging_dir/licenses" "$staging_dir/share"
cp "$build_dir/lua" "$staging_dir/bin/lua"
cp "$build_dir/luac" "$staging_dir/bin/luac"
chmod 755 "$staging_dir/bin/lua" "$staging_dir/bin/luac"
cp "$build_dir/liblua.a" "$staging_dir/lib/liblua.a"
cp "$script_dir/src/lua.h" "$staging_dir/lib/lua.h"
cp "$script_dir/src/lauxlib.h" "$staging_dir/lib/lauxlib.h"
cp "$script_dir/src/lualib.h" "$staging_dir/lib/lualib.h"
cp "$script_dir/src/luaconf.h" "$staging_dir/lib/luaconf.h"
cp "$script_dir/compat/luaconf_japos.h" "$staging_dir/lib/luaconf_japos.h"
cp "$script_dir/LICENSE-Lua.txt" "$staging_dir/licenses/Lua.txt"
cp "$script_dir/doc/lua.1" "$staging_dir/share/lua.1"
cp "$script_dir/doc/luac.1" "$staging_dir/share/luac.1"
printf '%s\n' \
    "name=lua-5.3" \
    "version=5.3.6" \
    "description=Lua 5.3.6 interpreter, compiler and static library" \
    "depends=-" > "$staging_dir/package.txt"
printf '%s\n' "5.3.6" > "$staging_dir/version.txt"
echo "lua-5.3 staging ready at $staging_dir"
ls -l "$staging_dir/bin/lua" "$staging_dir/bin/luac" "$staging_dir/lib/liblua.a"
