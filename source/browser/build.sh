#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/browser"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ] || [ ! -f "$JAPOS_DIR/build/libgui.a" ] || [ ! -f "$JAPOS_DIR/build/libmbedtls.a" ] || [ ! -f "$JAPOS_DIR/build/tls/japos_tls.o" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a build/libgui.a build/libmbedtls.a build/tls/japos_tls.o
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
BASE_CFLAGS="-ffile-prefix-map=$SOURCE_DIR= -target x86_64-elf -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -O2 -Wall -Wextra -Wno-unused-parameter"
QUICKJS_CFLAGS="$BASE_CFLAGS -std=gnu11 -Wno-sign-compare -Wno-unused-but-set-variable -Wno-missing-field-initializers -Wno-implicit-fallthrough -I$SOURCE_DIR/glue/include -I$JAPOS_DIR/userland/libc/include -I$SOURCE_DIR/quickjs -D_GNU_SOURCE -DCONFIG_VERSION=\"2026-06-04\" -include japos_quickjs_compat.h"
OBJECTS=""
for source in quickjs cutils dtoa libregexp libunicode; do
    "$CLANG" $QUICKJS_CFLAGS -c "$SOURCE_DIR/quickjs/$source.c" -o "$WORK_DIR/$source.o"
    OBJECTS="$OBJECTS $WORK_DIR/$source.o"
done
"$CLANG" $QUICKJS_CFLAGS -c "$SOURCE_DIR/glue/quickjs_compat.c" -o "$WORK_DIR/quickjs_compat.o"
OBJECTS="$OBJECTS $WORK_DIR/quickjs_compat.o"
BROWSER_CFLAGS="$BASE_CFLAGS -std=c11 -I$JAPOS_DIR/userland/libc/include -I$SOURCE_DIR/quickjs -I$JAPOS_DIR/userland/stb -I$JAPOS_DIR/userland/tls -I$JAPOS_DIR/userland/mbedtls/include"
"$CLANG" $BROWSER_CFLAGS -c "$SOURCE_DIR/src/web.c" -o "$WORK_DIR/web.o"
"$CLANG" $BROWSER_CFLAGS -c "$SOURCE_DIR/src/browser.c" -o "$WORK_DIR/browser.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" "$STAGING_DIR/share" "$STAGING_DIR/cfg"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" --gc-sections -o "$STAGING_DIR/bin/browser" \
    "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/browser.o" "$WORK_DIR/web.o" \
    $OBJECTS "$JAPOS_DIR/build/libgui.a" "$JAPOS_DIR/build/tls/japos_tls.o" \
    "$JAPOS_DIR/build/libmbedtls.a" "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/browser"
cp "$SOURCE_DIR/licenses/QuickJS.txt" "$STAGING_DIR/licenses/QuickJS.txt"
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/licenses/MbedTLS.txt" "$STAGING_DIR/licenses/MbedTLS.txt"
cp "$SOURCE_DIR/licenses/stb_image.txt" "$STAGING_DIR/licenses/stb_image.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/cfg/browser.conf" "$STAGING_DIR/cfg/browser.conf"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/browser"
