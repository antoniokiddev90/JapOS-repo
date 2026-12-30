# sqlite package

SQLite 3.55.0, the latest official release, from the official
amalgamation https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
SHA-256 `c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782`
(SHA3-256 `d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214`,
matching the value published on sqlite.org). SQLite is in the
public domain.

This directory is the complete source of the package: the upstream
amalgamation `sqlite3.c`, `sqlite3.h`, `sqlite3ext.h` and the
`shell.c` command line shell, all unmodified.

Build and package:

```sh
sh build.sh
python3 ~/workspace/japos/tools/mkpkg.py ~/workspace/japos-repo/src/sqlite --repo ~/workspace/japos-repo
```

Configuration (compile-time defines only, no upstream edits):
`SQLITE_THREADSAFE=0` (JapOS has no pthreads),
`SQLITE_OMIT_LOAD_EXTENSION` (no dlopen), `SQLITE_OMIT_WAL`
(JapOS file-backed mmap does not write back, so WAL shared memory
cannot work; the rollback journal is used instead),
`SQLITE_DEFAULT_MEMSTATUS=0`, `SQLITE_OMIT_DEPRECATED`,
`SQLITE_ENABLE_FTS5`, `SQLITE_ENABLE_RTREE`,
`SQLITE_ENABLE_MATH_FUNCTIONS`, and `HAVE_USLEEP`,
`HAVE_LOCALTIME_R`, `HAVE_GMTIME_R`, `HAVE_ISNAN`, `HAVE_UTIME`
matching the JapOS libc. The shell is built without readline and
without zlib, so `.archive` zip support is unavailable. POSIX
fcntl byte-range locking is implemented by the JapOS libc
(lock-state files under /tmp), and fsync maps to sync().

Headers install to `/usr/share/sqlite/include`; compile inside
JapOS with `cc -I/usr/share/sqlite/include app.c -lsqlite3 -o app`.
