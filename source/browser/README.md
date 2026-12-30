# browser package source

JapOS Browser 1.5.0: graphical browser on libgui with an original
HTML/CSS engine and JavaScript by QuickJS.

- `src/browser.c`: window, tabs, history, bookmarks, downloads,
  HTTP/HTTPS client with Mbed TLS, cookies and cache.
- `src/web.c`: HTML parser, CSS subset, layout, painting and the
  QuickJS DOM glue. No comments, no TODO, English interface.
- `quickjs/`: QuickJS 2026-06-04 engine files vendored unmodified
  from https://bellard.org/quickjs/ under the MIT license.
  Archive `quickjs-2026-06-04.tar.xz`, SHA-256
  `b376e839b322978313d929fd20663b11ba58b75df5a46c126dd19ea2fa70ad2a`.
- `glue/`: JapOS compatibility headers and functions for QuickJS,
  outside the upstream tree.
- `share/README.txt`: installed user documentation and limits.
- `cfg/browser.conf`: home page and search URL, installed to
  `/etc/browser/browser.conf` and preserved by pkg on upgrade.

Build with `./build.sh`, then package with
`python3 tools/mkpkg.py src/browser --repo ~/workspace/japos-repo`
from the JapOS tree. See `docs/browser.md` in JapOS for the supported
HTML, CSS and DOM subset.
