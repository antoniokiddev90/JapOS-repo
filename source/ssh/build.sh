#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/ssh"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
if [ "${1:-}" = "host" ]; then
    OUTPUT=${2:-/tmp/ssh-host}
    HOST_BUILD_DIR=${HOST_BUILD_DIR:-/tmp/japos-ssh-host}
    mkdir -p "$HOST_BUILD_DIR"
    if [ ! -f "$HOST_BUILD_DIR/libmbedtls.a" ]; then
        for source in "$JAPOS_DIR"/userland/mbedtls/library/*.c; do
            object="$HOST_BUILD_DIR/$(basename "$source" .c).o"
            "$CLANG" -std=c11 -O2 -w \
                -I"$JAPOS_DIR/userland/mbedtls/include" \
                -I"$JAPOS_DIR/userland/mbedtls/library" \
                -I"$JAPOS_DIR/userland/mbedtls/configs" \
                -DMBEDTLS_CONFIG_FILE='"japos_config.h"' \
                -c "$source" -o "$object"
        done
        ar rcs "$HOST_BUILD_DIR/libmbedtls.a" "$HOST_BUILD_DIR"/*.o
    fi
    "$CLANG" -std=c11 -Wall -Wextra -Werror -O2 \
        -I"$JAPOS_DIR/userland/mbedtls/include" \
        -I"$JAPOS_DIR/userland/mbedtls/configs" \
        -DMBEDTLS_CONFIG_FILE='"japos_config.h"' \
        -o "$OUTPUT" "$SOURCE_DIR/ssh.c" "$HOST_BUILD_DIR/libmbedtls.a"
    echo "host binary: $OUTPUT"
    exit 0
fi
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ] || \
   [ ! -f "$JAPOS_DIR/build/libmbedtls.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a build/libmbedtls.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
"$CLANG" -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding \
    -fno-stack-protector -mno-red-zone -fno-pic -fno-pie \
    -Wall -Wextra -Werror -O2 -ffunction-sections -fdata-sections \
    -I"$JAPOS_DIR/userland/libc/include" \
    -I"$JAPOS_DIR/userland/mbedtls/include" \
    -I"$JAPOS_DIR/userland/mbedtls/configs" \
    -DMBEDTLS_CONFIG_FILE='"japos_config.h"' \
    -c "$SOURCE_DIR/ssh.c" -o "$WORK_DIR/ssh.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/cfg" "$STAGING_DIR/share"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" --gc-sections \
    -o "$STAGING_DIR/bin/ssh" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/ssh.o" \
    "$JAPOS_DIR/build/libmbedtls.a" "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/ssh"
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/licenses/MbedTLS.txt" "$STAGING_DIR/licenses/MbedTLS.txt"
cp "$SOURCE_DIR/cfg/ssh.conf" "$STAGING_DIR/cfg/ssh.conf"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/ssh"
