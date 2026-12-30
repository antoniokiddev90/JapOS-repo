#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void print_usage(FILE *out) {
    fprintf(out,
            "jap-new - create a new JapOS app from a template\n"
            "usage: jap-new lua <name>\n"
            "       jap-new c <name>\n"
            "Creates ./<name>/ with source, a build/run script and README.md.\n"
            "Names use lowercase letters, digits, '-' and '_'.\n");
}

static int valid_name(const char *name) {
    size_t length = strlen(name);
    if (!length || length > 48) return 0;
    if (!islower((unsigned char)name[0]) && !isdigit((unsigned char)name[0]))
        return 0;
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];
        if (!islower(c) && !isdigit(c) && c != '-' && c != '_') return 0;
    }
    return 1;
}

static int write_file(const char *path, const char *content, int executable) {
    FILE *file = fopen(path, "w");
    if (!file) {
        fprintf(stderr, "jap-new: cannot write %s: %s\n", path, strerror(errno));
        return -1;
    }
    if (fputs(content, file) == EOF || fclose(file) != 0) {
        fprintf(stderr, "jap-new: cannot write %s: %s\n", path, strerror(errno));
        return -1;
    }
    if (executable) chmod(path, 0755);
    printf("  %s\n", path);
    return 0;
}

static int make_lua_app(const char *name) {
    char path[512];
    char main_lua[4096];
    char readme[2048];
    snprintf(main_lua, sizeof(main_lua),
             "local win = jap.window{title = \"%s\", width = 420, height = 280}\n"
             "\n"
             "local clicks = 0\n"
             "local status = win:label{x = 24, y = 96, text = \"Clicks: 0\"}\n"
             "\n"
             "local function draw()\n"
             "  win:clear(\"#eef2f7\")\n"
             "  win:text(24, 20, \"%s\", \"#182030\", 2)\n"
             "  win:text(24, 56, \"Edit main.lua and run it again.\", \"gray\")\n"
             "  win:present()\n"
             "end\n"
             "\n"
             "win:button{x = 24, y = 130, width = 160, height = 38,\n"
             "  label = \"Click me\",\n"
             "  on_click = function()\n"
             "    clicks = clicks + 1\n"
             "    status:set_text(\"Clicks: \" .. clicks)\n"
             "  end}\n"
             "\n"
             "win:on_key(function(ev)\n"
             "  if ev.key == 27 then win:close() end\n"
             "end)\n"
             "\n"
             "draw()\n"
             "jap.run()\n",
             name, name);
    snprintf(readme, sizeof(readme),
             "# %s\n"
             "\n"
             "A JapOS Lua app created with `jap-new lua %s`.\n"
             "\n"
             "Run it (needs the jap-sdk package and the desktop running):\n"
             "\n"
             "    jap-lua main.lua\n"
             "\n"
             "or `./run.sh`. The `jap` module is preloaded by jap-lua; the full\n"
             "API is documented in /usr/share/jap-sdk/README.txt and more\n"
             "examples live in /usr/share/jap-sdk/examples/lua/.\n",
             name, name);
    snprintf(path, sizeof(path), "%s/main.lua", name);
    if (write_file(path, main_lua, 0) < 0) return -1;
    snprintf(path, sizeof(path), "%s/run.sh", name);
    if (write_file(path, "#!/bin/sh\nset -eu\ncd \"$(dirname \"$0\")\"\n"
                         "exec jap-lua main.lua \"$@\"\n",
                   1) < 0)
        return -1;
    snprintf(path, sizeof(path), "%s/README.md", name);
    if (write_file(path, readme, 0) < 0) return -1;
    printf("Run it with: cd %s && jap-lua main.lua\n", name);
    return 0;
}

static int make_c_app(const char *name) {
    char path[512];
    char main_c[6144];
    char build_sh[1024];
    char readme[2048];
    snprintf(main_c, sizeof(main_c),
             "#include <gui.h>\n"
             "#include <stdio.h>\n"
             "#include <string.h>\n"
             "\n"
             "#define BUTTON_ID 1\n"
             "#define LABEL_ID 2\n"
             "\n"
             "int main(void) {\n"
             "    gui_t *gui = gui_connect(\"%s\");\n"
             "    if (!gui) {\n"
             "        fprintf(stderr, \"%s: start the desktop first (ui)\\n\");\n"
             "        return 1;\n"
             "    }\n"
             "    int win = gui_create_window(gui, \"%s\", 420, 280, \"%s\");\n"
             "    if (win < 0) {\n"
             "        gui_disconnect(gui);\n"
             "        return 1;\n"
             "    }\n"
             "    int clicks = 0;\n"
             "    gui_clear(gui, win, GUI_RGB(238, 242, 247));\n"
             "    gui_text(gui, win, 24, 20, 2, GUI_RGB(24, 32, 48), \"%s\");\n"
             "    gui_text(gui, win, 24, 56, 1, GUI_GRAY,\n"
             "             \"Edit main.c, rebuild with ./build.sh\");\n"
             "    gui_button(gui, win, BUTTON_ID, 24, 130, 160, 38, \"Click me\");\n"
             "    gui_label(gui, win, LABEL_ID, 24, 96, GUI_BLACK, \"Clicks: 0\");\n"
             "    gui_present(gui, win);\n"
             "    struct gui_event event;\n"
             "    for (;;) {\n"
             "        if (gui_wait_event(gui, &event) < 0) break;\n"
             "        if (event.type == GUI_EV_CLOSE) break;\n"
             "        if (event.type == GUI_EV_KEY && event.key == GUI_KEY_ESCAPE)\n"
             "            break;\n"
             "        if (event.type == GUI_EV_BUTTON && event.widget == BUTTON_ID) {\n"
             "            char line[64];\n"
             "            clicks++;\n"
             "            snprintf(line, sizeof(line), \"Clicks: %%d\", clicks);\n"
             "            gui_label(gui, win, LABEL_ID, 24, 96, GUI_BLACK, line);\n"
             "            gui_present(gui, win);\n"
             "        }\n"
             "    }\n"
             "    gui_destroy_window(gui, win);\n"
             "    gui_disconnect(gui);\n"
             "    return 0;\n"
             "}\n",
             name, name, name, name, name);
    snprintf(build_sh, sizeof(build_sh),
             "#!/bin/sh\n"
             "set -eu\n"
             "cd \"$(dirname \"$0\")\"\n"
             "cc -O2 -Wall -o %s main.c -lgui\n"
             "echo \"built ./%s\"\n",
             name, name);
    snprintf(readme, sizeof(readme),
             "# %s\n"
             "\n"
             "A JapOS C app created with `jap-new c %s`. It uses libgui\n"
             "(/usr/lib/libgui.a, header /usr/include/gui.h).\n"
             "\n"
             "Build and run inside JapOS (desktop running):\n"
             "\n"
             "    ./build.sh\n"
             "    ./%s\n"
             "\n"
             "That is `cc -O2 -Wall -o %s main.c -lgui`. More examples live in\n"
             "/usr/share/jap-sdk/examples/c/ and the API is documented in\n"
             "/usr/share/jap-sdk/README.txt.\n",
             name, name, name, name);
    snprintf(path, sizeof(path), "%s/main.c", name);
    if (write_file(path, main_c, 0) < 0) return -1;
    snprintf(path, sizeof(path), "%s/build.sh", name);
    if (write_file(path, build_sh, 1) < 0) return -1;
    snprintf(path, sizeof(path), "%s/README.md", name);
    if (write_file(path, readme, 0) < 0) return -1;
    printf("Build it with: cd %s && ./build.sh && ./%s\n", name, name);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 ||
                      strcmp(argv[1], "-h") == 0)) {
        print_usage(stdout);
        return 0;
    }
    if (argc != 3 ||
        (strcmp(argv[1], "lua") != 0 && strcmp(argv[1], "c") != 0)) {
        print_usage(stderr);
        return 1;
    }
    const char *kind = argv[1];
    const char *name = argv[2];
    if (!valid_name(name)) {
        fprintf(stderr,
                "jap-new: invalid name '%s' (lowercase letters, digits, '-' "
                "and '_', max 48 chars)\n",
                name);
        return 1;
    }
    struct stat st;
    if (stat(name, &st) == 0) {
        fprintf(stderr, "jap-new: %s already exists, refusing to overwrite\n",
                name);
        return 1;
    }
    if (mkdir(name, 0755) < 0) {
        fprintf(stderr, "jap-new: cannot create %s: %s\n", name,
                strerror(errno));
        return 1;
    }
    printf("created %s app in ./%s/\n", kind, name);
    int rc = strcmp(kind, "lua") == 0 ? make_lua_app(name) : make_c_app(name);
    return rc < 0 ? 1 : 0;
}
