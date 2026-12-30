#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define ZEPTO_VERSION "1.1.0"
#define MAX_LANGS 64
#define MAX_UNDO 128

enum {
    KEY_NONE = 0,
    KEY_ESC = 1000,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_DELETE,
    KEY_CTRL_LEFT,
    KEY_CTRL_RIGHT,
    KEY_F1,
    KEY_F2,
    KEY_F5,
    KEY_F6,
    KEY_F8,
    KEY_EOF
};

enum PromptMode {
    PROMPT_NONE,
    PROMPT_FIND,
    PROMPT_REPLACE_FIND,
    PROMPT_REPLACE_WITH,
    PROMPT_SAVE_AS,
    PROMPT_OPEN,
    PROMPT_OPEN_PROJECT,
    PROMPT_GOTO,
    PROMPT_CONFIRM_QUIT
};

typedef struct {
    char name[48];
    char **extensions;
    int extension_count;
    char **keywords;
    int keyword_count;
    char **types;
    int type_count;
    char **constants;
    int constant_count;
    char line_comment[4][16];
    int line_comment_count;
    char block_start[4][16];
    char block_end[4][16];
    int block_count;
    char strings[8];
    char string_escape[16];
    char preprocessor[8];
    char prefix_chars[8];
    char ident_extra[16];
    int case_insensitive;
    int label_suffix;
    char color_keyword[16];
    char color_type[16];
    char color_constant[16];
    char color_comment[16];
    char color_string[16];
    char color_number[16];
    char color_preprocessor[16];
    char color_register[16];
    char color_label[16];
    char color_function[16];
} Lang;

typedef struct {
    char *text;
    int row;
    int col;
    int modified;
} Snapshot;

static Lang langs[MAX_LANGS];
static int lang_count;
static Lang *current_lang;

static char **lines;
static int line_count;
static int line_capacity;
static int cursor_row;
static int cursor_col;
static int row_offset;
static int col_offset;
static int modified;
static char filename[512];
static char status_message[256];
static int tab_width = 4;
static int show_line_numbers = 1;
static int syntax_enabled = 1;
static char color_status[16] = "97;44";
static char color_line_number[16] = "90";
static char color_current_line_number[16] = "93";
static char config_dir[512] = "/etc/zepto";

static enum PromptMode prompt_mode = PROMPT_NONE;
static char prompt_text[256];
static char find_query[256];
static char replace_query[256];
static int find_saved_row;
static int find_saved_col;
static int show_help;
static int quit_requested;

static Snapshot undo_stack[MAX_UNDO];
static int undo_count;
static Snapshot redo_stack[MAX_UNDO];
static int redo_count;
static int last_was_insert;

static struct termios original_termios;
static int have_termios;
static int terminal_restored = 1;

static void *xmalloc(size_t size) {
    void *ptr = malloc(size ? size : 1);
    if (!ptr) exit(1);
    return ptr;
}

static void *xrealloc(void *ptr, size_t size) {
    void *next = realloc(ptr, size ? size : 1);
    if (!next) exit(1);
    return next;
}

static char *xstrdup(const char *text) {
    size_t len = strlen(text);
    char *copy = xmalloc(len + 1);
    memcpy(copy, text, len + 1);
    return copy;
}

static char *xstrndup(const char *text, size_t len) {
    char *copy = xmalloc(len + 1);
    memcpy(copy, text, len);
    copy[len] = 0;
    return copy;
}

static void trim(char *text) {
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == ' ' || text[len - 1] == '\t' ||
                       text[len - 1] == '\r' || text[len - 1] == '\n'))
        text[--len] = 0;
    size_t start = 0;
    while (text[start] == ' ' || text[start] == '\t') start++;
    if (start > 0) memmove(text, text + start, strlen(text + start) + 1);
}

static int valid_color(const char *text) {
    if (!text[0]) return 0;
    for (int i = 0; text[i]; i++) {
        if (!isdigit((unsigned char)text[i]) && text[i] != ';') return 0;
    }
    return 1;
}

static void set_color(char *dst, const char *value) {
    if (valid_color(value)) {
        strncpy(dst, value, 15);
        dst[15] = 0;
    }
}

static void add_word(char ***list, int *count, const char *word) {
    *list = xrealloc(*list, sizeof(char *) * (size_t)(*count + 1));
    (*list)[*count] = xstrdup(word);
    (*count)++;
}

static void parse_word_list(char ***list, int *count, char *value) {
    char *save = NULL;
    char *token = strtok_r(value, " \t,", &save);
    while (token) {
        add_word(list, count, token);
        token = strtok_r(NULL, " \t,", &save);
    }
}

static void lang_defaults(Lang *lang) {
    memset(lang, 0, sizeof(*lang));
    strcpy(lang->name, "Text");
    strcpy(lang->string_escape, "backslash");
    strcpy(lang->color_keyword, "1;35");
    strcpy(lang->color_type, "36");
    strcpy(lang->color_constant, "33");
    strcpy(lang->color_comment, "90");
    strcpy(lang->color_string, "32");
    strcpy(lang->color_number, "93");
    strcpy(lang->color_preprocessor, "34");
    strcpy(lang->color_register, "96");
    strcpy(lang->color_label, "1;33");
    strcpy(lang->color_function, "94");
}

static void lang_apply(Lang *lang, const char *key, char *value) {
    if (strcmp(key, "name") == 0) {
        strncpy(lang->name, value, sizeof(lang->name) - 1);
        lang->name[sizeof(lang->name) - 1] = 0;
    } else if (strcmp(key, "extensions") == 0) {
        parse_word_list(&lang->extensions, &lang->extension_count, value);
    } else if (strcmp(key, "keywords") == 0) {
        parse_word_list(&lang->keywords, &lang->keyword_count, value);
    } else if (strcmp(key, "types") == 0) {
        parse_word_list(&lang->types, &lang->type_count, value);
    } else if (strcmp(key, "constants") == 0) {
        parse_word_list(&lang->constants, &lang->constant_count, value);
    } else if (strcmp(key, "line_comment") == 0) {
        char *save = NULL;
        char *token = strtok_r(value, ",", &save);
        while (token && lang->line_comment_count < 4) {
            trim(token);
            if (token[0]) {
                strncpy(lang->line_comment[lang->line_comment_count], token, 15);
                lang->line_comment_count++;
            }
            token = strtok_r(NULL, ",", &save);
        }
    } else if (strcmp(key, "block_comment") == 0) {
        char *save = NULL;
        char *token = strtok_r(value, ",", &save);
        while (token && lang->block_count < 4) {
            trim(token);
            char *colon = strchr(token, ':');
            if (colon && colon != token && colon[1]) {
                *colon = 0;
                trim(token);
                trim(colon + 1);
                strncpy(lang->block_start[lang->block_count], token, 15);
                strncpy(lang->block_end[lang->block_count], colon + 1, 15);
                lang->block_count++;
            }
            token = strtok_r(NULL, ",", &save);
        }
    } else if (strcmp(key, "strings") == 0) {
        strncpy(lang->strings, value, sizeof(lang->strings) - 1);
    } else if (strcmp(key, "string_escape") == 0) {
        strncpy(lang->string_escape, value, sizeof(lang->string_escape) - 1);
    } else if (strcmp(key, "preprocessor") == 0) {
        strncpy(lang->preprocessor, value, sizeof(lang->preprocessor) - 1);
    } else if (strcmp(key, "prefix_chars") == 0) {
        strncpy(lang->prefix_chars, value, sizeof(lang->prefix_chars) - 1);
    } else if (strcmp(key, "ident_extra") == 0) {
        strncpy(lang->ident_extra, value, sizeof(lang->ident_extra) - 1);
    } else if (strcmp(key, "case_insensitive") == 0) {
        lang->case_insensitive = atoi(value) != 0;
    } else if (strcmp(key, "label_suffix") == 0) {
        lang->label_suffix = atoi(value) != 0;
    } else if (strcmp(key, "color_keyword") == 0) {
        set_color(lang->color_keyword, value);
    } else if (strcmp(key, "color_type") == 0) {
        set_color(lang->color_type, value);
    } else if (strcmp(key, "color_constant") == 0) {
        set_color(lang->color_constant, value);
    } else if (strcmp(key, "color_comment") == 0) {
        set_color(lang->color_comment, value);
    } else if (strcmp(key, "color_string") == 0) {
        set_color(lang->color_string, value);
    } else if (strcmp(key, "color_number") == 0) {
        set_color(lang->color_number, value);
    } else if (strcmp(key, "color_preprocessor") == 0) {
        set_color(lang->color_preprocessor, value);
    } else if (strcmp(key, "color_register") == 0) {
        set_color(lang->color_register, value);
    } else if (strcmp(key, "color_label") == 0) {
        set_color(lang->color_label, value);
    } else if (strcmp(key, "color_function") == 0) {
        set_color(lang->color_function, value);
    }
}

static int lang_parse_line(Lang *lang, char *line) {
    trim(line);
    if (!line[0] || line[0] == '#') return 0;
    char *eq = strchr(line, '=');
    if (!eq) return 0;
    *eq = 0;
    char *key = line;
    char *value = eq + 1;
    trim(key);
    trim(value);
    lang_apply(lang, key, value);
    return 1;
}

static int lang_from_text(const char *text, Lang *lang) {
    lang_defaults(lang);
    char *copy = xstrdup(text);
    char *save = NULL;
    char *line = strtok_r(copy, "\n", &save);
    int seen = 0;
    while (line) {
        seen += lang_parse_line(lang, line);
        line = strtok_r(NULL, "\n", &save);
    }
    free(copy);
    return seen > 0 && lang->extension_count > 0;
}

static int lang_from_file(const char *path, Lang *lang) {
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    lang_defaults(lang);
    char buffer[8192];
    int seen = 0;
    while (fgets(buffer, sizeof(buffer), file)) {
        seen += lang_parse_line(lang, buffer);
    }
    fclose(file);
    return seen > 0 && lang->extension_count > 0;
}

static const char builtin_c[] =
    "name=C\n"
    "extensions=.c .h\n"
    "keywords=auto break case const continue default do else enum extern for goto if inline register restrict return sizeof static struct switch typedef union volatile while _Generic _Noreturn _Static_assert _Thread_local\n"
    "types=void char short int long float double signed unsigned _Bool _Complex bool size_t ssize_t ptrdiff_t intptr_t uintptr_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t FILE va_list pid_t off_t time_t clock_t\n"
    "constants=NULL true false EOF stdin stdout stderr EXIT_SUCCESS EXIT_FAILURE\n"
    "line_comment=//\n"
    "block_comment=/*:*/\n"
    "strings=\"'\n"
    "string_escape=backslash\n"
    "preprocessor=#\n"
    "color_keyword=1;35\ncolor_type=36\ncolor_constant=33\ncolor_comment=90\n"
    "color_string=32\ncolor_number=93\ncolor_preprocessor=34\ncolor_function=94\n";

static const char builtin_asm[] =
    "name=ASM\n"
    "extensions=.s .S .asm\n"
    "keywords=mov movb movw movl movq movabs movsb movsw movsl movsq lea push pushw pushl pushq pop popw popl popq call ret retq jmp je jne jz jnz jl jle jg jge ja jae jb jbe jc jnc jo jno js jns jp jnp cmp cmpb cmpw cmpl cmpq test testb testw testl testq add addb addw addl addq sub subb subw subl subq mul imul div idiv inc incb incw incl incq dec decb decw decl decq neg not and andb andw andl andq or orb orw orl orq xor xorb xorw xorl xorq shl shr sal sar rol ror syscall sysret int iret iretq nop hlt cli sti cld std in out ins outs lidt lgdt lldt ltr movzx movsx movsxd cmove cmovne cmovl cmovle cmovg cmovge cmova cmovae cmovb cmovbe sete setne setl setle setg setge seta setae setb setbe loop loope loopne enter leave xchg lock rep repe repne stosb stosw stosl stosq lodsb lodsw lodsl lodsq cmpsb scasb cbw cwde cdqe cwd cdq cqo wait fld fild fst fstp fadd fsub fmul fdiv fxch pusha popa pushf popf sahf lahf rdmsr wrmsr cpuid rdtsc swapgs movsbq\n"
    "types=byte word dword qword ptr offset short near far\n"
    "constants=\n"
    "line_comment=#,;\n"
    "block_comment=/*:*/\n"
    "strings=\"\n"
    "string_escape=backslash\n"
    "preprocessor=.\n"
    "prefix_chars=%$\n"
    "ident_extra=._$\n"
    "case_insensitive=1\n"
    "label_suffix=1\n"
    "color_keyword=1;35\ncolor_type=36\ncolor_comment=90\ncolor_string=32\n"
    "color_number=93\ncolor_preprocessor=34\ncolor_register=96\ncolor_label=1;33\n";

static const char builtin_lua[] =
    "name=Lua\n"
    "extensions=.lua\n"
    "keywords=and break do else elseif end for function goto if in local not or repeat return then until while\n"
    "types=print pairs ipairs tostring tonumber type setmetatable getmetatable pcall xpcall error assert require select unpack rawget rawset rawequal next load loadstring coroutine string table math io os debug utf8 arg\n"
    "constants=nil true false\n"
    "line_comment=--\n"
    "block_comment=--[[ : ]]\n"
    "strings=\"'\n"
    "string_escape=backslash\n"
    "color_keyword=1;35\ncolor_type=36\ncolor_constant=33\ncolor_comment=90\n"
    "color_string=32\ncolor_number=93\ncolor_function=94\n";

static const char builtin_basic[] =
    "name=Basic\n"
    "extensions=.bas .bi .vb\n"
    "keywords=print input let dim redim preserve if then else elseif end for to step next while wend do loop until select case goto gosub return sub function call exit const rem and or not xor mod as open close read write data restore on error resume declare type shared static public private byval byref optional each in is like new set get property with declare enum union namespace using alias extends implements virtual abstract operator overload constructor destructor this base true false\n"
    "types=integer long single double string boolean byte short uinteger ulongint longint variant any ptr zstring wstring\n"
    "constants=true false null nothing\n"
    "line_comment='\n"
    "strings=\"\n"
    "string_escape=double\n"
    "case_insensitive=1\n"
    "label_suffix=1\n"
    "color_keyword=1;35\ncolor_type=36\ncolor_constant=33\ncolor_comment=90\n"
    "color_string=32\ncolor_number=93\ncolor_label=1;33\ncolor_function=94\n";

static int lang_name_taken(const char *name) {
    for (int i = 0; i < lang_count; i++) {
        if (strcasecmp(langs[i].name, name) == 0) return 1;
    }
    return 0;
}

static void load_languages(void) {
    char dir_path[640];
    snprintf(dir_path, sizeof(dir_path), "%s/syntax", config_dir);
    DIR *dir = opendir(dir_path);
    if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL && lang_count < MAX_LANGS) {
            size_t len = strlen(entry->d_name);
            if (len < 5 || strcasecmp(entry->d_name + len - 4, ".cfg") != 0) continue;
            char path[1024];
            snprintf(path, sizeof(path), "%s/%s", dir_path, entry->d_name);
            Lang lang;
            if (lang_from_file(path, &lang) && !lang_name_taken(lang.name)) {
                langs[lang_count++] = lang;
            }
        }
        closedir(dir);
    }
    const char *builtins[4];
    builtins[0] = builtin_c;
    builtins[1] = builtin_asm;
    builtins[2] = builtin_lua;
    builtins[3] = builtin_basic;
    for (int i = 0; i < 4 && lang_count < MAX_LANGS; i++) {
        Lang lang;
        if (lang_from_text(builtins[i], &lang) && !lang_name_taken(lang.name)) {
            langs[lang_count++] = lang;
        }
    }
}

static void detect_language(void) {
    current_lang = NULL;
    if (!syntax_enabled || !filename[0]) return;
    const char *base = strrchr(filename, '/');
    base = base ? base + 1 : filename;
    for (int i = 0; i < lang_count; i++) {
        for (int j = 0; j < langs[i].extension_count; j++) {
            const char *ext = langs[i].extensions[j];
            if (ext[0] == '.') {
                size_t blen = strlen(base);
                size_t elen = strlen(ext);
                if (blen > elen && strcasecmp(base + blen - elen, ext) == 0) {
                    current_lang = &langs[i];
                    return;
                }
            } else if (strcasecmp(base, ext) == 0) {
                current_lang = &langs[i];
                return;
            }
        }
    }
}

static void load_config(void) {
    const char *env_dir = getenv("ZEPTO_CONFIG_DIR");
    if (env_dir && env_dir[0]) {
        strncpy(config_dir, env_dir, sizeof(config_dir) - 1);
        config_dir[sizeof(config_dir) - 1] = 0;
    }
    char path[640];
    snprintf(path, sizeof(path), "%s/zepto.cfg", config_dir);
    FILE *file = fopen(path, "r");
    if (!file) return;
    char buffer[1024];
    while (fgets(buffer, sizeof(buffer), file)) {
        trim(buffer);
        if (!buffer[0] || buffer[0] == '#') continue;
        char *eq = strchr(buffer, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = buffer;
        char *value = eq + 1;
        trim(key);
        trim(value);
        if (strcmp(key, "tab_width") == 0) {
            int parsed = atoi(value);
            if (parsed >= 1 && parsed <= 16) tab_width = parsed;
        } else if (strcmp(key, "line_numbers") == 0) {
            show_line_numbers = atoi(value) != 0;
        } else if (strcmp(key, "syntax") == 0) {
            syntax_enabled = atoi(value) != 0;
        } else if (strcmp(key, "color_status") == 0) {
            set_color(color_status, value);
        } else if (strcmp(key, "color_line_number") == 0) {
            set_color(color_line_number, value);
        } else if (strcmp(key, "color_current_line_number") == 0) {
            set_color(color_current_line_number, value);
        }
    }
    fclose(file);
}

static void ensure_capacity(int needed) {
    if (needed <= line_capacity) return;
    int capacity = line_capacity ? line_capacity * 2 : 64;
    while (capacity < needed) capacity *= 2;
    lines = xrealloc(lines, sizeof(char *) * (size_t)capacity);
    line_capacity = capacity;
}

static void insert_line_at(int index, const char *text) {
    ensure_capacity(line_count + 1);
    for (int i = line_count; i > index; i--) lines[i] = lines[i - 1];
    lines[index] = xstrdup(text);
    line_count++;
}

static void delete_line_at(int index) {
    free(lines[index]);
    for (int i = index; i + 1 < line_count; i++) lines[i] = lines[i + 1];
    line_count--;
}

static void clear_buffer(void) {
    for (int i = 0; i < line_count; i++) free(lines[i]);
    line_count = 0;
}

static char *buffer_to_text(void) {
    size_t total = 1;
    for (int i = 0; i < line_count; i++) total += strlen(lines[i]) + 1;
    char *text = xmalloc(total);
    size_t pos = 0;
    for (int i = 0; i < line_count; i++) {
        size_t len = strlen(lines[i]);
        memcpy(text + pos, lines[i], len);
        pos += len;
        if (i + 1 < line_count) text[pos++] = '\n';
    }
    text[pos] = 0;
    return text;
}

static void buffer_from_text(const char *text) {
    clear_buffer();
    const char *start = text;
    for (;;) {
        const char *newline = strchr(start, '\n');
        if (!newline) {
            insert_line_at(line_count, start);
            break;
        }
        char *line = xstrndup(start, (size_t)(newline - start));
        insert_line_at(line_count, line);
        free(line);
        start = newline + 1;
        if (!*start) {
            insert_line_at(line_count, "");
            break;
        }
    }
    if (line_count == 0) insert_line_at(0, "");
}

static void snapshot_push(Snapshot *stack, int *count) {
    if (*count >= MAX_UNDO) {
        free(stack[0].text);
        memmove(stack, stack + 1, sizeof(Snapshot) * (MAX_UNDO - 1));
        *count = MAX_UNDO - 1;
    }
    stack[*count].text = buffer_to_text();
    stack[*count].row = cursor_row;
    stack[*count].col = cursor_col;
    stack[*count].modified = modified;
    (*count)++;
}

static void snapshot_clear(Snapshot *stack, int *count) {
    for (int i = 0; i < *count; i++) free(stack[i].text);
    *count = 0;
}

static void push_undo(int coalesce) {
    if (coalesce && last_was_insert && undo_count > 0) return;
    snapshot_push(undo_stack, &undo_count);
    snapshot_clear(redo_stack, &redo_count);
}

static void restore_snapshot(Snapshot *snapshot) {
    buffer_from_text(snapshot->text);
    cursor_row = snapshot->row;
    cursor_col = snapshot->col;
    modified = snapshot->modified;
    if (cursor_row >= line_count) cursor_row = line_count - 1;
    if (cursor_row < 0) cursor_row = 0;
    int len = (int)strlen(lines[cursor_row]);
    if (cursor_col > len) cursor_col = len;
    if (cursor_col < 0) cursor_col = 0;
    free(snapshot->text);
    snapshot->text = NULL;
}

static void do_undo(void) {
    if (undo_count == 0) {
        snprintf(status_message, sizeof(status_message), "Nothing to undo");
        return;
    }
    snapshot_push(redo_stack, &redo_count);
    undo_count--;
    restore_snapshot(&undo_stack[undo_count]);
    last_was_insert = 0;
    snprintf(status_message, sizeof(status_message), "Undo");
}

static void do_redo(void) {
    if (redo_count == 0) {
        snprintf(status_message, sizeof(status_message), "Nothing to redo");
        return;
    }
    snapshot_push(undo_stack, &undo_count);
    redo_count--;
    restore_snapshot(&redo_stack[redo_count]);
    last_was_insert = 0;
    snprintf(status_message, sizeof(status_message), "Redo");
}

static void set_status(const char *fmt, const char *arg) {
    snprintf(status_message, sizeof(status_message), fmt, arg);
}

static int load_file(const char *path) {
    strncpy(filename, path, sizeof(filename) - 1);
    filename[sizeof(filename) - 1] = 0;
    clear_buffer();
    cursor_row = 0;
    cursor_col = 0;
    row_offset = 0;
    col_offset = 0;
    modified = 0;
    snapshot_clear(undo_stack, &undo_count);
    snapshot_clear(redo_stack, &redo_count);
    FILE *file = fopen(path, "r");
    if (!file) {
        insert_line_at(0, "");
        if (errno == ENOENT) {
            set_status("New file: %s", path);
        } else {
            snprintf(status_message, sizeof(status_message),
                     "Cannot open %s: %s", path, strerror(errno));
        }
        detect_language();
        return -1;
    }
    char chunk[4096];
    char *pending = NULL;
    size_t pending_len = 0;
    size_t pending_cap = 0;
    while (fgets(chunk, sizeof(chunk), file)) {
        size_t len = strlen(chunk);
        int ends_line = len > 0 && chunk[len - 1] == '\n';
        if (pending_len + len + 1 > pending_cap) {
            pending_cap = (pending_len + len + 1) * 2;
            pending = xrealloc(pending, pending_cap);
        }
        memcpy(pending + pending_len, chunk, len + 1);
        pending_len += len;
        if (ends_line) {
            pending_len--;
            pending[pending_len] = 0;
            if (pending_len > 0 && pending[pending_len - 1] == '\r')
                pending[--pending_len] = 0;
            insert_line_at(line_count, pending);
            pending_len = 0;
            pending[0] = 0;
        }
    }
    fclose(file);
    if (pending_len > 0) {
        if (pending[pending_len - 1] == '\r') pending[--pending_len] = 0;
        insert_line_at(line_count, pending);
    }
    free(pending);
    if (line_count == 0) insert_line_at(0, "");
    snprintf(status_message, sizeof(status_message), "Opened %s (%d lines)",
             path, line_count);
    detect_language();
    return 0;
}

static int save_file(void) {
    if (!filename[0]) return -2;
    int fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        snprintf(status_message, sizeof(status_message), "Save failed: %s",
                 strerror(errno));
        return -1;
    }
    for (int i = 0; i < line_count; i++) {
        const char *text = lines[i];
        size_t len = strlen(text);
        size_t done = 0;
        while (done < len) {
            ssize_t written = write(fd, text + done, len - done);
            if (written <= 0) {
                snprintf(status_message, sizeof(status_message),
                         "Save failed: %s", strerror(errno));
                close(fd);
                return -1;
            }
            done += (size_t)written;
        }
        if (write(fd, "\n", 1) != 1) {
            snprintf(status_message, sizeof(status_message),
                     "Save failed: %s", strerror(errno));
            close(fd);
            return -1;
        }
    }
    close(fd);
    modified = 0;
    snprintf(status_message, sizeof(status_message), "Saved %s (%d lines)",
             filename, line_count);
    return 0;
}

enum Focus {
    FOCUS_EDITOR,
    FOCUS_FILES,
    FOCUS_OUTPUT
};

typedef struct {
    char file[512];
    int line;
    int col;
    char message[256];
    int output_index;
} BuildError;

static char project_dir[512];
static char build_dir[512];
static char **project_files;
static int project_file_count;
static int project_file_capacity;
static int project_selected;
static int project_scroll;
static char **output_lines;
static int output_count;
static int output_capacity;
static int output_selected;
static int output_scroll;
static int output_exit_code;
static int output_visible;
static BuildError *build_errors;
static int build_error_count;
static int build_error_capacity;
static int next_error_index;
static enum Focus focus_mode = FOCUS_EDITOR;
static int sidebar_visible;
static int interactive_mode;

static void clamp_cursor(void);
static void draw_screen(void);
static int load_file(const char *path);
static int save_file(void);

static int is_directory_path(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void path_join(char *out, size_t size, const char *dir, const char *name) {
    if (!dir[0] || strcmp(dir, ".") == 0) {
        snprintf(out, size, "%s", name);
    } else if (dir[strlen(dir) - 1] == '/') {
        snprintf(out, size, "%s%s", dir, name);
    } else {
        snprintf(out, size, "%s/%s", dir, name);
    }
}

static void dirname_of(const char *path, char *out, size_t size) {
    const char *slash = strrchr(path, '/');
    if (!slash) {
        snprintf(out, size, ".");
    } else if (slash == path) {
        snprintf(out, size, "/");
    } else {
        size_t len = (size_t)(slash - path);
        if (len >= size) len = size - 1;
        memcpy(out, path, len);
        out[len] = 0;
    }
}

static const char *basename_of(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static int string_compare(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void project_add_file(const char *rel) {
    if (project_file_count >= 512) return;
    if (project_file_count >= project_file_capacity) {
        project_file_capacity = project_file_capacity ? project_file_capacity * 2 : 64;
        project_files = xrealloc(project_files,
                                 sizeof(char *) * (size_t)project_file_capacity);
    }
    project_files[project_file_count++] = xstrdup(rel);
}

static void scan_project(const char *rel, int depth) {
    char dir_path[1024];
    if (rel[0]) path_join(dir_path, sizeof(dir_path), project_dir, rel);
    else snprintf(dir_path, sizeof(dir_path), "%s", project_dir);
    DIR *dir = opendir(dir_path);
    if (!dir) return;
    char **names = NULL;
    int count = 0;
    int capacity = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        if (count >= capacity) {
            capacity = capacity ? capacity * 2 : 32;
            names = xrealloc(names, sizeof(char *) * (size_t)capacity);
        }
        names[count++] = xstrdup(entry->d_name);
    }
    closedir(dir);
    qsort(names, (size_t)count, sizeof(char *), string_compare);
    for (int i = 0; i < count; i++) {
        char child_rel[1024];
        if (rel[0]) path_join(child_rel, sizeof(child_rel), rel, names[i]);
        else snprintf(child_rel, sizeof(child_rel), "%s", names[i]);
        char child_path[1024];
        path_join(child_path, sizeof(child_path), project_dir, child_rel);
        struct stat st;
        if (stat(child_path, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                if (depth < 6) scan_project(child_rel, depth + 1);
            } else if (S_ISREG(st.st_mode)) {
                project_add_file(child_rel);
            }
        }
        free(names[i]);
    }
    free(names);
}

static void select_project_file_for_current(void) {
    if (!project_dir[0] || !filename[0]) return;
    size_t dir_len = strlen(project_dir);
    const char *rel = NULL;
    if (strncmp(filename, project_dir, dir_len) == 0 && filename[dir_len] == '/')
        rel = filename + dir_len + 1;
    else if (strchr(filename, '/') == NULL)
        rel = filename;
    if (!rel) return;
    for (int i = 0; i < project_file_count; i++) {
        if (strcmp(project_files[i], rel) == 0) {
            project_selected = i;
            return;
        }
    }
}

static void refresh_project(void) {
    char selected_name[512] = "";
    if (project_selected >= 0 && project_selected < project_file_count)
        snprintf(selected_name, sizeof(selected_name), "%s",
                 project_files[project_selected]);
    for (int i = 0; i < project_file_count; i++) free(project_files[i]);
    project_file_count = 0;
    if (project_dir[0]) scan_project("", 0);
    project_selected = 0;
    if (selected_name[0]) {
        for (int i = 0; i < project_file_count; i++) {
            if (strcmp(project_files[i], selected_name) == 0) {
                project_selected = i;
                break;
            }
        }
    }
    if (project_selected >= project_file_count)
        project_selected = project_file_count > 0 ? project_file_count - 1 : 0;
    select_project_file_for_current();
}

static int has_makefile(const char *dir) {
    char path[1024];
    path_join(path, sizeof(path), dir, "Makefile");
    if (file_exists(path)) return 1;
    path_join(path, sizeof(path), dir, "makefile");
    return file_exists(path);
}

static int open_project(const char *dir, int open_first) {
    if (!is_directory_path(dir)) {
        snprintf(status_message, sizeof(status_message),
                 "Not a directory: %s", dir);
        return -1;
    }
    snprintf(project_dir, sizeof(project_dir), "%s", dir);
    size_t len = strlen(project_dir);
    while (len > 1 && project_dir[len - 1] == '/') project_dir[--len] = 0;
    sidebar_visible = 1;
    refresh_project();
    if (open_first && project_file_count > 0) {
        int choice = 0;
        for (int i = 0; i < project_file_count; i++) {
            if (strcmp(basename_of(project_files[i]), "main.c") == 0) {
                choice = i;
                break;
            }
        }
        if (strcmp(basename_of(project_files[choice]), "main.c") != 0) {
            for (int i = 0; i < project_file_count; i++) {
                size_t name_len = strlen(project_files[i]);
                if (name_len > 2 && strcmp(project_files[i] + name_len - 2, ".c") == 0) {
                    choice = i;
                    break;
                }
            }
        }
        char path[1024];
        path_join(path, sizeof(path), project_dir, project_files[choice]);
        load_file(path);
        project_selected = choice;
    }
    focus_mode = FOCUS_EDITOR;
    snprintf(status_message, sizeof(status_message),
             "Project %s: %d files - F2 files, Ctrl+B build",
             basename_of(project_dir), project_file_count);
    return 0;
}

static void open_selected_project_file(void) {
    if (project_file_count == 0) return;
    if (modified) {
        snprintf(status_message, sizeof(status_message),
                 "Save first (Ctrl+S) before opening another file");
        return;
    }
    char path[1024];
    path_join(path, sizeof(path), project_dir, project_files[project_selected]);
    load_file(path);
    focus_mode = FOCUS_EDITOR;
}

static void clear_output(void) {
    for (int i = 0; i < output_count; i++) free(output_lines[i]);
    output_count = 0;
    output_selected = 0;
    output_scroll = 0;
    build_error_count = 0;
    next_error_index = 0;
}

static void add_output_line(const char *text) {
    if (output_count >= 2000) return;
    if (output_count >= output_capacity) {
        output_capacity = output_capacity ? output_capacity * 2 : 64;
        output_lines = xrealloc(output_lines,
                                sizeof(char *) * (size_t)output_capacity);
    }
    output_lines[output_count++] = xstrdup(text);
}

static int parse_error_line(const char *text, BuildError *error) {
    const char *s = text;
    while (*s == ' ' || *s == '\t') s++;
    for (int i = 0; s[i]; i++) {
        if (s[i] != ':' || !isdigit((unsigned char)s[i + 1])) continue;
        if (i == 0) return 0;
        char *end = NULL;
        long line = strtol(s + i + 1, &end, 10);
        if (line <= 0 || !end || *end != ':') continue;
        long col = 0;
        const char *message = end + 1;
        if (isdigit((unsigned char)message[0])) {
            char *col_end = NULL;
            col = strtol(message, &col_end, 10);
            if (!col_end || *col_end != ':' || col <= 0) continue;
            message = col_end + 1;
        }
        int valid = 1;
        for (int j = 0; j < i; j++) {
            if (s[j] == ' ' || s[j] == '\t' || s[j] == '[' || s[j] == ']' ||
                s[j] == '*' || s[j] == '\'' || s[j] == '"')
                valid = 0;
        }
        if (!valid) return 0;
        size_t file_len = (size_t)i;
        if (file_len >= sizeof(error->file)) file_len = sizeof(error->file) - 1;
        memcpy(error->file, s, file_len);
        error->file[file_len] = 0;
        error->line = (int)line;
        error->col = (int)col;
        while (*message == ' ' || *message == '\t') message++;
        snprintf(error->message, sizeof(error->message), "%s", message);
        return 1;
    }
    return 0;
}

static void parse_build_errors(void) {
    build_error_count = 0;
    next_error_index = 0;
    for (int i = 0; i < output_count; i++) {
        BuildError error;
        memset(&error, 0, sizeof(error));
        if (!parse_error_line(output_lines[i], &error)) continue;
        error.output_index = i;
        if (build_error_count >= build_error_capacity) {
            build_error_capacity = build_error_capacity ? build_error_capacity * 2 : 32;
            build_errors = xrealloc(build_errors,
                                    sizeof(BuildError) * (size_t)build_error_capacity);
        }
        build_errors[build_error_count++] = error;
    }
}

static int run_build_command(char *const argv[], const char *cwd) {
    clear_output();
    char command_line[1024] = "$";
    for (int i = 0; argv[i]; i++) {
        size_t used = strlen(command_line);
        snprintf(command_line + used, sizeof(command_line) - used, " %s", argv[i]);
    }
    add_output_line(command_line);
    snprintf(build_dir, sizeof(build_dir), "%s", cwd);
    int pipe_fds[2];
    if (pipe(pipe_fds) != 0) {
        add_output_line("zepto: cannot create pipe");
        output_exit_code = 1;
        output_visible = 1;
        parse_build_errors();
        return 1;
    }
    pid_t pid = fork();
    if (pid == 0) {
        int null_fd = open("/dev/null", O_RDONLY);
        if (null_fd >= 0) {
            dup2(null_fd, 0);
            if (null_fd > 2) close(null_fd);
        }
        dup2(pipe_fds[1], 1);
        dup2(pipe_fds[1], 2);
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        if (cwd[0] && chdir(cwd) != 0) {
            fprintf(stderr, "zepto: cannot enter %s: %s\n", cwd, strerror(errno));
            _exit(127);
        }
        execvp(argv[0], argv);
        fprintf(stderr, "zepto: cannot run %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    close(pipe_fds[1]);
    if (pid < 0) {
        close(pipe_fds[0]);
        add_output_line("zepto: fork failed");
        output_exit_code = 1;
        output_visible = 1;
        parse_build_errors();
        return 1;
    }
    char *captured = NULL;
    size_t captured_len = 0;
    size_t captured_cap = 0;
    char chunk[4096];
    ssize_t count;
    while ((count = read(pipe_fds[0], chunk, sizeof(chunk))) > 0) {
        if (captured_len >= 1024 * 1024) continue;
        if (captured_len + (size_t)count + 1 > captured_cap) {
            captured_cap = (captured_len + (size_t)count + 1) * 2;
            captured = xrealloc(captured, captured_cap);
        }
        memcpy(captured + captured_len, chunk, (size_t)count);
        captured_len += (size_t)count;
        captured[captured_len] = 0;
    }
    close(pipe_fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(status)) output_exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) output_exit_code = 128 + WTERMSIG(status);
    else output_exit_code = 1;
    if (captured) {
        char *start = captured;
        for (size_t i = 0; i <= captured_len; i++) {
            if (i == captured_len || captured[i] == '\n') {
                captured[i] = 0;
                size_t line_len = strlen(start);
                if (line_len > 0 && start[line_len - 1] == '\r')
                    start[line_len - 1] = 0;
                if (start[0] || i != captured_len) add_output_line(start);
                start = captured + i + 1;
            }
        }
        free(captured);
    }
    char summary[128];
    snprintf(summary, sizeof(summary), "zepto: build exit %d", output_exit_code);
    add_output_line(summary);
    parse_build_errors();
    output_visible = 1;
    output_selected = build_error_count > 0 ? build_errors[0].output_index
                                            : output_count - 1;
    if (output_selected < 0) output_selected = 0;
    if (project_dir[0]) refresh_project();
    snprintf(status_message, sizeof(status_message),
             "Build exit %d, %d parsed error%s - F8 next error, F6 output",
             output_exit_code, build_error_count,
             build_error_count == 1 ? "" : "s");
    return output_exit_code;
}

static int build_current(void) {
    if (modified && filename[0]) {
        if (save_file() != 0) return -1;
    }
    if (modified) {
        snprintf(status_message, sizeof(status_message),
                 "Save first (Ctrl+S) before building");
        return -1;
    }
    char dir[512];
    if (project_dir[0]) snprintf(dir, sizeof(dir), "%s", project_dir);
    else if (filename[0]) dirname_of(filename, dir, sizeof(dir));
    else snprintf(dir, sizeof(dir), ".");
    snprintf(status_message, sizeof(status_message), "Building...");
    if (interactive_mode) draw_screen();
    if (has_makefile(dir)) {
        char *argv[] = {"make", NULL};
        return run_build_command(argv, dir);
    }
    if (!filename[0]) {
        snprintf(status_message, sizeof(status_message),
                 "Nothing to build: open a file or project first");
        return -1;
    }
    char file_dir[512];
    dirname_of(filename, file_dir, sizeof(file_dir));
    char stem[512];
    snprintf(stem, sizeof(stem), "%s", basename_of(filename));
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) *dot = 0;
    else snprintf(stem + strlen(stem), sizeof(stem) - strlen(stem), ".out");
    char base[512];
    snprintf(base, sizeof(base), "%s", basename_of(filename));
    char *argv[] = {"cc", base, "-o", stem, NULL};
    return run_build_command(argv, file_dir);
}

static int jump_to_error(BuildError *error) {
    char resolved[1024];
    if (error->file[0] == '/') {
        snprintf(resolved, sizeof(resolved), "%s", error->file);
    } else {
        char candidate[1024];
        int found = 0;
        if (project_dir[0]) {
            path_join(candidate, sizeof(candidate), project_dir, error->file);
            if (file_exists(candidate)) {
                snprintf(resolved, sizeof(resolved), "%s", candidate);
                found = 1;
            }
        }
        if (!found && build_dir[0]) {
            path_join(candidate, sizeof(candidate), build_dir, error->file);
            if (file_exists(candidate)) {
                snprintf(resolved, sizeof(resolved), "%s", candidate);
                found = 1;
            }
        }
        if (!found) snprintf(resolved, sizeof(resolved), "%s", error->file);
    }
    if (strcmp(resolved, filename) != 0) {
        if (modified) {
            snprintf(status_message, sizeof(status_message),
                     "Save first (Ctrl+S) before jumping to another file");
            return 0;
        }
        load_file(resolved);
        select_project_file_for_current();
    }
    cursor_row = error->line - 1;
    cursor_col = error->col > 0 ? error->col - 1 : 0;
    clamp_cursor();
    focus_mode = FOCUS_EDITOR;
    output_selected = error->output_index;
    snprintf(status_message, sizeof(status_message), "%s:%d:%d: %s",
             error->file, error->line, error->col, error->message);
    return 1;
}

static void jump_next_error(void) {
    if (build_error_count == 0) {
        snprintf(status_message, sizeof(status_message),
                 "No parsed build errors - Ctrl+B builds");
        return;
    }
    BuildError *error = &build_errors[next_error_index % build_error_count];
    next_error_index++;
    jump_to_error(error);
}

static BuildError *error_for_output_line(int index) {
    for (int i = 0; i < build_error_count; i++) {
        if (build_errors[i].output_index == index) return &build_errors[i];
    }
    return NULL;
}

static void clamp_cursor(void) {
    if (cursor_row < 0) cursor_row = 0;
    if (cursor_row >= line_count) cursor_row = line_count - 1;
    int len = (int)strlen(lines[cursor_row]);
    if (cursor_col > len) cursor_col = len;
    if (cursor_col < 0) cursor_col = 0;
}

static void insert_text_at_cursor(const char *text) {
    char *line = lines[cursor_row];
    int len = (int)strlen(line);
    int add = (int)strlen(text);
    char *next = xmalloc((size_t)(len + add + 1));
    memcpy(next, line, (size_t)cursor_col);
    memcpy(next + cursor_col, text, (size_t)add);
    memcpy(next + cursor_col + add, line + cursor_col,
           (size_t)(len - cursor_col + 1));
    free(line);
    lines[cursor_row] = next;
    cursor_col += add;
    modified = 1;
}

static void insert_char(char c) {
    char text[2];
    text[0] = c;
    text[1] = 0;
    push_undo(1);
    insert_text_at_cursor(text);
    last_was_insert = 1;
}

static void insert_tab(void) {
    int visual = 0;
    for (int i = 0; i < cursor_col; i++) {
        if (lines[cursor_row][i] == '\t')
            visual += tab_width - (visual % tab_width);
        else
            visual++;
    }
    int spaces = tab_width - (visual % tab_width);
    char text[20];
    memset(text, ' ', (size_t)spaces);
    text[spaces] = 0;
    push_undo(0);
    insert_text_at_cursor(text);
    last_was_insert = 0;
}

static void insert_newline(void) {
    push_undo(0);
    char *line = lines[cursor_row];
    char *tail = xstrdup(line + cursor_col);
    int indent = 0;
    while (line[indent] == ' ' || line[indent] == '\t') indent++;
    if (indent > cursor_col) indent = cursor_col;
    char *prefix = xstrndup(line, (size_t)indent);
    line[cursor_col] = 0;
    char *joined = xmalloc(strlen(prefix) + strlen(tail) + 1);
    strcpy(joined, prefix);
    strcat(joined, tail);
    insert_line_at(cursor_row + 1, joined);
    free(prefix);
    free(tail);
    free(joined);
    cursor_row++;
    cursor_col = indent;
    modified = 1;
    last_was_insert = 0;
}

static void join_with_previous(void) {
    int previous_len = (int)strlen(lines[cursor_row - 1]);
    char *joined = xmalloc((size_t)previous_len + strlen(lines[cursor_row]) + 1);
    strcpy(joined, lines[cursor_row - 1]);
    strcat(joined, lines[cursor_row]);
    free(lines[cursor_row - 1]);
    lines[cursor_row - 1] = joined;
    delete_line_at(cursor_row);
    cursor_row--;
    cursor_col = previous_len;
    modified = 1;
}

static void backspace(void) {
    if (cursor_col > 0) {
        push_undo(0);
        char *line = lines[cursor_row];
        memmove(line + cursor_col - 1, line + cursor_col,
                strlen(line + cursor_col) + 1);
        cursor_col--;
        modified = 1;
    } else if (cursor_row > 0) {
        push_undo(0);
        join_with_previous();
    }
    last_was_insert = 0;
}

static void delete_char(void) {
    char *line = lines[cursor_row];
    int len = (int)strlen(line);
    if (cursor_col < len) {
        push_undo(0);
        memmove(line + cursor_col, line + cursor_col + 1,
                (size_t)(len - cursor_col));
        modified = 1;
    } else if (cursor_row + 1 < line_count) {
        push_undo(0);
        cursor_row++;
        join_with_previous();
    }
    last_was_insert = 0;
}

static void delete_line_key(void) {
    push_undo(0);
    if (line_count == 1) {
        free(lines[0]);
        lines[0] = xstrdup("");
    } else {
        delete_line_at(cursor_row);
    }
    clamp_cursor();
    modified = 1;
    last_was_insert = 0;
    snprintf(status_message, sizeof(status_message), "Line deleted");
}

static int query_case_sensitive(const char *query) {
    for (int i = 0; query[i]; i++) {
        if (isupper((unsigned char)query[i])) return 1;
    }
    return 0;
}

static int match_at(const char *text, const char *query, int sensitive) {
    size_t len = strlen(query);
    if (strlen(text) < len) return 0;
    if (sensitive) return strncmp(text, query, len) == 0;
    return strncasecmp(text, query, len) == 0;
}

static int find_next(const char *query, int start_row, int start_col,
                     int *found_row, int *found_col) {
    if (!query[0]) return 0;
    int sensitive = query_case_sensitive(query);
    for (int pass = 0; pass < 2; pass++) {
        int row_begin = pass == 0 ? start_row : 0;
        int row_end = pass == 0 ? line_count : start_row + 1;
        for (int row = row_begin; row < row_end; row++) {
            int len = (int)strlen(lines[row]);
            int col_begin = 0;
            if (pass == 0 && row == start_row) col_begin = start_col;
            int col_end = len;
            if (pass == 1 && row == start_row) col_end = start_col;
            for (int col = col_begin; col <= col_end && col <= len; col++) {
                if (match_at(lines[row] + col, query, sensitive)) {
                    *found_row = row;
                    *found_col = col;
                    return 1;
                }
            }
        }
    }
    return 0;
}

static void search_from_cursor(int advance) {
    int start_col = cursor_col + (advance ? 1 : 0);
    int row = cursor_row;
    int col = 0;
    if (find_next(find_query, row, start_col, &row, &col)) {
        cursor_row = row;
        cursor_col = col;
        snprintf(status_message, sizeof(status_message),
                 "Found at line %d, column %d", row + 1, col + 1);
    } else {
        snprintf(status_message, sizeof(status_message),
                 "Not found: %s", find_query);
    }
}

static void replace_all(void) {
    if (!find_query[0]) {
        snprintf(status_message, sizeof(status_message), "Nothing to replace");
        return;
    }
    int sensitive = query_case_sensitive(find_query);
    size_t query_len = strlen(find_query);
    size_t replacement_len = strlen(replace_query);
    int total = 0;
    int first_row = -1;
    int first_col = 0;
    push_undo(0);
    for (int row = 0; row < line_count; row++) {
        char *line = lines[row];
        int len = (int)strlen(line);
        int count = 0;
        for (int col = 0; col + (int)query_len <= len;) {
            if (match_at(line + col, find_query, sensitive)) {
                count++;
                col += (int)query_len;
            } else {
                col++;
            }
        }
        if (count == 0) continue;
        if (first_row < 0) {
            first_row = row;
            for (int col = 0; col + (int)query_len <= len; col++) {
                if (match_at(line + col, find_query, sensitive)) {
                    first_col = col;
                    break;
                }
            }
        }
        size_t new_len = (size_t)len + (size_t)count * replacement_len -
                         (size_t)count * query_len;
        char *next = xmalloc(new_len + 1);
        size_t out = 0;
        for (int col = 0; col < len;) {
            if (col + (int)query_len <= len &&
                match_at(line + col, find_query, sensitive)) {
                memcpy(next + out, replace_query, replacement_len);
                out += replacement_len;
                col += (int)query_len;
            } else {
                next[out++] = line[col++];
            }
        }
        next[out] = 0;
        free(line);
        lines[row] = next;
        total += count;
    }
    if (total == 0) {
        undo_count--;
        free(undo_stack[undo_count].text);
        undo_stack[undo_count].text = NULL;
        snprintf(status_message, sizeof(status_message),
                 "Not found: %s", find_query);
        return;
    }
    modified = 1;
    cursor_row = first_row;
    cursor_col = first_col;
    clamp_cursor();
    snprintf(status_message, sizeof(status_message),
             "Replaced %d occurrence%s", total, total == 1 ? "" : "s");
    last_was_insert = 0;
}

static int word_in_list(char **list, int count, const char *word, int len,
                        int insensitive) {
    for (int i = 0; i < count; i++) {
        if ((int)strlen(list[i]) != len) continue;
        if (insensitive) {
            if (strncasecmp(list[i], word, (size_t)len) == 0) return 1;
        } else if (strncmp(list[i], word, (size_t)len) == 0) {
            return 1;
        }
    }
    return 0;
}

static int starts_with(const char *text, const char *prefix) {
    size_t len = strlen(prefix);
    return len > 0 && strncmp(text, prefix, len) == 0;
}

static int is_ident_start(Lang *lang, unsigned char c) {
    if (isalpha(c) || c == '_') return 1;
    return c && strchr(lang->ident_extra, c) != NULL;
}

static int is_ident_char(Lang *lang, unsigned char c) {
    if (isalnum(c) || c == '_') return 1;
    return c && strchr(lang->ident_extra, c) != NULL;
}

static void paint(const char **colors, int from, int to, const char *color) {
    if (!colors) return;
    for (int i = from; i < to; i++) colors[i] = color;
}

static int tokenize_line(int row, int block_in, const char **colors) {
    Lang *lang = current_lang;
    const char *text = lines[row];
    int len = (int)strlen(text);
    if (colors) {
        for (int i = 0; i < len; i++) colors[i] = NULL;
    }
    if (!lang) return -1;
    int i = 0;
    int block = block_in;
    if (block >= 0) {
        const char *end = strstr(text, lang->block_end[block]);
        if (!end) {
            paint(colors, 0, len, lang->color_comment);
            return block;
        }
        int stop = (int)(end - text) + (int)strlen(lang->block_end[block]);
        paint(colors, 0, stop, lang->color_comment);
        i = stop;
        block = -1;
    }
    int first_nonspace = 0;
    while (text[first_nonspace] == ' ' || text[first_nonspace] == '\t')
        first_nonspace++;
    if (lang->preprocessor[0] && text[first_nonspace] &&
        strchr(lang->preprocessor, text[first_nonspace]) != NULL &&
        (text[first_nonspace] == '#' ||
         isalpha((unsigned char)text[first_nonspace + 1]))) {
        paint(colors, first_nonspace, len, lang->color_preprocessor);
        return -1;
    }
    while (i < len) {
        unsigned char c = (unsigned char)text[i];
        if (c == ' ' || c == '\t') {
            i++;
            continue;
        }
        int matched = 0;
        for (int j = 0; j < lang->line_comment_count; j++) {
            if (starts_with(text + i, lang->line_comment[j])) {
                int marker_len = (int)strlen(lang->line_comment[j]);
                if (strcmp(lang->name, "Lua") == 0 && text[i + marker_len] == '[' &&
                    text[i + marker_len + 1] == '[') {
                    break;
                }
                paint(colors, i, len, lang->color_comment);
                return -1;
            }
        }
        for (int j = 0; j < lang->block_count; j++) {
            if (starts_with(text + i, lang->block_start[j])) {
                int start_len = (int)strlen(lang->block_start[j]);
                const char *end = strstr(text + i + start_len, lang->block_end[j]);
                if (!end) {
                    paint(colors, i, len, lang->color_comment);
                    return j;
                }
                int stop = (int)(end - text) + (int)strlen(lang->block_end[j]);
                paint(colors, i, stop, lang->color_comment);
                i = stop;
                matched = 1;
                break;
            }
        }
        if (matched) continue;
        if (lang->strings[0] && strchr(lang->strings, c) != NULL) {
            int start = i;
            i++;
            while (i < len) {
                if (strcmp(lang->string_escape, "backslash") == 0 &&
                    text[i] == '\\' && i + 1 < len) {
                    i += 2;
                    continue;
                }
                if (text[i] == c) {
                    if (strcmp(lang->string_escape, "double") == 0 &&
                        text[i + 1] == c) {
                        i += 2;
                        continue;
                    }
                    i++;
                    break;
                }
                i++;
            }
            paint(colors, start, i, lang->color_string);
            continue;
        }
        if (lang->prefix_chars[0] && strchr(lang->prefix_chars, c) != NULL &&
            (isalnum((unsigned char)text[i + 1]) || text[i + 1] == '_' ||
             text[i + 1] == '-')) {
            int start = i;
            i++;
            if (text[i] == '-') i++;
            while (i < len && is_ident_char(lang, (unsigned char)text[i])) i++;
            paint(colors, start, i, lang->color_register);
            continue;
        }
        if (isdigit(c) || (c == '.' && isdigit((unsigned char)text[i + 1]))) {
            int start = i;
            while (i < len && (isalnum((unsigned char)text[i]) ||
                               text[i] == '.' || text[i] == '_'))
                i++;
            paint(colors, start, i, lang->color_number);
            continue;
        }
        if (is_ident_start(lang, c) && c != '.') {
            int start = i;
            while (i < len && is_ident_char(lang, (unsigned char)text[i])) i++;
            int word_len = i - start;
            const char *color = NULL;
            if (word_in_list(lang->constants, lang->constant_count, text + start,
                             word_len, lang->case_insensitive)) {
                color = lang->color_constant;
            } else if (word_in_list(lang->keywords, lang->keyword_count,
                                    text + start, word_len,
                                    lang->case_insensitive)) {
                if (lang->case_insensitive &&
                    strncasecmp(text + start, "rem", 3) == 0 && word_len == 3 &&
                    (start == first_nonspace)) {
                    paint(colors, start, len, lang->color_comment);
                    return -1;
                }
                color = lang->color_keyword;
            } else if (word_in_list(lang->types, lang->type_count, text + start,
                                    word_len, lang->case_insensitive)) {
                color = lang->color_type;
            } else if (lang->label_suffix && text[i] == ':') {
                paint(colors, start, i + 1, lang->color_label);
                i++;
                continue;
            } else {
                int j = i;
                while (text[j] == ' ') j++;
                if (text[j] == '(') color = lang->color_function;
            }
            if (color) paint(colors, start, i, color);
            continue;
        }
        i++;
    }
    return block;
}

static int visual_col_of(int row, int col) {
    int visual = 0;
    const char *text = lines[row];
    for (int i = 0; i < col && text[i]; i++) {
        if (text[i] == '\t')
            visual += tab_width - (visual % tab_width);
        else
            visual++;
    }
    return visual;
}

static void terminal_size(int *rows, int *cols) {
    *rows = 24;
    *cols = 80;
    const char *env_rows = getenv("ZEPTO_ROWS");
    const char *env_cols = getenv("ZEPTO_COLS");
    if (env_rows && atoi(env_rows) > 2) *rows = atoi(env_rows);
    if (env_cols && atoi(env_cols) > 10) *cols = atoi(env_cols);
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 2 && ws.ws_col > 10) {
        *rows = ws.ws_row;
        *cols = ws.ws_col;
    }
}

static int gutter_width(void) {
    if (!show_line_numbers) return 0;
    int digits = 1;
    int value = line_count;
    while (value >= 10) {
        value /= 10;
        digits++;
    }
    if (digits < 3) digits = 3;
    return digits + 1;
}

static void out_text(const char *text) {
    fwrite(text, 1, strlen(text), stdout);
}

static void draw_help(int rows, int cols) {
    static const char *help_lines[] = {
        "zepto " ZEPTO_VERSION " - a small fullscreen text editor for JapOS",
        "",
        "Ctrl+S  save            Ctrl+Q  quit (asks if modified)",
        "Ctrl+F  find            Ctrl+R  replace all",
        "Ctrl+Z  undo            Ctrl+Y  redo",
        "Ctrl+O  open file       Ctrl+G  go to line",
        "Ctrl+P  open project    F2      project files",
        "Ctrl+B  build (or F5)   F6      build output",
        "F8      next build error (jumps to file and line)",
        "In file/output panels: arrows move, Enter opens or",
        "jumps to the error, Esc returns to the editor.",
        "Build runs make if a Makefile exists, else cc on",
        "the current file. Output and errors are captured.",
        "Ctrl+A  line start      Ctrl+E  line end",
        "Ctrl+K  delete line     Ctrl+L  redraw",
        "Arrows, Home, End, PageUp, PageDown, Delete work as expected.",
        "Ctrl+Left and Ctrl+Right jump by word. Tab inserts spaces.",
        "In a prompt: Enter confirms, Esc cancels.",
        "Find is smart-case: an all-lowercase query ignores case.",
        "",
        "Usage: zepto [file|project-dir], zepto --build [path],",
        "zepto --list <project-dir> lists project files.",
        "",
        "Configuration: /etc/zepto/zepto.cfg",
        "Syntax definitions: /etc/zepto/syntax/*.cfg",
        "Add a language by dropping a new .cfg file there; see",
        "/usr/share/zepto/README.txt for the format.",
        "",
        "Press any key to return to the editor.",
        NULL
    };
    for (int screen_row = 0; screen_row < rows - 1; screen_row++) {
        printf("\033[%d;1H\033[K", screen_row + 1);
        if (help_lines[screen_row]) {
            int len = (int)strlen(help_lines[screen_row]);
            if (len > cols - 2) len = cols - 2;
            printf("  ");
            fwrite(help_lines[screen_row], 1, (size_t)len, stdout);
        }
    }
}

static const char *prompt_label(void) {
    switch (prompt_mode) {
        case PROMPT_FIND: return "Find: ";
        case PROMPT_REPLACE_FIND: return "Replace: ";
        case PROMPT_REPLACE_WITH: return "Replace with: ";
        case PROMPT_SAVE_AS: return "Save as: ";
        case PROMPT_OPEN: return "Open file: ";
        case PROMPT_OPEN_PROJECT: return "Open project directory: ";
        case PROMPT_GOTO: return "Go to line: ";
        case PROMPT_CONFIRM_QUIT: return "Unsaved changes. Quit without saving? (y/n) ";
        default: return "";
    }
}

static void draw_status(int rows, int cols) {
    printf("\033[%d;1H\033[%sm\033[K", rows, color_status);
    char left[640];
    if (prompt_mode != PROMPT_NONE) {
        if (status_message[0] && prompt_mode == PROMPT_FIND)
            snprintf(left, sizeof(left), " %s%s   %s", prompt_label(),
                     prompt_text, status_message);
        else
            snprintf(left, sizeof(left), " %s%s", prompt_label(), prompt_text);
    } else {
        const char *display_name = strrchr(filename, '/');
        display_name = display_name ? display_name + 1 : filename;
        snprintf(left, sizeof(left), " zepto  %s%s  %s%s%s  %s",
                 filename[0] ? display_name : "[untitled]",
                 modified ? " *" : "",
                 current_lang ? current_lang->name : "Text",
                 focus_mode == FOCUS_FILES ? "  [files]" :
                 focus_mode == FOCUS_OUTPUT ? "  [output]" : "",
                 project_dir[0] ? "  " : "",
                 status_message);
        if (project_dir[0]) {
            char with_project[640];
            snprintf(with_project, sizeof(with_project), " zepto  %s%s  %s  <%s>%s  %s",
                     filename[0] ? display_name : "[untitled]",
                     modified ? " *" : "",
                     current_lang ? current_lang->name : "Text",
                     basename_of(project_dir),
                     focus_mode == FOCUS_FILES ? " [files]" :
                     focus_mode == FOCUS_OUTPUT ? " [output]" : "",
                     status_message);
            snprintf(left, sizeof(left), "%s", with_project);
        }
    }
    char right[96];
    snprintf(right, sizeof(right), "Ln %d/%d Col %d ",
             cursor_row + 1, line_count, cursor_col + 1);
    int right_len = (int)strlen(right);
    int left_len = (int)strlen(left);
    int available = cols - right_len - 1;
    if (available < 0) available = 0;
    if (left_len > available) left_len = available;
    fwrite(left, 1, (size_t)left_len, stdout);
    for (int i = left_len; i < available; i++) putchar(' ');
    if (cols >= right_len) fwrite(right, 1, (size_t)right_len, stdout);
    printf("\033[0m");
    if (prompt_mode != PROMPT_NONE && prompt_mode != PROMPT_CONFIRM_QUIT) {
        int prompt_col = 2 + (int)strlen(prompt_label()) +
                         (int)strlen(prompt_text);
        if (prompt_col > cols) prompt_col = cols;
        printf("\033[%d;%dH", rows, prompt_col);
    }
}

static void draw_sidebar(int text_rows, int width) {
    int visible = text_rows - 1;
    if (visible < 1) visible = 1;
    if (project_selected < project_scroll) project_scroll = project_selected;
    if (project_selected >= project_scroll + visible)
        project_scroll = project_selected - visible + 1;
    if (project_scroll < 0) project_scroll = 0;
    for (int screen_row = 0; screen_row < text_rows; screen_row++) {
        printf("\033[%d;1H", screen_row + 1);
        if (screen_row == 0) {
            char header[600];
            snprintf(header, sizeof(header), " Project: %s",
                     basename_of(project_dir));
            printf("\033[%sm", focus_mode == FOCUS_FILES ? "1;7" : "1");
            int len = (int)strlen(header);
            if (len > width - 1) len = width - 1;
            fwrite(header, 1, (size_t)len, stdout);
            for (int i = len; i < width - 1; i++) putchar(' ');
            printf("\033[0m|");
            continue;
        }
        int index = project_scroll + screen_row - 1;
        if (index < project_file_count) {
            const char *name = project_files[index];
            int selected = index == project_selected;
            if (selected) printf("\033[7m");
            putchar(selected ? '>' : ' ');
            int len = (int)strlen(name);
            if (len > width - 2) len = width - 2;
            fwrite(name, 1, (size_t)len, stdout);
            for (int i = len + 1; i < width - 1; i++) putchar(' ');
            if (selected) printf("\033[0m");
        } else {
            for (int i = 0; i < width - 1; i++) putchar(' ');
        }
        putchar('|');
    }
}

static void draw_output_panel(int first_row, int height, int cols) {
    int visible = height - 1;
    if (visible < 1) visible = 1;
    if (output_selected < output_scroll) output_scroll = output_selected;
    if (output_selected >= output_scroll + visible)
        output_scroll = output_selected - visible + 1;
    if (output_scroll < 0) output_scroll = 0;
    for (int i = 0; i < height; i++) {
        printf("\033[%d;1H\033[K", first_row + i + 1);
        if (i == 0) {
            char header[256];
            snprintf(header, sizeof(header),
                     " Output (exit %d, %d error%s)%s",
                     output_exit_code, build_error_count,
                     build_error_count == 1 ? "" : "s",
                     focus_mode == FOCUS_OUTPUT
                         ? " - Enter jumps to error, Esc editor"
                         : " - F6 focus, F8 next error");
            printf("\033[%sm", focus_mode == FOCUS_OUTPUT ? "1;7" : "1");
            int len = (int)strlen(header);
            if (len > cols) len = cols;
            fwrite(header, 1, (size_t)len, stdout);
            printf("\033[0m");
            continue;
        }
        int index = output_scroll + i - 1;
        if (index >= output_count) continue;
        int selected = index == output_selected;
        int is_error = error_for_output_line(index) != NULL;
        if (selected && focus_mode == FOCUS_OUTPUT) printf("\033[7m");
        else if (is_error) printf("\033[31m");
        putchar(selected ? '>' : ' ');
        const char *text = output_lines[index];
        int len = (int)strlen(text);
        if (len > cols - 1) len = cols - 1;
        for (int j = 0; j < len; j++) {
            unsigned char c = (unsigned char)text[j];
            putchar(c == '\t' || c < 32 || c == 127 ? ' ' : c);
        }
        printf("\033[0m");
    }
}

static void draw_screen(void) {
    int rows;
    int cols;
    terminal_size(&rows, &cols);
    int output_height = 0;
    if (output_visible && rows >= 12) {
        output_height = rows / 4;
        if (output_height < 4) output_height = 4;
        if (output_height > 10) output_height = 10;
    }
    int sidebar_width = 0;
    if (sidebar_visible && project_dir[0] && cols >= 56) {
        sidebar_width = cols / 4;
        if (sidebar_width < 18) sidebar_width = 18;
        if (sidebar_width > 28) sidebar_width = 28;
    }
    int text_rows = rows - 1 - output_height;
    if (text_rows < 1) text_rows = 1;
    int gutter = gutter_width();
    int text_cols = cols - sidebar_width - gutter;
    if (text_cols < 1) text_cols = 1;
    if (cursor_row < row_offset) row_offset = cursor_row;
    if (cursor_row >= row_offset + text_rows)
        row_offset = cursor_row - text_rows + 1;
    if (row_offset < 0) row_offset = 0;
    int cursor_visual = visual_col_of(cursor_row, cursor_col);
    if (cursor_visual < col_offset) col_offset = cursor_visual;
    if (cursor_visual >= col_offset + text_cols)
        col_offset = cursor_visual - text_cols + 1;
    if (col_offset < 0) col_offset = 0;
    out_text("\033[H");
    if (show_help) {
        draw_help(rows, cols);
        draw_status(rows, cols);
        fflush(stdout);
        return;
    }
    int block = -1;
    for (int row = 0; row < row_offset && row < line_count; row++)
        block = tokenize_line(row, block, NULL);
    if (sidebar_width > 0) draw_sidebar(text_rows, sidebar_width);
    for (int screen_row = 0; screen_row < text_rows; screen_row++) {
        int row = row_offset + screen_row;
        printf("\033[%d;%dH\033[K", screen_row + 1, sidebar_width + 1);
        if (row >= line_count) {
            if (gutter > 0) printf("\033[%sm%*s\033[0m", color_line_number,
                                   gutter - 1, "~");
            else printf("\033[%sm~\033[0m", color_line_number);
            continue;
        }
        if (gutter > 0) {
            printf("\033[%sm%*d \033[0m",
                   row == cursor_row ? color_current_line_number
                                     : color_line_number,
                   gutter - 1, row + 1);
        }
        const char *text = lines[row];
        int len = (int)strlen(text);
        const char **colors = NULL;
        if (current_lang && len > 0) {
            colors = xmalloc(sizeof(char *) * (size_t)len);
        }
        block = tokenize_line(row, block, colors);
        int visual = 0;
        const char *active_color = NULL;
        int emitted = 0;
        for (int i = 0; i < len && emitted < text_cols; i++) {
            unsigned char c = (unsigned char)text[i];
            int width = 1;
            if (c == '\t') width = tab_width - (visual % tab_width);
            for (int step = 0; step < width && emitted < text_cols; step++) {
                if (visual + step < col_offset) continue;
                const char *color = colors ? colors[i] : NULL;
                if (color != active_color) {
                    if (color) printf("\033[%sm", color);
                    else out_text("\033[0m");
                    active_color = color;
                }
                if (c == '\t' || c < 32 || c == 127) putchar(' ');
                else putchar(c);
                emitted++;
            }
            visual += width;
        }
        if (active_color) out_text("\033[0m");
        free(colors);
    }
    if (output_height > 0) draw_output_panel(text_rows, output_height, cols);
    draw_status(rows, cols);
    if (prompt_mode == PROMPT_NONE || prompt_mode == PROMPT_CONFIRM_QUIT) {
        if (focus_mode == FOCUS_FILES && sidebar_width > 0) {
            printf("\033[%d;2H", project_selected - project_scroll + 2);
        } else if (focus_mode == FOCUS_OUTPUT && output_height > 0) {
            printf("\033[%d;2H",
                   text_rows + output_selected - output_scroll + 2);
        } else {
            printf("\033[%d;%dH", cursor_row - row_offset + 1,
                   sidebar_width + gutter + cursor_visual - col_offset + 1);
        }
    }
    fflush(stdout);
}

static void restore_terminal(void) {
    if (terminal_restored) return;
    terminal_restored = 1;
    if (have_termios) tcsetattr(0, TCSANOW, &original_termios);
    const char *reset = "\033[0m\033[2J\033[H";
    ssize_t ignored = write(1, reset, strlen(reset));
    (void)ignored;
}

static void signal_handler(int sig) {
    restore_terminal();
    _exit(128 + sig);
}

static void enter_raw_mode(void) {
    have_termios = tcgetattr(0, &original_termios) == 0;
    terminal_restored = 0;
    atexit(restore_terminal);
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGHUP, signal_handler);
    if (have_termios) {
        struct termios raw = original_termios;
        raw.c_lflag &= ~(ICANON | ECHO | ISIG);
#ifdef IEXTEN
        raw.c_lflag &= ~IEXTEN;
#endif
#ifdef IXON
        raw.c_iflag &= ~IXON;
#endif
#ifdef ICRNL
        raw.c_iflag &= ~ICRNL;
#endif
#ifdef VMIN
        raw.c_cc[VMIN] = 1;
#endif
#ifdef VTIME
        raw.c_cc[VTIME] = 0;
#endif
        tcsetattr(0, TCSANOW, &raw);
    }
    out_text("\033[2J\033[H");
    fflush(stdout);
}

static int read_byte_timeout(int timeout_ms) {
    struct pollfd pfd;
    pfd.fd = 0;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int ready = poll(&pfd, 1, timeout_ms);
    if (ready <= 0) return -1;
    unsigned char c;
    ssize_t count = read(0, &c, 1);
    if (count <= 0) return -2;
    return c;
}

static int read_key(void) {
    unsigned char c;
    ssize_t count = read(0, &c, 1);
    if (count <= 0) return KEY_EOF;
    if (c != 27) return c;
    int second = read_byte_timeout(30);
    if (second < 0) return KEY_ESC;
    if (second == 'O') {
        int third = read_byte_timeout(30);
        if (third < 0) return KEY_ESC;
        switch (third) {
            case 'A': return KEY_UP;
            case 'B': return KEY_DOWN;
            case 'C': return KEY_RIGHT;
            case 'D': return KEY_LEFT;
            case 'H': return KEY_HOME;
            case 'F': return KEY_END;
            case 'P': return KEY_F1;
            case 'Q': return KEY_F2;
            case 'R': return KEY_NONE;
            case 'S': return KEY_NONE;
            default: return KEY_NONE;
        }
    }
    if (second != '[') return KEY_ESC;
    char params[16];
    int param_len = 0;
    int final = -1;
    for (int i = 0; i < 12; i++) {
        int byte = read_byte_timeout(30);
        if (byte < 0) return KEY_ESC;
        if ((byte >= '0' && byte <= '9') || byte == ';') {
            if (param_len < 15) params[param_len++] = (char)byte;
        } else {
            final = byte;
            break;
        }
    }
    params[param_len] = 0;
    int number = atoi(params);
    int modifier = 0;
    char *semi = strchr(params, ';');
    if (semi) modifier = atoi(semi + 1);
    switch (final) {
        case 'A': return KEY_UP;
        case 'B': return KEY_DOWN;
        case 'C': return modifier == 5 ? KEY_CTRL_RIGHT : KEY_RIGHT;
        case 'D': return modifier == 5 ? KEY_CTRL_LEFT : KEY_LEFT;
        case 'H': return KEY_HOME;
        case 'F': return KEY_END;
        case 'Z': return KEY_NONE;
        case '~':
            switch (number) {
                case 1: case 7: return KEY_HOME;
                case 4: case 8: return KEY_END;
                case 3: return KEY_DELETE;
                case 5: return KEY_PAGE_UP;
                case 6: return KEY_PAGE_DOWN;
                case 11: return KEY_F1;
                case 12: return KEY_F2;
                case 15: return KEY_F5;
                case 17: return KEY_F6;
                case 19: return KEY_F8;
                default: return KEY_NONE;
            }
        default: return KEY_NONE;
    }
}

static void start_prompt(enum PromptMode mode, const char *initial) {
    prompt_mode = mode;
    strncpy(prompt_text, initial, sizeof(prompt_text) - 1);
    prompt_text[sizeof(prompt_text) - 1] = 0;
}

static void request_quit(void) {
    if (modified) {
        prompt_text[0] = 0;
        prompt_mode = PROMPT_CONFIRM_QUIT;
    } else {
        quit_requested = 1;
    }
}

static void prompt_confirm(void) {
    enum PromptMode mode = prompt_mode;
    char value[256];
    strncpy(value, prompt_text, sizeof(value) - 1);
    value[sizeof(value) - 1] = 0;
    if (mode == PROMPT_FIND) {
        strncpy(find_query, value, sizeof(find_query) - 1);
        find_query[sizeof(find_query) - 1] = 0;
        search_from_cursor(1);
        return;
    }
    prompt_mode = PROMPT_NONE;
    prompt_text[0] = 0;
    switch (mode) {
        case PROMPT_REPLACE_FIND:
            strncpy(find_query, value, sizeof(find_query) - 1);
            find_query[sizeof(find_query) - 1] = 0;
            start_prompt(PROMPT_REPLACE_WITH, replace_query);
            break;
        case PROMPT_REPLACE_WITH:
            strncpy(replace_query, value, sizeof(replace_query) - 1);
            replace_query[sizeof(replace_query) - 1] = 0;
            replace_all();
            break;
        case PROMPT_SAVE_AS:
            if (value[0]) {
                strncpy(filename, value, sizeof(filename) - 1);
                filename[sizeof(filename) - 1] = 0;
                detect_language();
                save_file();
            } else {
                snprintf(status_message, sizeof(status_message),
                         "Save cancelled: no file name");
            }
            break;
        case PROMPT_OPEN:
            if (value[0] && is_directory_path(value)) open_project(value, 1);
            else if (value[0]) {
                load_file(value);
                select_project_file_for_current();
            }
            break;
        case PROMPT_OPEN_PROJECT:
            if (value[0]) open_project(value, 1);
            break;
        case PROMPT_GOTO: {
            int target = atoi(value);
            if (target >= 1) {
                cursor_row = target - 1;
                clamp_cursor();
                snprintf(status_message, sizeof(status_message),
                         "Line %d", cursor_row + 1);
            } else {
                snprintf(status_message, sizeof(status_message),
                         "Invalid line number");
            }
            break;
        }
        default:
            break;
    }
}

static void prompt_cancel(void) {
    if (prompt_mode == PROMPT_FIND) {
        cursor_row = find_saved_row;
        cursor_col = find_saved_col;
        clamp_cursor();
        snprintf(status_message, sizeof(status_message), "Find cancelled");
    } else {
        snprintf(status_message, sizeof(status_message), "Cancelled");
    }
    prompt_mode = PROMPT_NONE;
    prompt_text[0] = 0;
}

static void handle_prompt_key(int key) {
    if (prompt_mode == PROMPT_CONFIRM_QUIT) {
        if (key == 'y' || key == 'Y' || key == 17 || key == 3) {
            quit_requested = 1;
            prompt_mode = PROMPT_NONE;
        } else if (key == 'n' || key == 'N' || key == KEY_ESC) {
            prompt_mode = PROMPT_NONE;
            snprintf(status_message, sizeof(status_message), "Quit cancelled");
        }
        return;
    }
    if (key == KEY_ESC) {
        prompt_cancel();
    } else if (key == '\r' || key == '\n') {
        prompt_confirm();
    } else if (key == 127 || key == 8) {
        size_t len = strlen(prompt_text);
        if (len > 0) prompt_text[len - 1] = 0;
    } else if (key == 21) {
        prompt_text[0] = 0;
    } else if (key >= 32 && key < 127) {
        size_t len = strlen(prompt_text);
        if (len + 1 < sizeof(prompt_text)) {
            prompt_text[len] = (char)key;
            prompt_text[len + 1] = 0;
        }
    }
}

static void move_word_left(void) {
    if (cursor_col == 0) {
        if (cursor_row > 0) {
            cursor_row--;
            cursor_col = (int)strlen(lines[cursor_row]);
        }
        return;
    }
    const char *text = lines[cursor_row];
    int col = cursor_col;
    while (col > 0 && !(isalnum((unsigned char)text[col - 1]) ||
                        text[col - 1] == '_'))
        col--;
    while (col > 0 && (isalnum((unsigned char)text[col - 1]) ||
                       text[col - 1] == '_'))
        col--;
    cursor_col = col;
}

static void move_word_right(void) {
    const char *text = lines[cursor_row];
    int len = (int)strlen(text);
    if (cursor_col >= len) {
        if (cursor_row + 1 < line_count) {
            cursor_row++;
            cursor_col = 0;
        }
        return;
    }
    int col = cursor_col;
    while (col < len && !(isalnum((unsigned char)text[col]) || text[col] == '_'))
        col++;
    while (col < len && (isalnum((unsigned char)text[col]) || text[col] == '_'))
        col++;
    cursor_col = col;
}

static void smart_home(void) {
    const char *text = lines[cursor_row];
    int indent = 0;
    while (text[indent] == ' ' || text[indent] == '\t') indent++;
    cursor_col = cursor_col == indent ? 0 : indent;
}


static int handle_panel_key(int key) {
    int rows;
    int cols;
    terminal_size(&rows, &cols);
    int page = rows / 2;
    if (page < 1) page = 1;
    if (key == KEY_EOF) {
        quit_requested = 1;
        return 1;
    }
    if (key == 17 || key == 3) {
        request_quit();
        return 1;
    }
    if (key == 2 || key == KEY_F5) {
        build_current();
        return 1;
    }
    if (key == KEY_F8) {
        jump_next_error();
        return 1;
    }
    if (key == 31 || key == KEY_F1) {
        show_help = 1;
        return 1;
    }
    if (focus_mode == FOCUS_FILES) {
        switch (key) {
            case KEY_ESC:
            case KEY_F2:
                focus_mode = FOCUS_EDITOR;
                break;
            case KEY_F6:
                if (output_count > 0) {
                    output_visible = 1;
                    focus_mode = FOCUS_OUTPUT;
                }
                break;
            case KEY_UP:
                if (project_selected > 0) project_selected--;
                break;
            case KEY_DOWN:
                if (project_selected + 1 < project_file_count) project_selected++;
                break;
            case KEY_PAGE_UP:
                project_selected -= page;
                if (project_selected < 0) project_selected = 0;
                break;
            case KEY_PAGE_DOWN:
                project_selected += page;
                if (project_selected >= project_file_count)
                    project_selected = project_file_count > 0
                                           ? project_file_count - 1 : 0;
                break;
            case KEY_HOME:
                project_selected = 0;
                break;
            case KEY_END:
                project_selected = project_file_count > 0
                                       ? project_file_count - 1 : 0;
                break;
            case '\r':
            case '\n':
                open_selected_project_file();
                break;
            default:
                break;
        }
        return 1;
    }
    if (focus_mode == FOCUS_OUTPUT) {
        switch (key) {
            case KEY_ESC:
            case KEY_F6:
                focus_mode = FOCUS_EDITOR;
                break;
            case KEY_F2:
                if (project_dir[0]) {
                    sidebar_visible = 1;
                    focus_mode = FOCUS_FILES;
                }
                break;
            case KEY_UP:
                if (output_selected > 0) output_selected--;
                break;
            case KEY_DOWN:
                if (output_selected + 1 < output_count) output_selected++;
                break;
            case KEY_PAGE_UP:
                output_selected -= page;
                if (output_selected < 0) output_selected = 0;
                break;
            case KEY_PAGE_DOWN:
                output_selected += page;
                if (output_selected >= output_count)
                    output_selected = output_count > 0 ? output_count - 1 : 0;
                break;
            case KEY_HOME:
                output_selected = 0;
                break;
            case KEY_END:
                output_selected = output_count > 0 ? output_count - 1 : 0;
                break;
            case '\r':
            case '\n': {
                BuildError *error = error_for_output_line(output_selected);
                if (error) jump_to_error(error);
                else snprintf(status_message, sizeof(status_message),
                              "That output line has no file:line location");
                break;
            }
            default:
                break;
        }
        return 1;
    }
    return 0;
}

static void handle_key(int key) {
    int rows;
    int cols;
    terminal_size(&rows, &cols);
    int page = rows - 2;
    if (page < 1) page = 1;
    switch (key) {
        case KEY_EOF:
            quit_requested = 1;
            break;
        case 17:
        case 3:
            request_quit();
            break;
        case 19:
            if (!filename[0]) start_prompt(PROMPT_SAVE_AS, "");
            else save_file();
            break;
        case 6:
            status_message[0] = 0;
            find_saved_row = cursor_row;
            find_saved_col = cursor_col;
            start_prompt(PROMPT_FIND, find_query);
            break;
        case 18:
            start_prompt(PROMPT_REPLACE_FIND, find_query);
            break;
        case 26:
            do_undo();
            break;
        case 25:
            do_redo();
            break;
        case 15:
            if (modified) {
                snprintf(status_message, sizeof(status_message),
                         "Save first (Ctrl+S) before opening another file");
            } else {
                start_prompt(PROMPT_OPEN, "");
            }
            break;
        case 7:
            start_prompt(PROMPT_GOTO, "");
            break;
        case 2:
        case KEY_F5:
            build_current();
            break;
        case 16:
            if (modified) {
                snprintf(status_message, sizeof(status_message),
                         "Save first (Ctrl+S) before opening a project");
            } else {
                start_prompt(PROMPT_OPEN_PROJECT, project_dir);
            }
            break;
        case KEY_F2:
            if (project_dir[0] && cols < 56) {
                snprintf(status_message, sizeof(status_message),
                         "Terminal too narrow for the file list");
            } else if (project_dir[0]) {
                sidebar_visible = 1;
                refresh_project();
                focus_mode = FOCUS_FILES;
                snprintf(status_message, sizeof(status_message),
                         "Project files - Enter opens, Esc editor");
            } else if (modified) {
                snprintf(status_message, sizeof(status_message),
                         "Save first (Ctrl+S) before opening a project");
            } else {
                start_prompt(PROMPT_OPEN_PROJECT, "");
            }
            break;
        case KEY_F6:
            if (output_count > 0) {
                output_visible = 1;
                focus_mode = FOCUS_OUTPUT;
                snprintf(status_message, sizeof(status_message),
                         "Build output - Enter jumps to error, Esc editor");
            } else {
                snprintf(status_message, sizeof(status_message),
                         "No build output yet - Ctrl+B builds");
            }
            break;
        case KEY_F8:
            jump_next_error();
            break;
        case 1:
            smart_home();
            break;
        case 5:
            cursor_col = (int)strlen(lines[cursor_row]);
            break;
        case 11:
            delete_line_key();
            break;
        case 12:
            out_text("\033[2J");
            break;
        case 31:
        case KEY_F1:
            show_help = 1;
            break;
        case KEY_UP:
            if (cursor_row > 0) cursor_row--;
            clamp_cursor();
            break;
        case KEY_DOWN:
            if (cursor_row + 1 < line_count) cursor_row++;
            clamp_cursor();
            break;
        case KEY_LEFT:
            if (cursor_col > 0) cursor_col--;
            else if (cursor_row > 0) {
                cursor_row--;
                cursor_col = (int)strlen(lines[cursor_row]);
            }
            break;
        case KEY_RIGHT:
            if (cursor_col < (int)strlen(lines[cursor_row])) cursor_col++;
            else if (cursor_row + 1 < line_count) {
                cursor_row++;
                cursor_col = 0;
            }
            break;
        case KEY_CTRL_LEFT:
            move_word_left();
            break;
        case KEY_CTRL_RIGHT:
            move_word_right();
            break;
        case KEY_HOME:
            smart_home();
            break;
        case KEY_END:
            cursor_col = (int)strlen(lines[cursor_row]);
            break;
        case KEY_PAGE_UP:
            cursor_row -= page;
            clamp_cursor();
            break;
        case KEY_PAGE_DOWN:
            cursor_row += page;
            clamp_cursor();
            break;
        case KEY_DELETE:
            delete_char();
            break;
        case '\r':
        case '\n':
            insert_newline();
            break;
        case 127:
        case 8:
            backspace();
            break;
        case '\t':
            insert_tab();
            break;
        default:
            if ((key >= 32 && key < 127) || key >= 128)
                insert_char((char)key);
            break;
    }
    if (key != 26 && key != 25 && !(key >= 32 && key < 127) && key < 128)
        last_was_insert = 0;
}

static void print_usage(FILE *out) {
    fprintf(out,
        "zepto %s - a small fullscreen text editor and light IDE for JapOS\n"
        "usage: zepto [file|project-dir]\n"
        "       zepto --build [file|project-dir]\n"
        "       zepto --list <project-dir>\n"
        "       zepto --help\n"
        "       zepto --version\n"
        "\n"
        "Keys: Ctrl+S save, Ctrl+Q quit, Ctrl+F find, Ctrl+R replace all,\n"
        "Ctrl+Z undo, Ctrl+Y redo, Ctrl+O open, Ctrl+G go to line,\n"
        "Ctrl+A line start, Ctrl+E line end, Ctrl+K delete line,\n"
        "Ctrl+P open project, F2 project files, Ctrl+B or F5 build,\n"
        "F6 build output, F8 next build error, F1 or Ctrl+/ help,\n"
        "arrows/Home/End/PageUp/PageDown/Delete. In the file and\n"
        "output panels Enter opens a file or jumps to the error\n"
        "location and Esc returns to the editor. Build runs make\n"
        "when a Makefile exists, otherwise cc on the current file.\n"
        "--build and --list are non-interactive modes for scripts.\n"
        "\n"
        "Configuration: /etc/zepto/zepto.cfg\n"
        "Syntax definitions: /etc/zepto/syntax/*.cfg\n"
        "ZEPTO_CONFIG_DIR overrides the configuration directory.\n",
        ZEPTO_VERSION);
}

static int run_list_mode(const char *dir) {
    if (open_project(dir, 0) != 0) {
        fprintf(stderr, "zepto: %s\n", status_message);
        return 1;
    }
    for (int i = 0; i < project_file_count; i++)
        printf("%s\n", project_files[i]);
    return 0;
}

static int run_build_mode(const char *path) {
    if (path && is_directory_path(path)) {
        if (open_project(path, 0) != 0) {
            fprintf(stderr, "zepto: %s\n", status_message);
            return 1;
        }
        if (!has_makefile(project_dir)) {
            for (int i = 0; i < project_file_count; i++) {
                size_t len = strlen(project_files[i]);
                if (len > 2 && strcmp(project_files[i] + len - 2, ".c") == 0) {
                    char full[1024];
                    path_join(full, sizeof(full), project_dir, project_files[i]);
                    snprintf(filename, sizeof(filename), "%s", full);
                    break;
                }
            }
        }
    } else if (path) {
        snprintf(filename, sizeof(filename), "%s", path);
        char dir[512];
        dirname_of(path, dir, sizeof(dir));
        if (has_makefile(dir)) {
            snprintf(project_dir, sizeof(project_dir), "%s", dir);
            refresh_project();
        }
    } else {
        char cwd[512];
        if (getcwd(cwd, sizeof(cwd)) && is_directory_path(cwd))
            open_project(cwd, 0);
    }
    int result = build_current();
    for (int i = 0; i < output_count; i++) printf("%s\n", output_lines[i]);
    printf("zepto: %d parsed error%s\n", build_error_count,
           build_error_count == 1 ? "" : "s");
    for (int i = 0; i < build_error_count; i++) {
        printf("zepto: error %s:%d:%d: %s\n", build_errors[i].file,
               build_errors[i].line, build_errors[i].col,
               build_errors[i].message);
    }
    if (result < 0) {
        fprintf(stderr, "zepto: %s\n", status_message);
        return 1;
    }
    return result > 125 ? 125 : result;
}

int main(int argc, char **argv) {
    if (argc > 3) {
        print_usage(stderr);
        return 1;
    }
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 ||
                      strcmp(argv[1], "-h") == 0)) {
        print_usage(stdout);
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--version") == 0 ||
                      strcmp(argv[1], "-V") == 0)) {
        printf("zepto %s\n", ZEPTO_VERSION);
        return 0;
    }
    load_config();
    load_languages();
    insert_line_at(0, "");
    if (argc >= 2 && strcmp(argv[1], "--list") == 0) {
        if (argc != 3) {
            print_usage(stderr);
            return 1;
        }
        return run_list_mode(argv[2]);
    }
    if (argc >= 2 && strcmp(argv[1], "--build") == 0) {
        return run_build_mode(argc == 3 ? argv[2] : NULL);
    }
    if (argc == 3) {
        print_usage(stderr);
        return 1;
    }
    if (argc == 2 && is_directory_path(argv[1])) {
        open_project(argv[1], 1);
    } else if (argc == 2) {
        load_file(argv[1]);
        char dir[512];
        dirname_of(argv[1], dir, sizeof(dir));
        if (has_makefile(dir)) {
            snprintf(project_dir, sizeof(project_dir), "%s", dir);
            refresh_project();
            snprintf(status_message, sizeof(status_message),
                     "Project %s - F2 files, Ctrl+B build",
                     basename_of(project_dir));
        }
    } else {
        filename[0] = 0;
        snprintf(status_message, sizeof(status_message),
                 "New buffer - Ctrl+S saves, F1 shows help");
        detect_language();
    }
    interactive_mode = 1;
    enter_raw_mode();
    while (!quit_requested) {
        draw_screen();
        int key = read_key();
        if (show_help) {
            if (key == KEY_EOF) quit_requested = 1;
            show_help = 0;
            continue;
        }
        if (prompt_mode != PROMPT_NONE) {
            if (key == KEY_EOF) {
                quit_requested = 1;
                continue;
            }
            handle_prompt_key(key);
        } else if (focus_mode != FOCUS_EDITOR) {
            handle_panel_key(key);
        } else {
            handle_key(key);
        }
    }
    restore_terminal();
    return 0;
}
