#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/driver-base"}
make -C "$JAPOS_DIR" modules
count=$(ls "$JAPOS_DIR"/build/modules/*.jmod | wc -l)
if [ "$count" -ne 30 ]; then
    echo "driver-base: expected 30 modules, found $count" >&2
    exit 1
fi
rm -rf "$STAGING_DIR"
mkdir -p "$STAGING_DIR/lib/modules" "$STAGING_DIR/licenses" "$STAGING_DIR/share"
cp "$JAPOS_DIR"/build/modules/*.jmod "$STAGING_DIR/lib/modules/"
: > "$STAGING_DIR/lib/modules/modules.index"
for module in "$STAGING_DIR"/lib/modules/*.jmod; do
    base=$(basename "$module" .jmod)
    printf '%s %s.jmod\n' "$base" "$base" >> "$STAGING_DIR/lib/modules/modules.index"
done
chmod 644 "$STAGING_DIR"/lib/modules/*
cp "$SOURCE_DIR/licenses/MIT.txt" "$STAGING_DIR/licenses/MIT.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR ($count modules)"
