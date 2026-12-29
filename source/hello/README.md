# hello

Hello world test package for the JapOS `pkg` manager. It exists to exercise
the package format end to end: `licenses/`, `bin/`, `lib/`, `cfg/`,
`package.txt` and `version.txt` in one uncompressed `.tar`, with the SHA-256
recorded in the repository `index.txt`.

The built package is `packages/hello-1.0.0.tar`. Running `hello` after
`pkg install hello` prints its arguments back, which the JapOS test suite uses
to verify installation through the PATH.
