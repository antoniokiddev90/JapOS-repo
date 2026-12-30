JapOS Browser 1.5.0
===================

A graphical web browser for JapOS, installed by pkg as /usr/bin/browser.
Run it from the desktop Browser icon or from a terminal inside the desktop:

    browser
    browser https://example.com/
    browser --dump https://example.com/

Features
--------
- Tabs, back, forward, reload, home, address bar with search
- Bookmarks and persistent history on the home page
- Downloads saved to ~/Downloads with a desktop notification
- HTTP and HTTPS with Mbed TLS certificate verification, redirects,
  chunked responses, cookies and a small in-memory cache
- HTML and CSS subset: headings, paragraphs, links, lists, tables,
  images, forms, colors, margins, padding, blocks and inline layout
  that reflows to the window width
- JavaScript by QuickJS 2026-06-04 with a small DOM:
  document.getElementById, querySelector, createElement, textContent,
  innerHTML, value, className, id, document.title,
  style.color/backgroundColor/fontSize/fontWeight/display,
  addEventListener click and DOMContentLoaded, appendChild,
  setAttribute, onclick and onsubmit, alert,
  console.log, setTimeout and setInterval
- Desktop integration: theme from /etc/japos.conf, notifications,
  clipboard copy of links and text, drag a link out, drop a link or
  file in

Data lives in ~/.browser: history.txt, bookmarks.txt, cookies.txt.
Downloads go to ~/Downloads and their path is copied to the clipboard.

Configuration in /etc/browser/browser.conf is preserved by pkg on
upgrade. For a private HTTPS test server, set BROWSER_CA_FILE to the
CA certificate file before starting the browser.

Limits
------
This is not Chromium or Firefox. Heavy modern web apps, CSS grid and
flexbox layout, web fonts, video, WebGL, service workers and most
browser APIs are not supported. Scripts run with a 32 MiB memory
limit and a 2 second deadline per script or callback, so a bad page
cannot freeze the desktop. Pages are fetched synchronously, so a slow
server pauses the browser window until it answers or times out.

Licenses
--------
QuickJS is MIT, copyright Fabrice Bellard and Charlie Gordon; see
licenses/QuickJS.txt. The browser, HTML/CSS engine and glue are MIT;
see licenses/MIT.txt. HTTPS uses Mbed TLS under Apache-2.0; see
licenses/MbedTLS.txt. Images decode with stb_image, MIT or public
domain; see licenses/stb_image.txt.
