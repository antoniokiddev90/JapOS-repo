SQLite 3.55.0 for JapOS

SQLite is in the public domain. The dedication is installed in
/usr/share/licenses/sqlite/SQLite.txt and the complete upstream
amalgamation source is in the package source tree.

Installed files:
  /usr/bin/sqlite3                SQLite command line shell
  /usr/lib/libsqlite3.a           SQLite static library
  /usr/share/sqlite/include/      sqlite3.h and sqlite3ext.h

Compile a program inside JapOS with:

  cc -I/usr/share/sqlite/include app.c -lsqlite3 -o app

Try:
  sqlite3 test.db "create table t(x); insert into t values (42); select * from t;"
  sqlite3 test.db

Notes: single-threaded build (SQLITE_THREADSAFE=0), FTS5, RTREE and
math functions enabled. WAL journal mode is omitted
(SQLITE_OMIT_WAL) because JapOS file-backed mmap is copy-in only;
the default rollback journal is fully supported. Loadable
extensions are omitted (no dlopen in JapOS). File locking uses
POSIX fcntl byte-range locks implemented by the JapOS libc.
