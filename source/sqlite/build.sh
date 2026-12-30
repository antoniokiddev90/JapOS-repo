#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/sqlite"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wno-unused-parameter -I$JAPOS_DIR/userland/libc/include"

DEFINES="-DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_WAL -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED -DSQLITE_ENABLE_FTS5 -DSQLITE_ENABLE_RTREE -DSQLITE_ENABLE_MATH_FUNCTIONS -DHAVE_USLEEP=1 -DHAVE_LOCALTIME_R=1 -DHAVE_GMTIME_R=1 -DHAVE_ISNAN=1 -DHAVE_UTIME=1"
CFLAGS="$BASE_CFLAGS -std=c11 $DEFINES -I$SOURCE_DIR/upstream"
"$CLANG" $CFLAGS -c "$SOURCE_DIR/upstream/sqlite3.c" -o "$WORK_DIR/sqlite3.o"
rm -f "$WORK_DIR/libsqlite3.a"
"$AR" rcs "$WORK_DIR/libsqlite3.a" "$WORK_DIR/sqlite3.o"
"$CLANG" $CFLAGS -c "$SOURCE_DIR/upstream/shell.c" -o "$WORK_DIR/shell.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/lib" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/include"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING_DIR/bin/sqlite3" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/shell.o" \
    "$WORK_DIR/libsqlite3.a" "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/sqlite3"
cp "$WORK_DIR/libsqlite3.a" "$STAGING_DIR/lib/libsqlite3.a"
cp "$SOURCE_DIR/upstream/sqlite3.h" "$STAGING_DIR/share/include/sqlite3.h"
cp "$SOURCE_DIR/upstream/sqlite3ext.h" "$STAGING_DIR/share/include/sqlite3ext.h"
cp "$SOURCE_DIR/licenses/SQLite.txt" "$STAGING_DIR/licenses/SQLite.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/sqlite3" "$STAGING_DIR/lib/libsqlite3.a"
