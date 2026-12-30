#!/bin/sh
set -eu
compile=0
for arg in "$@"; do
    if [ "$arg" = "-c" ]; then compile=1; fi
done
if [ "$compile" = "1" ]; then
    exec "$CLANG" -Os -ffunction-sections -fdata-sections \
        -target x86_64-elf -mcmodel=large -ffreestanding \
        -fno-stack-protector -mno-red-zone -fno-pic -fno-pie \
        -I"$JAPOS_DIR/userland/libc/include" \
        -I"$REPO_DIR/src/zlib/share/include" "$@"
fi
output=""
inputs=""
skip=0
for arg in "$@"; do
    if [ "$skip" = "1" ]; then
        output=$arg
        skip=0
        continue
    fi
    case "$arg" in
        -o) skip=1 ;;
        -L*|-pthread|-ldl|-lm|-lc|-lrt|-lresolv|-lnsl|-lsocket|-liconv|-lcharset) ;;
        -lz) inputs="$inputs $REPO_DIR/src/zlib/lib/libz.a" ;;
        -l*) echo "gitcc: dropping $arg" >&2 ;;
        -*) ;;
        *) inputs="$inputs $arg" ;;
    esac
done
exec "$LD" --gc-sections -T "$JAPOS_DIR/userland/linker.ld" -o "$output" \
    "$JAPOS_DIR/build/crt0.o" $inputs "$JAPOS_DIR/build/libc.a"
