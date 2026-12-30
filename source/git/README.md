# git package

Git 2.56.1, the latest official release from
https://mirrors.edge.kernel.org/pub/software/scm/git/git-2.56.1.tar.gz,
licensed under the GNU General Public License version 2 (some
parts under LGPL-2.1; see `licenses/`). Release archive
`git-2.56.1.tar.gz`, SHA-256
`fd0c0495427dc9ac445fdced8e36bb5eb6f233a14da5db3c6dfd8dcfa7f85761`.
Depends on the zlib package.

This directory is the complete source of the package: the upstream
root `*.c`/`*.h` files, `builtin/`, `compat/`, `ewah/`,
`negotiator/`, `odb/`, `refs/`, `reftable/`, `sha1/`, `sha1dc/`,
`sha256/`, `block-sha1/`, `trace2/`, `xdiff/`, `templates/`,
`tools/`, `compiler-tricks/`, the `Documentation/*.adoc` files
(the build generates command/config/hook lists from them), the
upstream `Makefile`, `config.mak.uname`, version generation
scripts, `COPYING`, `LGPL-2.1` and `README.md`, all unmodified,
plus JapOS glue in `glue/` (a compiler/linker wrapper and a
dashed-command launcher). Documentation rendering, tests (t/),
git-gui, gitk, gitweb, perl, po, contrib, mergetools, ci,
oss-fuzz, subprojects and the Rust sources (src/) are not
vendored; nothing in them is built.

Build and package (the zlib package must be staged first):

```sh
sh ../zlib/build.sh
sh build.sh
python3 ~/workspace/japos/tools/mkpkg.py ~/workspace/japos-repo/src/git --repo ~/workspace/japos-repo
```

Adaptations: no upstream edits. The build is the upstream
Makefile driven as a cross build (`uname_S=JapOS`) through
`glue/gitcc.sh`, which compiles with clang for x86_64-elf against
the JapOS libc and links with ld.lld, crt0.o, libc.a and the
zlib package's libz.a. Feature selection: NO_RUST, NO_GETTEXT,
NO_ICONV, NO_OPENSSL, NO_CURL, NO_EXPAT, NO_TCLTK, NO_PERL,
NO_PYTHON, NO_PTHREADS, NO_REGEX (compat regex instead),
NO_NSEC, CSPRNG_METHOD=getrandom, and HAVE_ALLOCA_H,
HAVE_CLOCK_GETTIME, HAVE_CLOCK_MONOTONIC, HAVE_GETDELIM,
HAVE_DEV_TTY, HAVE_PATHS_H, HAVE_SYSINFO and
HAVE_SYNC_FILE_RANGE matching the JapOS libc. Dashed commands
(git-upload-pack and friends) are tiny launcher programs that
exec /usr/bin/git under the dashed argv[0], since packages cannot
contain hardlinks or symlinks. Templates install to
/usr/share/git/templates, matching the compiled-in template_dir.

Known limitations: no HTTPS transport, no translations, no
iconv, no Perl/Python helpers, single-threaded index-pack/grep,
no fsmonitor, one-second file timestamps, and utimensat is not
implemented by the JapOS kernel (the libc returns ENOSYS; Git
tolerates that for index timestamps). Set GIT_PAGER=cat and
EDITOR=edit in the guest.
