zepto 1.1.0
===========

zepto is a small fullscreen text editor and light IDE for JapOS,
written from scratch. Run it as:

    zepto [file|project-dir]
    zepto --build [file|project-dir]
    zepto --list <project-dir>

A directory argument opens that project: the file list appears on
the left and the first source file (main.c if present) is opened.
--build and --list are non-interactive modes for scripts; --build
prints the captured build output, the parsed errors and exits with
the build's exit code.

Without a file it opens an untitled buffer; Ctrl+S then asks for a
file name. A file that does not exist yet is created on save.

Keys
----

    Ctrl+S        save
    Ctrl+Q        quit (asks first if the buffer is modified)
    Ctrl+F        find: type the text, Enter jumps to the next
                  match (repeat Enter for more), Esc cancels and
                  returns to where the search started
    Ctrl+R        replace all: asks for the text and its
                  replacement, replaces every occurrence
    Ctrl+Z        undo          Ctrl+Y   redo
    Ctrl+O        open another file (save first if modified)
    Ctrl+G        go to line
    Ctrl+A        start of line (toggles indentation / column 0)
    Ctrl+E        end of line
    Ctrl+K        delete the current line
    Ctrl+L        redraw
    Ctrl+P        open a project directory
    F2            focus the project file list
    Ctrl+B, F5    build: make if a Makefile exists in the
                  project, otherwise cc on the current file
                  (a modified buffer is saved first)
    F6            focus the build output panel
    F8            jump to the next parsed build error
    F1, Ctrl+/    help screen
    Arrows, Home, End, PageUp, PageDown, Delete, Backspace and
    Ctrl+Left / Ctrl+Right (word jumps) work as expected.
    Tab inserts spaces up to the next tab stop.

In the file list and output panels the arrow keys move, Enter
opens the selected file or jumps to the selected error location
(file:line or file:line:column, as printed by cc and make), and
Esc returns to the editor. Build output (stdout and stderr) is
captured in the bottom panel; error lines are shown in red.
Building is synchronous: the editor waits for make/cc to finish.

Find and replace are smart-case: an all-lowercase query matches
ignoring case, a query with an uppercase letter matches exactly.

The status bar shows the file name, a * when modified, the
detected language, the last message, and the cursor position.
Line numbers are shown in the gutter and long lines scroll
horizontally. The terminal is always restored on exit.

Configuration
-------------

Settings live in /etc/zepto/zepto.cfg:

    tab_width=4
    line_numbers=1
    syntax=1
    color_status=97;44
    color_line_number=90
    color_current_line_number=93

Syntax highlighting
-------------------

Languages are defined by .cfg files in /etc/zepto/syntax/. The
package ships c.cfg, asm.cfg, lua.cfg and basic.cfg, and the
language is detected from the file extension. Adding a language
needs no recompilation: drop a new .cfg file in that directory.
If a definition is missing, zepto falls back to an equivalent
built-in definition for C, ASM, Lua and Basic.

A definition is one key=value per line; lines starting with #
are comments. Keys:

    name              display name shown in the status bar
    extensions        space separated; entries starting with a
                      dot match the file suffix, other entries
                      match the whole file name
    keywords          space separated words
    types             space separated words (also used for the
                      built-in functions of a language)
    constants         space separated words
    line_comment      comma separated markers; the rest of the
                      line is a comment
    block_comment     comma separated start:end pairs; may span
                      several lines
    strings           string delimiter characters
    string_escape     backslash, double or none
    preprocessor      characters that start a directive line
                      when first on the line (for example # or .)
    prefix_chars      characters starting a register or
                      immediate token (for example %$ in AT&T
                      assembly)
    ident_extra       extra characters allowed in identifiers
    case_insensitive  1 to match the word lists ignoring case
    label_suffix      1 to color word: as a label
    color_keyword, color_type, color_constant, color_comment,
    color_string, color_number, color_preprocessor,
    color_register, color_label, color_function
                      ANSI SGR codes for each category

Numbers are always detected, and an identifier followed by (
uses color_function.

Example: a new language in /etc/zepto/syntax/python.cfg

    name=Python
    extensions=.py
    keywords=def return if elif else for while import from class pass
    types=print len range str int list dict
    constants=None True False
    line_comment=#
    strings="'
    string_escape=backslash
    color_keyword=1;35
    color_string=32
    color_comment=90

Environment
-----------

ZEPTO_CONFIG_DIR overrides the configuration directory
(/etc/zepto by default), which is handy for testing.
