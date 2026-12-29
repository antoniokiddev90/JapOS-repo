#!/bin/sh
set -eu
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$HOME/workspace/japos"}
STAGING="$REPO_DIR/src/japbasic"
case "$STAGING" in
    */src/japbasic) ;;
    *)
        echo "build.sh: refusing unexpected staging path: $STAGING" >&2
        exit 1
        ;;
esac
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
TMP_OBJ=$(mktemp /tmp/japbasic.XXXXXX.o)
trap 'rm -f "$TMP_OBJ"' EXIT
clang -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding \
    -fno-stack-protector -mno-red-zone -fno-pic -fno-pie \
    -Wall -Wextra -O2 -I"$JAPOS_DIR/userland/libc/include" \
    -c "$SCRIPT_DIR/japbasic.c" -o "$TMP_OBJ"
rm -rf "$STAGING"
mkdir -p "$STAGING/bin" "$STAGING/licenses" "$STAGING/cfg" "$STAGING/share/examples"
ld.lld -T "$JAPOS_DIR/userland/linker.ld" -o "$STAGING/bin/japbasic" \
    "$JAPOS_DIR/build/crt0.o" "$TMP_OBJ" "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING/bin/japbasic"
cp "$SCRIPT_DIR/licenses/MIT.txt" "$STAGING/licenses/MIT.txt"
cp "$SCRIPT_DIR/cfg/japbasic.conf" "$STAGING/cfg/japbasic.conf"
cp "$SCRIPT_DIR/share/README.txt" "$STAGING/share/README.txt"
cp "$SCRIPT_DIR"/examples/*.bas "$STAGING/share/examples/"
cp "$SCRIPT_DIR/package.txt" "$STAGING/package.txt"
cp "$SCRIPT_DIR/version.txt" "$STAGING/version.txt"
echo "japbasic staging ready: $STAGING"
