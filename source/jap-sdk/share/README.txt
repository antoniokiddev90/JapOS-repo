jap-sdk 1.5.0 - build JapOS apps in Lua or C
============================================

This package depends on lua-5.3 and installs:

  /usr/bin/jap-lua     Lua 5.3.6 interpreter with the jap module preloaded
  /usr/bin/jap-new     create a new app from a template
  /usr/share/jap-sdk/README.txt          this file
  /usr/share/jap-sdk/examples/lua/*.lua  ready Lua examples
  /usr/share/jap-sdk/examples/c/*.c      ready C examples (libgui)
  /usr/share/jap-sdk/include/gui.h       libgui header (copy; the system
                                         also has /usr/include/gui.h and
                                         /usr/lib/libgui.a)

Quick start
-----------

  jap-new lua my-app
  cd my-app
  jap-lua main.lua

  jap-new c my-app
  cd my-app
  ./build.sh        (runs: cc -O2 -Wall -o my-app main.c -lgui)
  ./my-app

Graphical apps need the desktop running (the ui program). Console-only
Lua scripts (files, packages, network) work without it.

Minimal Lua app
---------------

  local win = jap.window{title = "Hello", width = 400, height = 260}
  win:clear("#eef2f7")
  win:text(24, 24, "Hello from jap-lua", "#182030", 2)
  local clicks = 0
  local status = win:label{x = 24, y = 80, text = "Clicks: 0"}
  win:button{x = 24, y = 116, width = 160, height = 38, label = "Click me",
    on_click = function()
      clicks = clicks + 1
      status:set_text("Clicks: " .. clicks)
    end}
  win:present()
  jap.run()

jap-lua usage: jap-lua script.lua [args...]  (args land in the arg table,
arg[0] is the script), jap-lua -e "code", or plain jap-lua for a line
REPL on stdin. All standard Lua 5.3 libraries (io, os, string, math,
table, utf8, coroutine, debug) are available. There is no dlopen, so
C modules cannot be loaded; the jap module is built in and also
available as require("jap").

Colors
------

Anywhere a color is expected you can pass:
  a name        "red", "green", "blue", "yellow", "orange", "purple",
                "cyan", "gray", "light_gray", "dark_gray", "black",
                "white", "transparent"
  a hex string  "#rrggbb"
  a table       {r, g, b} or {r = 255, g = 128, b = 0, a = 255}
  an integer    jap.color(r, g, b [, a]) or jap.colors.red etc.

jap module
----------

  jap.version                  "1.5.0"
  jap.app(name)                app name used when connecting to the
                               desktop; call before creating windows
  jap.window{title=, width=, height=, icon=,
             on_mouse=, on_key=, on_close=, on_focus=, on_drop=,
             on_event=}       create a window (defaults 480x320)
  jap.window(title, width, height [, icon])
  jap.screen_size()            returns width, height
  jap.notify(title, body [, "low"|"normal"|"critical"])
  jap.run()                    event loop; returns when every window is
                               closed, jap.quit() is called, or the
                               desktop disconnects
  jap.poll([timeout_ms])       pump events/timers once; returns true if
                               an event was dispatched. Use it to write
                               your own loop.
  jap.quit()                   make jap.run() return
  jap.every(ms, fn)            repeating timer, returns a timer id
  jap.after(ms, fn)            one-shot timer, returns a timer id
  jap.cancel_timer(id)         returns true if a timer was cancelled
  jap.sleep(ms)
  jap.now_ms()                 monotonic clock in milliseconds
  jap.color(r, g, b [, a])     pack a color integer

Window object (win)
-------------------

  win.width, win.height, win.title (assignable), win.id, win.closed
  win:clear(color)
  win:rect(x, y, width, height [, color])
  win:round_rect(x, y, width, height [, radius [, fill [, border]]])
  win:line(x1, y1, x2, y2 [, color])
  win:circle(cx, cy, radius [, color [, filled]])   filled defaults true
  win:text(x, y, string [, color [, scale]])         scale 1 = 8x16 font
  win:image(path [, x, y, width, height])            PNG/JPG via libgui
  win:present()                show what was drawn; drawing calls chain,
                               so win:clear(c):text(...):present() works
  win:set_title(title)
  win:size()                   returns width, height
  win:close()
  win:drag_text(text [, "copy"|"move"])
  win:drag_files({path, ...} [, "copy"|"move"])

  Widgets (created on top of the drawing, ids are automatic):
  win:button{x=, y=, width=, height=, label=, on_click=fn(widget, ev)}
  win:button(x, y, width, height, label [, on_click])
  win:textbox{x=, y=, width=, height=, text=,
              on_change=fn(widget, ev), on_enter=fn(widget, ev)}
  win:textbox(x, y, width, height [, initial [, on_enter]])
  win:label{x=, y=, text=, color=}
  win:label(x, y, text [, color])

  Widget object: widget.text / widget.label, widget.x/y/width/height,
  widget:set_text(s) (alias set_label), widget:get_text(),
  widget:remove(), widget:on_click(fn).

  Event handlers (also settable in the jap.window table):
  win:on_mouse(fn)  win:on_key(fn)  win:on_close(fn)
  win:on_focus(fn)  win:on_drop(fn) win:on_event(fn)   (every event)
  Passing nil removes a handler. When the user closes a window the
  on_close handler runs first and the window is then closed for you;
  call win:close() yourself from any handler to close earlier.

Events
------

Handlers receive one event table (widget callbacks receive the widget
first, then the event):

  ev.type       "mouse", "key", "button", "text", "text_enter",
                "close", "focus", "drop", "drag_done", "disconnected"
  ev.window     the window object
  ev.x, ev.y    mouse position
  ev.kind       mouse: "move"/"down"/"up"; key: "down"/"up";
                focus: "in"/"out"
  ev.buttons    mouse button mask (1 left, 2 right, 4 middle)
  ev.wheel      wheel delta
  ev.key        key code (27 Esc, 10 Enter, 8 Backspace, 9 Tab,
                1001..1009 arrows/Delete/Home/End/PageUp/PageDown)
  ev.char       one-character string for printable keys, else nil
  ev.text       current textbox contents for text/text_enter events
  ev.focused    boolean for focus events
  ev.drop_format  "text" or "files" for drop events
  ev.drop_action  "copy" or "move"
  ev.data       dropped text, or newline-separated dropped paths

Clipboard
---------

  jap.clipboard.set_text(s)
  jap.clipboard.get_text()          string or nil
  jap.clipboard.set_files({path, ...})   (a newline-joined string works too)
  jap.clipboard.get_files()         table of paths (possibly empty)

Files (helpers; plain io/os work as usual)
------------------------------------------

  jap.fs.read(path)            contents, or nil, error
  jap.fs.write(path, data [, "a"])   true, or nil, error ("a" appends)
  jap.fs.list([path])          table of names, or nil, error
  jap.fs.exists(path)          boolean
  jap.fs.is_dir(path)          boolean
  jap.fs.mkdir(path)           true, or nil, error

Packages
--------

  jap.pkg.list()               table of {name=, version=, description=,
                               depends=} for everything installed
                               (read from /var/lib/pkg/installed)
  jap.pkg.installed(name)      boolean

Network
-------

  jap.net.tcp_connect(host, port)
      returns a connection object, or nil, error.
      conn:send(data) -> bytes sent, or nil, error
      conn:recv([max_bytes]) -> string, or nil, error ("closed" at EOF)
      conn:close()
      Sockets have a 10 second send/receive timeout.
  jap.net.http_get(url)
      HTTP/1.0 GET for http:// URLs (up to 3 redirects), returns
      body, status; on failure returns nil, error. HTTPS is not
      supported here; use the browser or wget for https:// URLs.

C apps
------

C examples compile inside JapOS with the native toolchain:

  cc -O2 -Wall -o hello hello.c -lgui

gui.h is at /usr/include/gui.h (copy in /usr/share/jap-sdk/include/)
and libgui.a at /usr/lib/libgui.a, so -lgui is all you need. The C API
is the gui_* functions declared in gui.h: gui_connect, gui_create_window,
gui_clear, gui_fill_rect, gui_round_rect, gui_line, gui_circle, gui_text,
gui_button, gui_textbox, gui_label, gui_present, gui_wait_event,
gui_poll_event, gui_notify, gui_clipboard_*, gui_drag_start_*.
See examples/c/ for complete programs.

Examples
--------

  /usr/share/jap-sdk/examples/lua/hello.lua
  /usr/share/jap-sdk/examples/lua/counter.lua
  /usr/share/jap-sdk/examples/lua/animation.lua
  /usr/share/jap-sdk/examples/lua/clipboard_notify.lua
  /usr/share/jap-sdk/examples/lua/packages_files.lua   (console)
  /usr/share/jap-sdk/examples/lua/http_get.lua         (console)
  /usr/share/jap-sdk/examples/c/hello.c
  /usr/share/jap-sdk/examples/c/counter.c
  /usr/share/jap-sdk/examples/c/animation.c
  /usr/share/jap-sdk/examples/c/clipboard_notify.c

Licenses: MIT (jap-sdk code) and the Lua license (jap-lua links the
static liblua from the lua-5.3 package); see
/usr/share/licenses/jap-sdk/.
