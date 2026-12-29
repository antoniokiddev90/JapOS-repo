#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/term-games"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
SOURCES="$SOURCE_DIR/tg.c $SOURCE_DIR/term-games.c $SOURCE_DIR/games_action_a.c $SOURCE_DIR/games_action_b.c $SOURCE_DIR/games_puzzle.c"
if [ "${1:-}" = "host" ]; then
    OUTPUT=${2:-/tmp/term-games-host}
    "$CLANG" -std=c11 -Wall -Wextra -Werror -O2 -o "$OUTPUT" $SOURCES -lm
    echo "host binary: $OUTPUT"
    exit 0
fi
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
OBJECTS=""
for source in $SOURCES; do
    object="$WORK_DIR/$(basename "$source" .c).o"
    "$CLANG" -target x86_64-elf -std=c11 -mcmodel=large -ffreestanding \
        -fno-stack-protector -mno-red-zone -fno-pic -fno-pie \
        -Wall -Wextra -Werror -O2 \
        -I"$JAPOS_DIR/userland/libc/include" \
        -c "$source" -o "$object"
    OBJECTS="$OBJECTS $object"
done
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/cfg" "$STAGING_DIR/share"
"$LD" -T "$JAPOS_DIR/userland/linker.ld" \
    -o "$STAGING_DIR/bin/term-games" \
    "$JAPOS_DIR/build/crt0.o" $OBJECTS "$JAPOS_DIR/build/libc.a"
chmod 755 "$STAGING_DIR/bin/term-games"
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/cfg/term-games.conf" "$STAGING_DIR/cfg/term-games.conf"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/term-games"
