JapOS server 1.0.0

A small static HTTP/1.1 file server for JapOS. It serves regular files
below one document root and nothing else: no CGI, no uploads, no TLS.

Run it
  server
  server -c /etc/server/server.conf
  server -p 8080 -r /usr/share/server/www

Without -c, server reads /etc/server/server.conf when that file exists
and otherwise uses its built-in defaults. A config file named with -c
must exist. Command-line options override config file values:

  -c, --config FILE       configuration file
  -p, --port PORT         TCP port, 0 to 65535 (0 picks a free port)
  -a, --address ADDRESS   IPv4 address, or localhost
  -r, --root DIRECTORY    document root (also --document-root)
      --index FILE        index file name for directory requests
      --listing on|off    directory listing when there is no index file
      --logging on|off    access log on standard output
  -h, --help              usage
      --version           version

Run it in the background and keep the log with shell redirection:

  server > /tmp/server.log &

Stop it with SIGTERM or SIGINT (kill <pid>). The listener closes at
once; a connection already being served finishes its current request.

Configuration
  One key=value pair per line in /etc/server/server.conf. Blank lines
  and lines starting with # or ; are ignored. Unknown keys and invalid
  values are fatal, with the file and line number in the error.

  address=0.0.0.0
  port=8080
  document_root=/usr/share/server/www
  index=index.html
  directory_listing=off
  logging=on
  keep_alive=on
  timeout=10
  mime.log=text/plain; charset=utf-8

  address also accepts localhost, meaning 127.0.0.1. Boolean values
  accept on/off, true/false, yes/no and 1/0. timeout is the number of
  seconds to wait for a request header or body, from 1 to 300.
  mime.<extension> adds a MIME type or replaces a built-in one; common
  web types (html, css, js, json, txt, png, jpg, gif, svg, pdf, tar,
  zip, wasm, media files and more) are built in and everything else is
  application/octet-stream.

HTTP behaviour
  GET and HEAD only; other methods get 405 with an Allow header.
  HTTP/1.1 and HTTP/1.0 request lines are accepted. Keep-alive is the
  HTTP/1.1 default and is honoured when keep_alive=on and the client
  does not send Connection: close; HTTP/1.0 closes unless the client
  sends Connection: keep-alive. Every response carries Date, Server,
  Content-Type, Content-Length and Connection; files also carry
  Last-Modified. A directory requested without a trailing slash gets a
  301 redirect to the slash form. The query string is ignored for file
  lookup and preserved across that redirect. Percent-encoded paths are
  decoded before lookup.

  Missing files get 404. A directory with no index file gets 403, or a
  sorted HTML listing when directory_listing=on. Malformed requests
  get 400, over-long paths 414 and over-large headers 431.

Safety
  .. path components are refused with 403 after percent-decoding, so
  encoded forms such as %2e%2e are refused too. The document root and
  every requested path are canonicalised component by component,
  resolving symbolic links, and the result must stay inside the root;
  a symlink escaping the root gets 403. Only regular files are served.
  Each connection runs in its own process (at most 64 at once, extra
  connections get 503), so one slow client cannot block the others,
  and the header timeout drops clients that never finish a request.

Limits
  IPv4 only. No TLS, authentication, virtual hosts, range requests,
  caching headers beyond Last-Modified, or request bodies beyond
  discarding a Content-Length body of up to 1 MiB to keep a connection
  reusable; chunked request bodies are refused with 400. Paths are
  limited to 4096 bytes and request headers to 16 KiB. The symlink
  check and the file open are separate steps, so do not serve a root
  that untrusted users can rewrite while the server runs.
