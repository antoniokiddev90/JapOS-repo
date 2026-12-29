JapBasic 1.0.0
==============

JapBasic is a small BASIC interpreter for JapOS. Run it with no arguments
for the interactive interpreter, or pass a program file:

    japbasic
    japbasic /usr/share/japbasic/examples/hello.bas
    japbasic --help
    japbasic --version

Interactive commands
--------------------

    RUN [line]     run the program, optionally from a line
    LIST [a[-b]]   list all lines, one line, or a range
    NEW            clear the program and all variables
    LOAD "file"    load a program from a file
    SAVE "file"    save the program to a file
    CONT           continue after STOP or Ctrl-C
    HELP           show the built-in help
    BYE            exit (QUIT, SYSTEM and EXIT also work)

Type a line number followed by a statement to enter or replace a program
line, and a line number on its own to delete that line. Any other input is
executed immediately in direct mode, for example PRINT 2 + 3.

Program files may use classic line numbers, plain unnumbered lines, or a
mix of both. Unnumbered lines run in file order and receive implicit line
numbers, so GOTO and GOSUB can still target numbered lines.

Language summary
----------------

Statements:
    PRINT expr; expr, expr     ? also means PRINT; ; joins, , jumps a zone
    INPUT ["prompt";] var, ... numeric and string variables
    LINE INPUT ["prompt";] var$
    LET var = expr             LET is optional
    IF cond THEN line          IF cond THEN statements ELSE statements
    IF cond GOTO line
    FOR var = a TO b STEP s ... NEXT [var]
    WHILE cond ... WEND
    GOTO line, GOSUB line, RETURN
    ON expr GOTO/GOSUB line, line, ...
    DIM A(10), B(3, 4), S$(5) indices run from 0 to the given size
    DATA values, READ var, ..., RESTORE [line]
    REM comment                an apostrophe also starts a comment
    END, STOP, RANDOMIZE [seed], CLS, SWAP a, b

Variables are numeric by default and strings with a $ suffix, such as
NAME$. Names are case-insensitive. Arrays are created with size 10 per
dimension when used without DIM. PI, TRUE (-1) and FALSE (0) are preset.

Operators, from loosest to tightest binding:
    OR, XOR
    AND
    NOT, comparisons = <> < > <= >= (true is -1, false is 0)
    + -        + also joins two strings
    * / \ MOD  \ is integer division
    unary - +
    ^          power, right-associative; ** also works

Numbers may be written in decimal, with an exponent such as 1.5E3, or as
&HFF hexadecimal, &O17 octal and &B101 binary. String literals use double
quotes and support the escapes \n, \t, \\ and \".

Functions:
    ABS, INT (floor), FIX (truncate), SGN, SQR, RND, ROUND(x [, places])
    SIN, COS, TAN, ATN, LOG (natural), EXP, TIMER
    LEN, ASC, VAL, INSTR([start,] haystack, needle), TAB(column), SPC(count)
    LEFT$, RIGHT$, MID$, CHR$, STR$, STRING$, SPACE$, UPPER$, LOWER$

RND returns a value in [0, 1). RND(0) repeats the last value and a
negative argument reseeds the generator, as does RANDOMIZE.

Examples are installed in /usr/share/japbasic/examples/:
hello.bas, fizzbuzz.bas, fibonacci.bas, guess.bas, ascii.bas,
strings.bas and data.bas.

Configuration
-------------

The interactive interpreter reads /etc/japbasic/japbasic.conf when present:

    prompt=>
    banner=1

Set banner=0 to hide the startup banner. The JAPBASIC_CONF environment
variable points at a different configuration file.

Limits
------

There is no DEF FN, no file input/output from BASIC programs, and no
INKEY$. Strings are limited to 65536 characters, program lines to 4096
characters, and arrays to 1000000 elements. SIN and COS lose precision
for very large arguments. CHR$ accepts codes from 1 to 255.
