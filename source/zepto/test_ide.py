#!/usr/bin/env python3
import os
import pty
import re
import select
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
BAD_MAIN = '#include <stdio.h>\nint main(void) {\n    printf("hi\\n")\n    return 0;\n}\n'
GOOD_MAIN = '#include <stdio.h>\nint main(void) {\n    printf("hi\\n");\n    return 0;\n}\n'


def run(args, **kwargs):
    return subprocess.run(args, capture_output=True, text=True, timeout=60, **kwargs)


def check(condition, message, extra=""):
    if not condition:
        print("FAIL: " + message)
        if extra:
            print(extra)
        sys.exit(1)
    print("ok: " + message)


def strip_ansi(data):
    text = data.decode(errors="replace")
    return re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", text)


def pty_session(binary, project):
    master, slave = pty.openpty()
    env = dict(os.environ, TERM="xterm", ZEPTO_ROWS="30", ZEPTO_COLS="100")
    proc = subprocess.Popen([binary, project], stdin=slave, stdout=slave,
                            stderr=slave, env=env, close_fds=True)
    os.close(slave)
    buffer = b""

    def read_until(needle, timeout=20):
        nonlocal buffer
        deadline = time.time() + timeout
        while needle.encode() not in strip_ansi(buffer).encode():
            if time.time() > deadline:
                raise AssertionError("waiting for %r, screen tail: %r" %
                                     (needle, strip_ansi(buffer)[-2000:]))
            ready, _, _ = select.select([master], [], [], 0.5)
            if ready:
                try:
                    chunk = os.read(master, 65536)
                except OSError:
                    break
                if not chunk:
                    break
                buffer += chunk
        return strip_ansi(buffer)

    def send(data):
        os.write(master, data)
        time.sleep(0.3)

    try:
        screen = read_until("Project:")
        check("main.c" in screen and "helper.c" in screen,
              "pty: project sidebar lists files", screen[-2000:])
        send(b"\x02")
        screen = read_until("Output (exit")
        check("parsed error" in screen, "pty: build output panel shows errors",
              screen[-2000:])
        buffer = b""
        send(b"\x1b[19~")
        screen = read_until("Ln 3/")
        check("main.c:3:" in screen, "pty: F8 jumps to error file and line",
              screen[-2000:])
        buffer = b""
        send(b"\x1b[12~")
        time.sleep(0.5)
        send(b"\x1b[A")
        time.sleep(0.5)
        send(b"\r")
        screen = read_until("zepto  helper.c")
        check("zepto  helper.c" in screen, "pty: file list opens selected file",
              screen[-2000:])
        send(b"\x11")
        proc.wait(timeout=10)
        check(proc.returncode == 0, "pty: zepto quits cleanly")
    finally:
        if proc.poll() is None:
            proc.kill()
        os.close(master)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        binary = os.path.join(tmp, "zepto-host")
        result = run([os.path.join(HERE, "build.sh"), "host", binary])
        check(result.returncode == 0, "host build", result.stdout + result.stderr)
        project = os.path.join(tmp, "proj")
        os.makedirs(os.path.join(project, "sub"))
        with open(os.path.join(project, "main.c"), "w") as handle:
            handle.write(BAD_MAIN)
        with open(os.path.join(project, "helper.c"), "w") as handle:
            handle.write("int helper(void) { return 1; }\n")
        with open(os.path.join(project, "Makefile"), "w") as handle:
            handle.write("all: main\nmain: main.c\n\tcc -o main main.c\n")

        result = run([binary, "--list", project])
        check(result.returncode == 0 and "main.c" in result.stdout and
              "helper.c" in result.stdout and "Makefile" in result.stdout,
              "--list lists project files", result.stdout + result.stderr)

        result = run([binary, "--build", project])
        check(result.returncode != 0, "--build fails on broken code",
              result.stdout + result.stderr)
        check("main.c:3:" in result.stdout and "1 parsed error" in result.stdout,
              "--build parses file:line:col error", result.stdout)

        pty_session(binary, project)

        with open(os.path.join(project, "main.c"), "w") as handle:
            handle.write(GOOD_MAIN)
        result = run([binary, "--build", project])
        check(result.returncode == 0 and "0 parsed errors" in result.stdout,
              "--build succeeds after fix", result.stdout + result.stderr)
        result = run([os.path.join(project, "main")])
        check(result.stdout == "hi\n", "built program runs", result.stdout)

        single = os.path.join(tmp, "single")
        os.makedirs(single)
        with open(os.path.join(single, "one.c"), "w") as handle:
            handle.write(GOOD_MAIN)
        result = run([binary, "--build", os.path.join(single, "one.c")])
        check(result.returncode == 0 and "$ cc one.c -o one" in result.stdout,
              "--build single file uses cc without Makefile",
              result.stdout + result.stderr)
    print("zepto IDE host tests passed")


if __name__ == "__main__":
    main()
