# jap-sdk

JapOS SDK package (depends on `lua-5.3`):

- `jap-lua` — Lua 5.3.6 interpreter linking the static `liblua.a` from
  lua-5.3 plus `libgui.a`, with the built-in `jap` module preloaded:
  windows, drawing, widgets with callbacks, mouse/key/focus/close/drop
  events, timers, notifications, clipboard (text and files),
  drag-and-drop, filesystem helpers, installed-package listing, TCP
  client and HTTP GET.
- `jap-new lua <name>` / `jap-new c <name>` — create an app from a
  template (source, build/run script, README).
- `share/README.txt` — full API documentation with a minimal app.
- `share/examples/lua/` and `share/examples/c/` — ready examples
  (hello window, counter, animation, clipboard/notification, plus
  console package/file and HTTP examples in Lua).
- `share/include/gui.h` — libgui header copy (the base system already
  ships `/usr/include/gui.h` and `/usr/lib/libgui.a`, so C apps build
  inside JapOS with `cc -O2 -Wall -o app main.c -lgui`).

Build (cross, staging only, does not touch the package index):

    sh build.sh

Licenses: MIT for the jap-sdk code, Lua license for the linked liblua;
both in `licenses/`.
