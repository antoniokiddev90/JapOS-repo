#!/bin/sh
set -eu
SOURCE_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(CDPATH= cd -- "$SOURCE_DIR/../.." && pwd)
JAPOS_DIR=${JAPOS_DIR:-"$REPO_DIR/../japos"}
STAGING_DIR=${STAGING_DIR:-"$REPO_DIR/src/git"}
CLANG=${CLANG:-clang}
LD=${LD:-ld.lld}
AR=${AR:-llvm-ar}
export CLANG LD JAPOS_DIR REPO_DIR
if [ ! -f "$JAPOS_DIR/build/crt0.o" ] || [ ! -f "$JAPOS_DIR/build/libc.a" ]; then
    make -C "$JAPOS_DIR" build/crt0.o build/libc.a
fi
if [ ! -f "$REPO_DIR/src/zlib/lib/libz.a" ]; then
    echo "git build needs the zlib package staged first: sh $REPO_DIR/source/zlib/build.sh" >&2
    exit 1
fi
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
cp -r "$SOURCE_DIR/upstream" "$WORK_DIR/git"
make -C "$WORK_DIR/git" -j4 git \
    uname_S=JapOS uname_M=x86_64 uname_R=1.5 \
    HAVE_ALLOCA_H=YesPlease HAVE_CLOCK_GETTIME=YesPlease \
    HAVE_CLOCK_MONOTONIC=YesPlease HAVE_GETDELIM=YesPlease \
    HAVE_DEV_TTY=YesPlease HAVE_PATHS_H=YesPlease \
    HAVE_SYSINFO=YesPlease HAVE_SYNC_FILE_RANGE=YesPlease \
    CSPRNG_METHOD=getrandom NO_NSEC=YesPlease NO_RUST=YesPlease \
    NO_GETTEXT=1 NO_ICONV=1 NO_OPENSSL=1 NO_CURL=1 NO_EXPAT=1 \
    NO_TCLTK=1 NO_PERL=1 NO_PYTHON=1 NO_PTHREADS=1 \
    NO_REGEX=NeededForASAN NO_SVN_TESTS=1 NO_INSTALL_HARDLINKS=1 \
    CC="$SOURCE_DIR/glue/gitcc.sh" AR="$AR" RANLIB="${RANLIB:-llvm-ranlib}" \
    CFLAGS="-Os -Wall" \
    prefix=/usr gitexecdir=/usr/lib/git-core \
    template_dir=/usr/share/git/templates
BASE_CFLAGS="-target x86_64-elf -mcmodel=large -ffreestanding -fno-stack-protector -mno-red-zone -fno-pic -fno-pie -Os -I$JAPOS_DIR/userland/libc/include"
"$CLANG" $BASE_CFLAGS -c "$SOURCE_DIR/glue/launcher.c" -o "$WORK_DIR/launcher.o"
mkdir -p "$STAGING_DIR/bin" "$STAGING_DIR/licenses" \
    "$STAGING_DIR/share/templates"
cp "$WORK_DIR/git/git" "$STAGING_DIR/bin/git"
chmod 755 "$STAGING_DIR/bin/git"
for name in git-upload-pack git-receive-pack git-upload-archive git-shell git-daemon; do
    "$LD" --gc-sections -T "$JAPOS_DIR/userland/linker.ld" \
        -o "$STAGING_DIR/bin/$name" \
        "$JAPOS_DIR/build/crt0.o" "$WORK_DIR/launcher.o" \
        "$JAPOS_DIR/build/libc.a"
    chmod 755 "$STAGING_DIR/bin/$name"
done
cp -r "$SOURCE_DIR/upstream/templates/." "$STAGING_DIR/share/templates/"
rm -f "$STAGING_DIR/share/templates/Makefile" \
    "$STAGING_DIR/share/templates/.gitignore" \
    "$STAGING_DIR/share/templates/hooks/meson.build" \
    "$STAGING_DIR/share/templates/info/meson.build"
cp "$SOURCE_DIR/licenses/GPL-2.0.txt" "$STAGING_DIR/licenses/GPL-2.0.txt"
cp "$SOURCE_DIR/licenses/LGPL-2.1.txt" "$STAGING_DIR/licenses/LGPL-2.1.txt"
cp "$SOURCE_DIR/share/README.txt" "$STAGING_DIR/share/README.txt"
cp "$SOURCE_DIR/package.txt" "$STAGING_DIR/package.txt"
cp "$SOURCE_DIR/version.txt" "$STAGING_DIR/version.txt"
echo "staging: $STAGING_DIR"
ls -l "$STAGING_DIR/bin/git"
