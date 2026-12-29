#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/zepto"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
if [ "${1:-}" = "host" ]; then
    OUTPUT=${2:-/tmp/zepto-host}
    "$CLANG" -std=c11 -Wall -Wextra -Werror -O2 -o "$OUTPUT" "$SOURCE_DIR/zepto.c"
    echo "host binary: $OUTPUT"
    exit 0
fi
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
"$CLANG" -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding \
    -fno-stack-protector -mno-red-zone -fno-pic -fno-pie \
    -Wall -Wextra -Werror -O2 \
    -I"$JAPOS_DIR/userland/libc/include" \
    -c "$SOURCE_DIR/zepto.c" -o "$WORK_DIR/zepto.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/cfg/syntax" "$STAGING_DIR/share"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" \
    -o "$STAGING_DIR/bin/zepto" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/zepto.o" "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/zepto"
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/cfg/zepto.cfg" "$STAGING_DIR/cfg/zepto.cfg"
cp "$SOURCE_DIR/cfg/syntax/c.cfg" "$STAGING_DIR/cfg/syntax/c.cfg"
cp "$SOURCE_DIR/cfg/syntax/asm.cfg" "$STAGING_DIR/cfg/syntax/asm.cfg"
cp "$SOURCE_DIR/cfg/syntax/lua.cfg" "$STAGING_DIR/cfg/syntax/lua.cfg"
cp "$SOURCE_DIR/cfg/syntax/basic.cfg" "$STAGING_DIR/cfg/syntax/basic.cfg"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/zepto"
