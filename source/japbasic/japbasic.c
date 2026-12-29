#define _POSIX_C_SOURCE 199309L
#include <ctype.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define JAPBASIC_VERSION "1.0.0"
#define MAX_NAME 32
#define MAX_STRING 65536
#define MAX_CONTROL_STACK 1024
#define MAX_ARRAY_ELEMENTS 1000000
#define MAX_LINE_TEXT 4096
#define PI_VALUE 3.14159265358979323846
#define LN2_VALUE 0.69314718055994530942

typedef enum {
    FLOW_NEXT,
    FLOW_JUMP,
    FLOW_END,
    FLOW_STOP,
    FLOW_BREAK,
    FLOW_ERROR
} Flow;

typedef struct {
    int is_str;
    double num;
    char *str;
} Value;

typedef struct {
    char *name;
    int is_str;
    double num;
    char *str;
} Var;

typedef struct {
    char *name;
    int is_str;
    int ndims;
    int dims[2];
    double *nums;
    char **strs;
} Array;

typedef struct {
    int number;
    int implicit;
    long seq;
    char *text;
} ProgLine;

typedef struct {
    char *text;
    int quoted;
    int line_number;
} DataItem;

typedef enum {
    FRAME_FOR,
    FRAME_WHILE,
    FRAME_GOSUB
} FrameType;

typedef struct {
    FrameType type;
    char var[MAX_NAME + 1];
    double end;
    double step;
    int line;
    const char *pos;
} Frame;

typedef struct {
    char name[MAX_NAME + 1];
    int is_str;
    int is_array;
    int ndims;
    int idx[2];
} LValue;

static ProgLine *prog;
static int nprog;
static int prog_cap;
static long prog_seq;
static Var *vars;
static int nvars;
static int vars_cap;
static Array *arrays;
static int narrays;
static int arrays_cap;
static Frame *stack_frames;
static int nframes;
static int frames_cap;
static DataItem *data_items;
static int ndata;
static int data_cap;
static int data_pos;
static int data_ready;
static int pc_line;
static const char *pc_pos;
static char *direct_buffer;
static int cont_valid;
static int cont_line;
static const char *cont_pos;
static char err_msg[512];
static int err_line;
static int print_col;
static unsigned long long rng_state;
static double rng_last;
static volatile int break_flag;
static char config_prompt[64] = "> ";
static int config_banner = 1;

static Flow exec_statement(const char **pp);
static Flow exec_branch(const char **pp);
static int parse_expr(const char **pp, Value *out);
static int parse_lvalue(const char **pp, LValue *lv);
static void clear_runtime(void);
static void collect_data(void);
static int current_line_number(void);

static void *xmalloc(size_t size) {
    void *ptr = malloc(size ? size : 1);
    if (!ptr) {
        fprintf(stderr, "Error: out of memory\n");
        exit(1);
    }
    return ptr;
}

static void *xrealloc(void *ptr, size_t size) {
    void *next = realloc(ptr, size ? size : 1);
    if (!next) {
        fprintf(stderr, "Error: out of memory\n");
        exit(1);
    }
    return next;
}

static char *dup_str(const char *s) {
    size_t len = strlen(s);
    char *copy = xmalloc(len + 1);
    memcpy(copy, s, len + 1);
    return copy;
}

static char *dup_range(const char *s, size_t len) {
    char *copy = xmalloc(len + 1);
    memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

static int current_line_number(void) {
    if (pc_line >= 0 && pc_line < nprog) return prog[pc_line].number;
    return 0;
}

static void set_error(const char *fmt, ...) {
    if (err_msg[0]) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err_msg, sizeof(err_msg), fmt, ap);
    va_end(ap);
    err_line = current_line_number();
}

static void clear_error(void) {
    err_msg[0] = '\0';
    err_line = 0;
}

static void print_error(void) {
    if (!err_msg[0]) return;
    if (err_line > 0) fprintf(stderr, "Error in line %d: %s\n", err_line, err_msg);
    else fprintf(stderr, "Error: %s\n", err_msg);
    clear_error();
}

static void on_break_signal(int signum) {
    (void)signum;
    break_flag = 1;
}

static void skip_spaces(const char **pp) {
    while (**pp == ' ' || **pp == '\t') (*pp)++;
}

static int word_equal_ci(const char *p, const char *word) {
    size_t i;
    for (i = 0; word[i]; i++) {
        if (toupper((unsigned char)p[i]) != word[i]) return 0;
    }
    return 1;
}

static int peek_word(const char *p, const char *word) {
    while (*p == ' ' || *p == '\t') p++;
    if (!word_equal_ci(p, word)) return 0;
    char next = p[strlen(word)];
    if (isalpha((unsigned char)next) || next == '_') return 0;
    return 1;
}

static int consume_word(const char **pp, const char *word) {
    skip_spaces(pp);
    if (!peek_word(*pp, word)) return 0;
    *pp += strlen(word);
    return 1;
}

static int peek_word_strict(const char *p, const char *word) {
    if (!word_equal_ci(p, word)) return 0;
    char next = p[strlen(word)];
    if (isalnum((unsigned char)next) || next == '_' || next == '$') return 0;
    return 1;
}

static int at_line_end(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return *p == '\0' || *p == ':';
}

static const char *find_line_end(const char *p) {
    while (*p) p++;
    return p;
}

static double d_abs(double x) {
    return x < 0 ? -x : x;
}

static double d_trunc(double x) {
    if (x != x) return x;
    if (x >= 9007199254740992.0 || x <= -9007199254740992.0) return x;
    long long whole = (long long)x;
    return (double)whole;
}

static double d_floor(double x) {
    double whole = d_trunc(x);
    if (x < 0 && whole != x) whole -= 1;
    return whole;
}

static int d_is_integer(double x) {
    return x == d_trunc(x) && d_abs(x) < 9007199254740992.0;
}

static double d_sqrt(double x) {
    if (x == 0) return 0;
    double y = x;
    double factor = 1;
    while (y > 4) {
        y /= 4;
        factor *= 2;
    }
    while (y < 1) {
        y *= 4;
        factor /= 2;
    }
    double guess = (y + 1) / 2;
    for (int i = 0; i < 30; i++) guess = (guess + y / guess) / 2;
    return guess * factor;
}

static double d_exp(double x) {
    double kd = d_floor(x / LN2_VALUE + 0.5);
    long long k = (long long)kd;
    double r = x - kd * 0.69314718036912381649;
    r -= kd * 1.90821492927058770002e-10;
    double sum = 1;
    double term = 1;
    for (int i = 1; i <= 25; i++) {
        term *= r / i;
        sum += term;
    }
    while (k > 0) {
        sum *= 2;
        k--;
    }
    while (k < 0) {
        sum /= 2;
        k++;
    }
    return sum;
}

static double d_log(double x) {
    double m = x;
    int e = 0;
    while (m >= 1.4142135623730951) {
        m /= 2;
        e++;
    }
    while (m < 0.7071067811865476) {
        m *= 2;
        e--;
    }
    double y = (m - 1) / (m + 1);
    double y2 = y * y;
    double sum = y;
    double term = y;
    for (int i = 3; i <= 41; i += 2) {
        term *= y2;
        sum += term / i;
    }
    return e * LN2_VALUE + 2 * sum;
}

static double d_reduce_angle(double x) {
    double turns = d_floor(x / (2 * PI_VALUE) + 0.5);
    double r = x - turns * 6.28318530717958623200;
    r -= turns * 2.44929359829470635445e-16;
    return r;
}

static double d_sin(double x) {
    double r = d_reduce_angle(x);
    double sum = r;
    double term = r;
    for (int i = 3; i <= 35; i += 2) {
        term *= -r * r / ((i - 1) * i);
        sum += term;
    }
    return sum;
}

static double d_cos(double x) {
    double r = d_reduce_angle(x);
    double sum = 1;
    double term = 1;
    for (int i = 2; i <= 36; i += 2) {
        term *= -r * r / ((i - 1) * i);
        sum += term;
    }
    return sum;
}

static double d_atn_positive(double x) {
    if (x > 1) return PI_VALUE / 2 - d_atn_positive(1 / x);
    double y = x;
    for (int i = 0; i < 5; i++) y = y / (1 + d_sqrt(1 + y * y));
    double sum = y;
    double term = y;
    for (int i = 3; i <= 31; i += 2) {
        term *= -y * y;
        sum += term / i;
    }
    return sum * 32;
}

static double d_atn(double x) {
    if (x < 0) return -d_atn_positive(-x);
    return d_atn_positive(x);
}

static int d_pow(double base, double exponent, double *out) {
    if (d_is_integer(exponent) && d_abs(exponent) <= 10000) {
        long long n = (long long)exponent;
        if (base == 0 && n < 0) {
            set_error("Division by zero");
            return 0;
        }
        double result = 1;
        double factor = base;
        long long e = n < 0 ? -n : n;
        while (e > 0) {
            if (e & 1) result *= factor;
            e >>= 1;
            if (e) factor *= factor;
        }
        *out = n < 0 ? 1 / result : result;
        return 1;
    }
    if (base < 0) {
        set_error("Negative base with fractional exponent");
        return 0;
    }
    if (base == 0) {
        if (exponent < 0) {
            set_error("Division by zero");
            return 0;
        }
        *out = exponent == 0 ? 1 : 0;
        return 1;
    }
    double scaled = exponent * d_log(base);
    if (scaled > 709) {
        set_error("Numeric overflow");
        return 0;
    }
    *out = d_exp(scaled);
    return 1;
}

static void rng_seed(unsigned long long seed) {
    rng_state = seed + 0x9e3779b97f4a7c15ULL;
    if (rng_state == 0) rng_state = 0x2545f4914f6cdd1dULL;
    for (int i = 0; i < 8; i++) {
        rng_state ^= rng_state >> 12;
        rng_state ^= rng_state << 25;
        rng_state ^= rng_state >> 27;
    }
    rng_last = 0;
}

static double rng_next(void) {
    unsigned long long x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    unsigned long long result = x * 2685821657736338717ULL;
    rng_last = (double)(result >> 11) * (1.0 / 9007199254740992.0);
    return rng_last;
}

static void fmt_fixed(double value, int decimals, char *buf, size_t size) {
    double scale = 1;
    for (int i = 0; i < decimals; i++) scale *= 10;
    double rounded = value + 0.5 / scale;
    unsigned long long whole = (unsigned long long)rounded;
    double fraction = rounded - (double)whole;
    char digits[64];
    int pos = 0;
    if (whole == 0) digits[pos++] = '0';
    char reversed[32];
    int count = 0;
    while (whole > 0) {
        reversed[count++] = (char)('0' + whole % 10);
        whole /= 10;
    }
    while (count > 0) digits[pos++] = reversed[--count];
    if (decimals > 0) {
        char frac_digits[32];
        for (int i = 0; i < decimals; i++) {
            fraction *= 10;
            int digit = (int)fraction;
            if (digit > 9) digit = 9;
            if (digit < 0) digit = 0;
            frac_digits[i] = (char)('0' + digit);
            fraction -= digit;
        }
        int last = decimals - 1;
        while (last >= 0 && frac_digits[last] == '0') last--;
        if (last >= 0) {
            digits[pos++] = '.';
            for (int i = 0; i <= last; i++) digits[pos++] = frac_digits[i];
        }
    }
    digits[pos] = '\0';
    snprintf(buf, size, "%s", digits);
}

static void fmt_num(double value, char *buf, size_t size) {
    if (value != value) {
        snprintf(buf, size, "NaN");
        return;
    }
    if (value > 1.7976931348623157e308) {
        snprintf(buf, size, "Inf");
        return;
    }
    if (value < -1.7976931348623157e308) {
        snprintf(buf, size, "-Inf");
        return;
    }
    if (value == 0) {
        snprintf(buf, size, "0");
        return;
    }
    const char *sign = value < 0 ? "-" : "";
    double a = d_abs(value);
    if (a >= 1e12 || a < 1e-4) {
        int exponent = 0;
        double mantissa = a;
        while (mantissa >= 10) {
            mantissa /= 10;
            exponent++;
        }
        while (mantissa < 1) {
            mantissa *= 10;
            exponent--;
        }
        if (mantissa >= 9.999999999995) {
            mantissa = 1;
            exponent++;
        }
        char mantissa_text[64];
        fmt_fixed(mantissa, 11, mantissa_text, sizeof(mantissa_text));
        snprintf(buf, size, "%s%sE%+03d", sign, mantissa_text, exponent);
        return;
    }
    int int_digits = 0;
    double probe = a;
    while (probe >= 1) {
        probe /= 10;
        int_digits++;
    }
    int decimals = a < 1 ? 12 : 12 - int_digits;
    if (decimals < 0) decimals = 0;
    char fixed[64];
    fmt_fixed(a, decimals, fixed, sizeof(fixed));
    snprintf(buf, size, "%s%s", sign, fixed);
}

static void out_text(const char *s) {
    fputs(s, stdout);
    for (int i = 0; s[i]; i++) {
        if (s[i] == '\n') print_col = 0;
        else if (s[i] == '\t') print_col = (print_col / 8 + 1) * 8;
        else print_col++;
    }
}

static void out_newline(void) {
    fputc('\n', stdout);
    print_col = 0;
}

static void out_value(const Value *value) {
    if (value->is_str) {
        out_text(value->str);
    } else {
        char buf[96];
        fmt_num(value->num, buf, sizeof(buf));
        out_text(buf);
    }
}

static char *read_line(FILE *stream) {
    size_t cap = 256;
    size_t len = 0;
    char *buf = xmalloc(cap);
    int c;
    int any = 0;
    while ((c = fgetc(stream)) != EOF) {
        any = 1;
        if (c == '\n') break;
        if (len + 2 > cap) {
            cap *= 2;
            buf = xrealloc(buf, cap);
        }
        buf[len++] = (char)c;
    }
    if (!any && len == 0) {
        free(buf);
        return NULL;
    }
    if (len > 0 && buf[len - 1] == '\r') len--;
    buf[len] = '\0';
    return buf;
}

static Value val_num(double num) {
    Value value;
    value.is_str = 0;
    value.num = num;
    value.str = NULL;
    return value;
}

static Value val_str_take(char *str) {
    Value value;
    value.is_str = 1;
    value.num = 0;
    value.str = str;
    return value;
}

static void val_free(Value *value) {
    if (value->is_str) free(value->str);
    value->str = NULL;
}

static int need_num(const Value *value, double *out) {
    if (value->is_str) {
        set_error("Type mismatch: number expected");
        return 0;
    }
    *out = value->num;
    return 1;
}

static int need_str(const Value *value, const char **out) {
    if (!value->is_str) {
        set_error("Type mismatch: string expected");
        return 0;
    }
    *out = value->str;
    return 1;
}

static Var *find_var(const char *name, int is_str, int create) {
    for (int i = 0; i < nvars; i++) {
        if (vars[i].is_str == is_str && strcmp(vars[i].name, name) == 0) return &vars[i];
    }
    if (!create) return NULL;
    if (nvars == vars_cap) {
        vars_cap = vars_cap ? vars_cap * 2 : 32;
        vars = xrealloc(vars, sizeof(Var) * (size_t)vars_cap);
    }
    Var *var = &vars[nvars++];
    var->name = dup_str(name);
    var->is_str = is_str;
    var->num = 0;
    var->str = dup_str("");
    return var;
}

static Array *find_array(const char *name, int is_str) {
    for (int i = 0; i < narrays; i++) {
        if (arrays[i].is_str == is_str && strcmp(arrays[i].name, name) == 0) return &arrays[i];
    }
    return NULL;
}

static int array_element_count(const Array *array) {
    int count = array->dims[0] + 1;
    if (array->ndims == 2) count *= array->dims[1] + 1;
    return count;
}

static Array *create_array(const char *name, int is_str, int ndims, int dim0, int dim1) {
    if (narrays == arrays_cap) {
        arrays_cap = arrays_cap ? arrays_cap * 2 : 16;
        arrays = xrealloc(arrays, sizeof(Array) * (size_t)arrays_cap);
    }
    Array *array = &arrays[narrays++];
    array->name = dup_str(name);
    array->is_str = is_str;
    array->ndims = ndims;
    array->dims[0] = dim0;
    array->dims[1] = dim1;
    int count = array_element_count(array);
    array->nums = NULL;
    array->strs = NULL;
    if (is_str) {
        array->strs = xmalloc(sizeof(char *) * (size_t)count);
        for (int i = 0; i < count; i++) array->strs[i] = dup_str("");
    } else {
        array->nums = xmalloc(sizeof(double) * (size_t)count);
        for (int i = 0; i < count; i++) array->nums[i] = 0;
    }
    return array;
}

static int array_index(Array *array, const LValue *lv, int *out) {
    if (array->ndims != lv->ndims) {
        set_error("Array %s%s has %d dimension(s)", lv->name, lv->is_str ? "$" : "", array->ndims);
        return 0;
    }
    for (int i = 0; i < lv->ndims; i++) {
        if (lv->idx[i] < 0 || lv->idx[i] > array->dims[i]) {
            set_error("Array subscript out of range: %s%s(%d)", lv->name, lv->is_str ? "$" : "", lv->idx[i]);
            return 0;
        }
    }
    if (lv->ndims == 1) *out = lv->idx[0];
    else *out = lv->idx[0] * (array->dims[1] + 1) + lv->idx[1];
    return 1;
}

static Array *ensure_array(const LValue *lv) {
    Array *array = find_array(lv->name, lv->is_str);
    if (array) return array;
    return create_array(lv->name, lv->is_str, lv->ndims, 10, 10);
}

static int get_lvalue(const LValue *lv, Value *out) {
    if (!lv->is_array) {
        Var *var = find_var(lv->name, lv->is_str, 1);
        if (lv->is_str) *out = val_str_take(dup_str(var->str));
        else *out = val_num(var->num);
        return 1;
    }
    Array *array = ensure_array(lv);
    int index;
    if (!array_index(array, lv, &index)) return 0;
    if (lv->is_str) *out = val_str_take(dup_str(array->strs[index]));
    else *out = val_num(array->nums[index]);
    return 1;
}

static int set_lvalue(const LValue *lv, const Value *value) {
    if (lv->is_str != value->is_str) {
        set_error("Type mismatch in assignment to %s%s", lv->name, lv->is_str ? "$" : "");
        return 0;
    }
    if (value->is_str && strlen(value->str) > MAX_STRING) {
        set_error("String too long");
        return 0;
    }
    if (!lv->is_array) {
        Var *var = find_var(lv->name, lv->is_str, 1);
        if (lv->is_str) {
            free(var->str);
            var->str = dup_str(value->str);
        } else {
            var->num = value->num;
        }
        return 1;
    }
    Array *array = ensure_array(lv);
    int index;
    if (!array_index(array, lv, &index)) return 0;
    if (lv->is_str) {
        free(array->strs[index]);
        array->strs[index] = dup_str(value->str);
    } else {
        array->nums[index] = value->num;
    }
    return 1;
}

static int parse_name(const char **pp, char *name, int *is_str) {
    skip_spaces(pp);
    const char *p = *pp;
    if (!isalpha((unsigned char)*p)) {
        set_error("Variable name expected");
        return 0;
    }
    int len = 0;
    while (isalnum((unsigned char)*p) || *p == '_') {
        if (len >= MAX_NAME) {
            set_error("Name too long");
            return 0;
        }
        name[len++] = (char)toupper((unsigned char)*p);
        p++;
    }
    name[len] = '\0';
    *is_str = 0;
    if (*p == '$') {
        *is_str = 1;
        p++;
    } else if (*p == '%' || *p == '!' || *p == '#') {
        p++;
    }
    *pp = p;
    return 1;
}

static int parse_index(const char **pp, int *out) {
    Value value;
    if (!parse_expr(pp, &value)) return 0;
    double num;
    int ok = need_num(&value, &num);
    val_free(&value);
    if (!ok) return 0;
    double rounded = d_floor(num + 0.5);
    if (rounded < -1000000 || rounded > 1000000) {
        set_error("Array subscript out of range");
        return 0;
    }
    *out = (int)rounded;
    return 1;
}

static int parse_lvalue(const char **pp, LValue *lv) {
    memset(lv, 0, sizeof(*lv));
    if (!parse_name(pp, lv->name, &lv->is_str)) return 0;
    skip_spaces(pp);
    if (**pp != '(') return 1;
    (*pp)++;
    lv->is_array = 1;
    lv->ndims = 1;
    if (!parse_index(pp, &lv->idx[0])) return 0;
    skip_spaces(pp);
    if (**pp == ',') {
        (*pp)++;
        lv->ndims = 2;
        if (!parse_index(pp, &lv->idx[1])) return 0;
        skip_spaces(pp);
    }
    if (**pp != ')') {
        set_error("Expected ) after array subscript");
        return 0;
    }
    (*pp)++;
    return 1;
}

static int parse_string_literal(const char **pp, char **out) {
    skip_spaces(pp);
    const char *p = *pp;
    if (*p != '"') {
        set_error("String literal expected");
        return 0;
    }
    p++;
    size_t cap = 64;
    size_t len = 0;
    char *buf = xmalloc(cap);
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && (*p == 'n' || *p == 't' || *p == '\\' || *p == '"')) {
            if (*p == 'n') c = '\n';
            else if (*p == 't') c = '\t';
            else c = *p;
            p++;
        }
        if (len + 2 > cap) {
            cap *= 2;
            buf = xrealloc(buf, cap);
        }
        buf[len++] = c;
        if (len > MAX_STRING) {
            free(buf);
            set_error("String too long");
            return 0;
        }
    }
    if (*p != '"') {
        free(buf);
        set_error("Unterminated string");
        return 0;
    }
    p++;
    buf[len] = '\0';
    *out = buf;
    *pp = p;
    return 1;
}

static int parse_number_text(const char *p, double *out, const char **end_out) {
    const char *start = p;
    while (*p == ' ' || *p == '\t') p++;
    int neg = 0;
    if (*p == '-') {
        neg = 1;
        p++;
    } else if (*p == '+') {
        p++;
    }
    if (*p == '&' || (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))) {
        int base = 16;
        const char *digits = p;
        if (*p == '&') {
            char kind = (char)toupper((unsigned char)p[1]);
            if (kind == 'H') base = 16;
            else if (kind == 'O') base = 8;
            else if (kind == 'B') base = 2;
            else return 0;
            digits = p + 2;
        } else {
            digits = p + 2;
        }
        double value = 0;
        int any = 0;
        while (isalnum((unsigned char)*digits)) {
            int digit;
            if (isdigit((unsigned char)*digits)) digit = *digits - '0';
            else digit = toupper((unsigned char)*digits) - 'A' + 10;
            if (digit >= base) break;
            value = value * base + digit;
            digits++;
            any = 1;
        }
        if (!any) return 0;
        *out = neg ? -value : value;
        if (end_out) *end_out = digits;
        return 1;
    }
    double value = 0;
    int any = 0;
    while (isdigit((unsigned char)*p)) {
        value = value * 10 + (*p - '0');
        p++;
        any = 1;
    }
    if (*p == '.') {
        p++;
        double place = 0.1;
        while (isdigit((unsigned char)*p)) {
            value += (*p - '0') * place;
            place /= 10;
            p++;
            any = 1;
        }
    }
    if (!any) {
        (void)start;
        return 0;
    }
    if (*p == 'e' || *p == 'E') {
        const char *exp_pos = p + 1;
        int exp_neg = 0;
        if (*exp_pos == '-') {
            exp_neg = 1;
            exp_pos++;
        } else if (*exp_pos == '+') {
            exp_pos++;
        }
        if (isdigit((unsigned char)*exp_pos)) {
            int exponent = 0;
            while (isdigit((unsigned char)*exp_pos)) {
                if (exponent < 10000) exponent = exponent * 10 + (*exp_pos - '0');
                exp_pos++;
            }
            double factor = 1;
            int steps = exponent > 400 ? 400 : exponent;
            for (int i = 0; i < steps; i++) factor *= 10;
            value = exp_neg ? value / factor : value * factor;
            if (exponent > 400 && !exp_neg && value != 0) value *= 1e308;
            p = exp_pos;
        }
    }
    *out = neg ? -value : value;
    if (end_out) *end_out = p;
    return 1;
}

static int is_function_name(const char *name, int is_str) {
    static const char *numeric[] = {
        "ABS", "INT", "FIX", "SGN", "SQR", "RND", "SIN", "COS", "TAN", "ATN",
        "LOG", "EXP", "LEN", "ASC", "VAL", "INSTR", "ROUND", "TIMER", "TAB", "SPC", NULL
    };
    static const char *strings[] = {
        "LEFT", "RIGHT", "MID", "CHR", "STR", "STRING", "SPACE", "UPPER", "UCASE",
        "LOWER", "LCASE", NULL
    };
    const char **list = is_str ? strings : numeric;
    for (int i = 0; list[i]; i++) {
        if (strcmp(name, list[i]) == 0) return 1;
    }
    return 0;
}

static int check_arg_count(const char *name, int count, int min_count, int max_count) {
    if (count < min_count || count > max_count) {
        set_error("Wrong number of arguments for %s", name);
        return 0;
    }
    return 1;
}

static int arg_num(Value *args, int index, double *out) {
    return need_num(&args[index], out);
}

static int arg_str(Value *args, int index, const char **out) {
    return need_str(&args[index], out);
}

static int apply_function(const char *name, int is_str, Value *args, int count, Value *out) {
    double x;
    double y;
    const char *s;
    const char *t;
    if (!is_str) {
        if (strcmp(name, "TIMER") == 0) {
            if (!check_arg_count(name, count, 0, 0)) return 0;
            struct timespec ts;
            if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
                *out = val_num((double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0);
            } else {
                *out = val_num((double)time(NULL));
            }
            return 1;
        }
        if (strcmp(name, "RND") == 0) {
            if (!check_arg_count(name, count, 0, 1)) return 0;
            if (count == 1) {
                if (!arg_num(args, 0, &x)) return 0;
                if (x < 0) rng_seed((unsigned long long)(-x * 1000003.0 + 1));
                else if (x == 0) {
                    *out = val_num(rng_last);
                    return 1;
                }
            }
            *out = val_num(rng_next());
            return 1;
        }
        if (strcmp(name, "LEN") == 0) {
            if (!check_arg_count(name, count, 1, 1)) return 0;
            if (!arg_str(args, 0, &s)) return 0;
            *out = val_num((double)strlen(s));
            return 1;
        }
        if (strcmp(name, "ASC") == 0) {
            if (!check_arg_count(name, count, 1, 1)) return 0;
            if (!arg_str(args, 0, &s)) return 0;
            if (!s[0]) {
                set_error("ASC of empty string");
                return 0;
            }
            *out = val_num((unsigned char)s[0]);
            return 1;
        }
        if (strcmp(name, "VAL") == 0) {
            if (!check_arg_count(name, count, 1, 1)) return 0;
            if (!arg_str(args, 0, &s)) return 0;
            double value = 0;
            parse_number_text(s, &value, NULL);
            *out = val_num(value);
            return 1;
        }
        if (strcmp(name, "INSTR") == 0) {
            if (!check_arg_count(name, count, 2, 3)) return 0;
            int start = 1;
            int base = 0;
            if (count == 3) {
                if (!arg_num(args, 0, &x)) return 0;
                start = (int)d_floor(x);
                if (start < 1) start = 1;
                base = 1;
            }
            if (!arg_str(args, base, &s)) return 0;
            if (!arg_str(args, base + 1, &t)) return 0;
            if (!t[0]) {
                *out = val_num(start <= (int)strlen(s) + 1 ? start : 0);
                return 1;
            }
            if (start > (int)strlen(s)) {
                *out = val_num(0);
                return 1;
            }
            const char *found = strstr(s + start - 1, t);
            *out = val_num(found ? (double)(found - s + 1) : 0);
            return 1;
        }
        if (strcmp(name, "TAB") == 0 || strcmp(name, "SPC") == 0) {
            if (!check_arg_count(name, count, 1, 1)) return 0;
            if (!arg_num(args, 0, &x)) return 0;
            int target = (int)d_floor(x);
            int spaces;
            if (strcmp(name, "TAB") == 0) {
                spaces = target - 1 - print_col;
                if (spaces < 0) spaces = 0;
            } else {
                spaces = target;
                if (spaces < 0) spaces = 0;
            }
            if (spaces > MAX_STRING) {
                set_error("String too long");
                return 0;
            }
            char *buf = xmalloc((size_t)spaces + 1);
            memset(buf, ' ', (size_t)spaces);
            buf[spaces] = '\0';
            *out = val_str_take(buf);
            return 1;
        }
        if (strcmp(name, "ROUND") == 0) {
            if (!check_arg_count(name, count, 1, 2)) return 0;
            if (!arg_num(args, 0, &x)) return 0;
            int places = 0;
            if (count == 2) {
                if (!arg_num(args, 1, &y)) return 0;
                places = (int)d_floor(y);
            }
            double factor = 1;
            int steps = places < 0 ? -places : places;
            if (steps > 300) {
                set_error("ROUND places out of range");
                return 0;
            }
            for (int i = 0; i < steps; i++) factor *= 10;
            double scaled = places >= 0 ? x * factor : x / factor;
            double rounded = scaled >= 0 ? d_floor(scaled + 0.5) : -d_floor(-scaled + 0.5);
            *out = val_num(places >= 0 ? rounded / factor : rounded * factor);
            return 1;
        }
        if (!check_arg_count(name, count, 1, 1)) return 0;
        if (!arg_num(args, 0, &x)) return 0;
        if (strcmp(name, "ABS") == 0) *out = val_num(d_abs(x));
        else if (strcmp(name, "INT") == 0) *out = val_num(d_floor(x));
        else if (strcmp(name, "FIX") == 0) *out = val_num(d_trunc(x));
        else if (strcmp(name, "SGN") == 0) *out = val_num(x > 0 ? 1 : x < 0 ? -1 : 0);
        else if (strcmp(name, "SQR") == 0) {
            if (x < 0) {
                set_error("SQR of negative number");
                return 0;
            }
            *out = val_num(d_sqrt(x));
        } else if (strcmp(name, "SIN") == 0) *out = val_num(d_sin(x));
        else if (strcmp(name, "COS") == 0) *out = val_num(d_cos(x));
        else if (strcmp(name, "TAN") == 0) {
            double c = d_cos(x);
            if (c == 0) {
                set_error("TAN undefined for this angle");
                return 0;
            }
            *out = val_num(d_sin(x) / c);
        } else if (strcmp(name, "ATN") == 0) *out = val_num(d_atn(x));
        else if (strcmp(name, "LOG") == 0) {
            if (x <= 0) {
                set_error("LOG of non-positive number");
                return 0;
            }
            *out = val_num(d_log(x));
        } else if (strcmp(name, "EXP") == 0) {
            if (x > 709) {
                set_error("Numeric overflow");
                return 0;
            }
            *out = val_num(d_exp(x));
        } else {
            set_error("Unknown function %s", name);
            return 0;
        }
        return 1;
    }
    if (strcmp(name, "LEFT") == 0 || strcmp(name, "RIGHT") == 0) {
        if (!check_arg_count(name, count, 2, 2)) return 0;
        if (!arg_str(args, 0, &s)) return 0;
        if (!arg_num(args, 1, &x)) return 0;
        int want = (int)d_floor(x);
        if (want < 0) {
            set_error("%s$ length must not be negative", name);
            return 0;
        }
        int len = (int)strlen(s);
        if (want > len) want = len;
        if (strcmp(name, "LEFT") == 0) *out = val_str_take(dup_range(s, (size_t)want));
        else *out = val_str_take(dup_range(s + len - want, (size_t)want));
        return 1;
    }
    if (strcmp(name, "MID") == 0) {
        if (!check_arg_count(name, count, 2, 3)) return 0;
        if (!arg_str(args, 0, &s)) return 0;
        if (!arg_num(args, 1, &x)) return 0;
        int start = (int)d_floor(x);
        int len = (int)strlen(s);
        int want = len;
        if (count == 3) {
            if (!arg_num(args, 2, &y)) return 0;
            want = (int)d_floor(y);
            if (want < 0) {
                set_error("MID$ length must not be negative");
                return 0;
            }
        }
        if (start < 1) {
            want -= 1 - start;
            start = 1;
        }
        if (start > len || want <= 0) {
            *out = val_str_take(dup_str(""));
            return 1;
        }
        if (want > len - start + 1) want = len - start + 1;
        *out = val_str_take(dup_range(s + start - 1, (size_t)want));
        return 1;
    }
    if (strcmp(name, "CHR") == 0) {
        if (!check_arg_count(name, count, 1, 1)) return 0;
        if (!arg_num(args, 0, &x)) return 0;
        int code = (int)d_floor(x);
        if (code < 1 || code > 255) {
            set_error("CHR$ argument out of range");
            return 0;
        }
        char *buf = xmalloc(2);
        buf[0] = (char)code;
        buf[1] = '\0';
        *out = val_str_take(buf);
        return 1;
    }
    if (strcmp(name, "STR") == 0) {
        if (!check_arg_count(name, count, 1, 1)) return 0;
        if (!arg_num(args, 0, &x)) return 0;
        char buf[96];
        fmt_num(x, buf, sizeof(buf));
        *out = val_str_take(dup_str(buf));
        return 1;
    }
    if (strcmp(name, "STRING") == 0) {
        if (!check_arg_count(name, count, 2, 2)) return 0;
        if (!arg_num(args, 0, &x)) return 0;
        int want = (int)d_floor(x);
        if (want < 0 || want > MAX_STRING) {
            set_error("STRING$ length out of range");
            return 0;
        }
        char fill;
        if (args[1].is_str) {
            if (!args[1].str[0]) {
                set_error("STRING$ fill string is empty");
                return 0;
            }
            fill = args[1].str[0];
        } else {
            int code = (int)d_floor(args[1].num);
            if (code < 1 || code > 255) {
                set_error("STRING$ character code out of range");
                return 0;
            }
            fill = (char)code;
        }
        char *buf = xmalloc((size_t)want + 1);
        memset(buf, fill, (size_t)want);
        buf[want] = '\0';
        *out = val_str_take(buf);
        return 1;
    }
    if (strcmp(name, "SPACE") == 0) {
        if (!check_arg_count(name, count, 1, 1)) return 0;
        if (!arg_num(args, 0, &x)) return 0;
        int want = (int)d_floor(x);
        if (want < 0 || want > MAX_STRING) {
            set_error("SPACE$ length out of range");
            return 0;
        }
        char *buf = xmalloc((size_t)want + 1);
        memset(buf, ' ', (size_t)want);
        buf[want] = '\0';
        *out = val_str_take(buf);
        return 1;
    }
    if (strcmp(name, "UPPER") == 0 || strcmp(name, "UCASE") == 0 ||
        strcmp(name, "LOWER") == 0 || strcmp(name, "LCASE") == 0) {
        if (!check_arg_count(name, count, 1, 1)) return 0;
        if (!arg_str(args, 0, &s)) return 0;
        int upper = strcmp(name, "UPPER") == 0 || strcmp(name, "UCASE") == 0;
        char *buf = dup_str(s);
        for (int i = 0; buf[i]; i++) {
            buf[i] = (char)(upper ? toupper((unsigned char)buf[i]) : tolower((unsigned char)buf[i]));
        }
        *out = val_str_take(buf);
        return 1;
    }
    set_error("Unknown function %s$", name);
    return 0;
}

static int parse_primary(const char **pp, Value *out);
static int parse_unary(const char **pp, Value *out);

static int parse_function_call(const char **pp, const char *name, int is_str, Value *out) {
    skip_spaces(pp);
    Value args[4];
    int count = 0;
    if (**pp != '(') {
        if ((strcmp(name, "RND") == 0 && !is_str) || (strcmp(name, "TIMER") == 0 && !is_str)) {
            return apply_function(name, is_str, args, 0, out);
        }
        set_error("Expected ( after function %s%s", name, is_str ? "$" : "");
        return 0;
    }
    (*pp)++;
    skip_spaces(pp);
    if (**pp == ')') {
        (*pp)++;
        return apply_function(name, is_str, args, 0, out);
    }
    for (;;) {
        if (count >= 4) {
            set_error("Too many arguments for %s", name);
            for (int i = 0; i < count; i++) val_free(&args[i]);
            return 0;
        }
        if (!parse_expr(pp, &args[count])) {
            for (int i = 0; i < count; i++) val_free(&args[i]);
            return 0;
        }
        count++;
        skip_spaces(pp);
        if (**pp == ',') {
            (*pp)++;
            continue;
        }
        break;
    }
    if (**pp != ')') {
        set_error("Expected ) after function arguments");
        for (int i = 0; i < count; i++) val_free(&args[i]);
        return 0;
    }
    (*pp)++;
    int ok = apply_function(name, is_str, args, count, out);
    for (int i = 0; i < count; i++) val_free(&args[i]);
    return ok;
}

static int parse_primary(const char **pp, Value *out) {
    skip_spaces(pp);
    const char *p = *pp;
    if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1])) || *p == '&') {
        double value;
        const char *end;
        if (!parse_number_text(p, &value, &end)) {
            set_error("Bad number");
            return 0;
        }
        *pp = end;
        *out = val_num(value);
        return 1;
    }
    if (*p == '"') {
        char *str;
        if (!parse_string_literal(pp, &str)) return 0;
        *out = val_str_take(str);
        return 1;
    }
    if (*p == '(') {
        (*pp)++;
        if (!parse_expr(pp, out)) return 0;
        skip_spaces(pp);
        if (**pp != ')') {
            val_free(out);
            set_error("Expected )");
            return 0;
        }
        (*pp)++;
        return 1;
    }
    if (isalpha((unsigned char)*p)) {
        char name[MAX_NAME + 1];
        int is_str;
        if (!parse_name(pp, name, &is_str)) return 0;
        if (is_function_name(name, is_str)) {
            return parse_function_call(pp, name, is_str, out);
        }
        skip_spaces(pp);
        if (**pp == '(') {
            LValue lv;
            memset(&lv, 0, sizeof(lv));
            snprintf(lv.name, sizeof(lv.name), "%s", name);
            lv.is_str = is_str;
            lv.is_array = 1;
            lv.ndims = 1;
            (*pp)++;
            if (!parse_index(pp, &lv.idx[0])) return 0;
            skip_spaces(pp);
            if (**pp == ',') {
                (*pp)++;
                lv.ndims = 2;
                if (!parse_index(pp, &lv.idx[1])) return 0;
                skip_spaces(pp);
            }
            if (**pp != ')') {
                set_error("Expected ) after array subscript");
                return 0;
            }
            (*pp)++;
            return get_lvalue(&lv, out);
        }
        LValue lv;
        memset(&lv, 0, sizeof(lv));
        snprintf(lv.name, sizeof(lv.name), "%s", name);
        lv.is_str = is_str;
        return get_lvalue(&lv, out);
    }
    if (*p == '\0' || *p == ':') set_error("Expression expected");
    else set_error("Unexpected character '%c' in expression", *p);
    return 0;
}

static int parse_power(const char **pp, Value *out) {
    if (!parse_primary(pp, out)) return 0;
    skip_spaces(pp);
    if (**pp == '^' || ((*pp)[0] == '*' && (*pp)[1] == '*')) {
        *pp += **pp == '^' ? 1 : 2;
        Value exponent;
        if (!parse_unary(pp, &exponent)) {
            val_free(out);
            return 0;
        }
        double base;
        double exp_value;
        int ok = need_num(out, &base) && need_num(&exponent, &exp_value);
        val_free(out);
        val_free(&exponent);
        if (!ok) return 0;
        double result;
        if (!d_pow(base, exp_value, &result)) return 0;
        *out = val_num(result);
    }
    return 1;
}

static int parse_unary(const char **pp, Value *out) {
    skip_spaces(pp);
    if (**pp == '-') {
        (*pp)++;
        if (!parse_unary(pp, out)) return 0;
        double num;
        int ok = need_num(out, &num);
        val_free(out);
        if (!ok) return 0;
        *out = val_num(-num);
        return 1;
    }
    if (**pp == '+') {
        (*pp)++;
        return parse_unary(pp, out);
    }
    if (peek_word(*pp, "NOT")) {
        consume_word(pp, "NOT");
        if (!parse_unary(pp, out)) return 0;
        double num;
        int ok = need_num(out, &num);
        val_free(out);
        if (!ok) return 0;
        if (d_is_integer(num)) *out = val_num((double)(~(long long)num));
        else *out = val_num(num == 0 ? -1 : 0);
        return 1;
    }
    return parse_power(pp, out);
}

static int combine_arithmetic(Value *left, const char *op, Value *right, Value *out) {
    if (strcmp(op, "+") == 0 && left->is_str && right->is_str) {
        size_t len = strlen(left->str) + strlen(right->str);
        if (len > MAX_STRING) {
            set_error("String too long");
            return 0;
        }
        char *buf = xmalloc(len + 1);
        strcpy(buf, left->str);
        strcat(buf, right->str);
        *out = val_str_take(buf);
        return 1;
    }
    double a;
    double b;
    if (!need_num(left, &a)) return 0;
    if (!need_num(right, &b)) return 0;
    if (strcmp(op, "+") == 0) *out = val_num(a + b);
    else if (strcmp(op, "-") == 0) *out = val_num(a - b);
    else if (strcmp(op, "*") == 0) *out = val_num(a * b);
    else if (strcmp(op, "/") == 0) {
        if (b == 0) {
            set_error("Division by zero");
            return 0;
        }
        *out = val_num(a / b);
    } else if (strcmp(op, "\\") == 0) {
        if (b == 0) {
            set_error("Division by zero");
            return 0;
        }
        *out = val_num(d_trunc(a / b));
    } else if (strcmp(op, "MOD") == 0) {
        if (b == 0) {
            set_error("Division by zero");
            return 0;
        }
        *out = val_num(a - d_trunc(a / b) * b);
    } else {
        set_error("Unknown operator %s", op);
        return 0;
    }
    return 1;
}

static int parse_term(const char **pp, Value *out) {
    if (!parse_unary(pp, out)) return 0;
    for (;;) {
        skip_spaces(pp);
        const char *op = NULL;
        if (**pp == '*' && (*pp)[1] != '*') {
            op = "*";
            (*pp)++;
        } else if (**pp == '/') {
            op = "/";
            (*pp)++;
        } else if (**pp == '\\') {
            op = "\\";
            (*pp)++;
        } else if (peek_word(*pp, "MOD")) {
            consume_word(pp, "MOD");
            op = "MOD";
        } else {
            break;
        }
        Value right;
        if (!parse_unary(pp, &right)) {
            val_free(out);
            return 0;
        }
        Value result;
        int ok = combine_arithmetic(out, op, &right, &result);
        val_free(out);
        val_free(&right);
        if (!ok) return 0;
        *out = result;
    }
    return 1;
}

static int parse_additive(const char **pp, Value *out) {
    if (!parse_term(pp, out)) return 0;
    for (;;) {
        skip_spaces(pp);
        const char *op = NULL;
        if (**pp == '+') {
            op = "+";
            (*pp)++;
        } else if (**pp == '-') {
            op = "-";
            (*pp)++;
        } else {
            break;
        }
        Value right;
        if (!parse_term(pp, &right)) {
            val_free(out);
            return 0;
        }
        Value result;
        int ok = combine_arithmetic(out, op, &right, &result);
        val_free(out);
        val_free(&right);
        if (!ok) return 0;
        *out = result;
    }
    return 1;
}

static int parse_comparison(const char **pp, Value *out) {
    skip_spaces(pp);
    if (peek_word(*pp, "NOT")) {
        consume_word(pp, "NOT");
        if (!parse_comparison(pp, out)) return 0;
        double num;
        int ok = need_num(out, &num);
        val_free(out);
        if (!ok) return 0;
        if (d_is_integer(num)) *out = val_num((double)(~(long long)num));
        else *out = val_num(num == 0 ? -1 : 0);
        return 1;
    }
    if (!parse_additive(pp, out)) return 0;
    skip_spaces(pp);
    const char *p = *pp;
    const char *op = NULL;
    int op_len = 0;
    if (p[0] == '<' && p[1] == '>') { op = "<>"; op_len = 2; }
    else if (p[0] == '>' && p[1] == '<') { op = "<>"; op_len = 2; }
    else if (p[0] == '<' && p[1] == '=') { op = "<="; op_len = 2; }
    else if (p[0] == '=' && p[1] == '<') { op = "<="; op_len = 2; }
    else if (p[0] == '>' && p[1] == '=') { op = ">="; op_len = 2; }
    else if (p[0] == '=' && p[1] == '>') { op = ">="; op_len = 2; }
    else if (p[0] == '=') { op = "="; op_len = 1; }
    else if (p[0] == '<') { op = "<"; op_len = 1; }
    else if (p[0] == '>') { op = ">"; op_len = 1; }
    if (!op) return 1;
    *pp += op_len;
    Value right;
    if (!parse_additive(pp, &right)) {
        val_free(out);
        return 0;
    }
    int cmp;
    if (out->is_str && right.is_str) {
        cmp = strcmp(out->str, right.str);
    } else if (!out->is_str && !right.is_str) {
        cmp = out->num < right.num ? -1 : out->num > right.num ? 1 : 0;
    } else {
        val_free(out);
        val_free(&right);
        set_error("Type mismatch in comparison");
        return 0;
    }
    val_free(out);
    val_free(&right);
    int truth;
    if (strcmp(op, "=") == 0) truth = cmp == 0;
    else if (strcmp(op, "<>") == 0) truth = cmp != 0;
    else if (strcmp(op, "<") == 0) truth = cmp < 0;
    else if (strcmp(op, ">") == 0) truth = cmp > 0;
    else if (strcmp(op, "<=") == 0) truth = cmp <= 0;
    else truth = cmp >= 0;
    *out = val_num(truth ? -1 : 0);
    return 1;
}

static int combine_logic(Value *left, const char *op, Value *right, Value *out) {
    double a;
    double b;
    if (!need_num(left, &a)) return 0;
    if (!need_num(right, &b)) return 0;
    if (d_is_integer(a) && d_is_integer(b)) {
        long long x = (long long)a;
        long long y = (long long)b;
        long long result;
        if (strcmp(op, "AND") == 0) result = x & y;
        else if (strcmp(op, "OR") == 0) result = x | y;
        else result = x ^ y;
        *out = val_num((double)result);
        return 1;
    }
    int truth;
    if (strcmp(op, "AND") == 0) truth = a != 0 && b != 0;
    else if (strcmp(op, "OR") == 0) truth = a != 0 || b != 0;
    else truth = (a != 0) != (b != 0);
    *out = val_num(truth ? -1 : 0);
    return 1;
}

static int parse_and(const char **pp, Value *out) {
    if (!parse_comparison(pp, out)) return 0;
    for (;;) {
        skip_spaces(pp);
        if (!peek_word(*pp, "AND")) break;
        consume_word(pp, "AND");
        Value right;
        if (!parse_comparison(pp, &right)) {
            val_free(out);
            return 0;
        }
        Value result;
        int ok = combine_logic(out, "AND", &right, &result);
        val_free(out);
        val_free(&right);
        if (!ok) return 0;
        *out = result;
    }
    return 1;
}

static int parse_expr(const char **pp, Value *out) {
    if (!parse_and(pp, out)) return 0;
    for (;;) {
        skip_spaces(pp);
        const char *op = NULL;
        if (peek_word(*pp, "OR")) {
            consume_word(pp, "OR");
            op = "OR";
        } else if (peek_word(*pp, "XOR")) {
            consume_word(pp, "XOR");
            op = "XOR";
        } else {
            break;
        }
        Value right;
        if (!parse_and(pp, &right)) {
            val_free(out);
            return 0;
        }
        Value result;
        int ok = combine_logic(out, op, &right, &result);
        val_free(out);
        val_free(&right);
        if (!ok) return 0;
        *out = result;
    }
    return 1;
}

static int parse_condition(const char **pp, int *out) {
    Value value;
    if (!parse_expr(pp, &value)) return 0;
    double num;
    int ok = need_num(&value, &num);
    val_free(&value);
    if (!ok) return 0;
    *out = num != 0;
    return 1;
}

static int find_line_index(int number);

static int push_frame(FrameType type, const char *var, double end, double step, int line, const char *pos) {
    if (nframes >= MAX_CONTROL_STACK) {
        set_error("Control stack overflow");
        return 0;
    }
    if (nframes == frames_cap) {
        frames_cap = frames_cap ? frames_cap * 2 : 32;
        stack_frames = xrealloc(stack_frames, sizeof(Frame) * (size_t)frames_cap);
    }
    Frame *frame = &stack_frames[nframes++];
    frame->type = type;
    snprintf(frame->var, sizeof(frame->var), "%s", var ? var : "");
    frame->end = end;
    frame->step = step;
    frame->line = line;
    frame->pos = pos;
    return 1;
}

static int scan_match(int start_line, const char *start_pos, const char *open_word,
                      const char *close_word, int *out_line, const char **out_pos) {
    int depth = 1;
    int first_line = start_line == -2 ? -2 : start_line;
    int last_line = start_line == -2 ? -2 : nprog - 1;
    for (int line = first_line; line <= last_line; line++) {
        const char *text = line == -2 ? direct_buffer : prog[line].text;
        const char *p = line == first_line ? start_pos : text;
        while (*p) {
            if (*p == '"') {
                p++;
                while (*p && *p != '"') {
                    if (*p == '\\' && p[1]) p++;
                    p++;
                }
                if (*p == '"') p++;
                continue;
            }
            int boundary = p == text || !(isalnum((unsigned char)p[-1]) || p[-1] == '_' || p[-1] == '$');
            if (boundary && (peek_word_strict(p, "REM") || *p == '\'')) break;
            if (boundary && peek_word_strict(p, open_word)) {
                depth++;
                p += strlen(open_word);
                continue;
            }
            if (boundary && peek_word_strict(p, close_word)) {
                depth--;
                p += strlen(close_word);
                if (depth == 0) {
                    *out_line = line;
                    *out_pos = p;
                    return 1;
                }
                continue;
            }
            p++;
        }
    }
    return 0;
}

static int at_else(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return peek_word_strict(p, "ELSE");
}

static void skip_branch(const char **pp) {
    const char *p = *pp;
    const char *start = p;
    int depth = 0;
    while (*p) {
        if (*p == '"') {
            p++;
            while (*p && *p != '"') {
                if (*p == '\\' && p[1]) p++;
                p++;
            }
            if (*p == '"') p++;
            continue;
        }
        int boundary = p == start || !(isalnum((unsigned char)p[-1]) || p[-1] == '_' || p[-1] == '$');
        if (boundary && (peek_word_strict(p, "REM") || *p == '\'')) {
            p = find_line_end(p);
            break;
        }
        if (boundary && peek_word_strict(p, "IF")) {
            depth++;
            p += 2;
            continue;
        }
        if (boundary && peek_word_strict(p, "ELSE")) {
            if (depth == 0) break;
            depth--;
            p += 4;
            continue;
        }
        p++;
    }
    *pp = p;
}

static Flow exec_branch(const char **pp) {
    for (;;) {
        skip_spaces(pp);
        while (**pp == ':') {
            (*pp)++;
            skip_spaces(pp);
        }
        if (**pp == '\0' || at_else(*pp)) return FLOW_NEXT;
        Flow flow = exec_statement(pp);
        if (flow != FLOW_NEXT) return flow;
    }
}

static int parse_line_number(const char **pp, int *out) {
    skip_spaces(pp);
    if (!isdigit((unsigned char)**pp)) {
        set_error("Line number expected");
        return 0;
    }
    long value = 0;
    while (isdigit((unsigned char)**pp)) {
        value = value * 10 + (**pp - '0');
        if (value > 999999) {
            set_error("Line number too large");
            return 0;
        }
        (*pp)++;
    }
    *out = (int)value;
    return 1;
}

static Flow jump_to_line(int number) {
    int index = find_line_index(number);
    if (index < 0) {
        set_error("Undefined line %d", number);
        return FLOW_ERROR;
    }
    pc_line = index;
    pc_pos = prog[index].text;
    return FLOW_JUMP;
}

static Flow do_assignment(const char **pp) {
    LValue lv;
    if (!parse_lvalue(pp, &lv)) return FLOW_ERROR;
    skip_spaces(pp);
    if (**pp != '=') {
        set_error("Expected = in assignment");
        return FLOW_ERROR;
    }
    (*pp)++;
    Value value;
    if (!parse_expr(pp, &value)) return FLOW_ERROR;
    int ok = set_lvalue(&lv, &value);
    val_free(&value);
    return ok ? FLOW_NEXT : FLOW_ERROR;
}

static int assignment_lookahead(const char *p) {
    char name[MAX_NAME + 1];
    int is_str;
    const char *temp = p;
    clear_error();
    if (!parse_name(&temp, name, &is_str)) {
        clear_error();
        return 0;
    }
    skip_spaces(&temp);
    if (*temp == '=') return 1;
    if (*temp != '(') return 0;
    int depth = 0;
    while (*temp) {
        if (*temp == '"') {
            temp++;
            while (*temp && *temp != '"') {
                if (*temp == '\\' && temp[1]) temp++;
                temp++;
            }
            if (*temp == '"') temp++;
            continue;
        }
        if (*temp == '(') depth++;
        else if (*temp == ')') {
            depth--;
            if (depth == 0) {
                temp++;
                break;
            }
        }
        temp++;
    }
    if (depth != 0) return 0;
    skip_spaces(&temp);
    return *temp == '=';
}

static Flow stmt_print(const char **pp) {
    skip_spaces(pp);
    if (at_line_end(*pp) || at_else(*pp)) {
        out_newline();
        return FLOW_NEXT;
    }
    for (;;) {
        Value value;
        if (!parse_expr(pp, &value)) return FLOW_ERROR;
        out_value(&value);
        val_free(&value);
        skip_spaces(pp);
        if (**pp == ';') {
            (*pp)++;
            skip_spaces(pp);
            if (at_line_end(*pp) || at_else(*pp)) return FLOW_NEXT;
            continue;
        }
        if (**pp == ',') {
            (*pp)++;
            int pad = 14 - (print_col % 14);
            for (int i = 0; i < pad; i++) out_text(" ");
            skip_spaces(pp);
            if (at_line_end(*pp) || at_else(*pp)) return FLOW_NEXT;
            continue;
        }
        if (at_line_end(*pp) || at_else(*pp)) {
            out_newline();
            return FLOW_NEXT;
        }
        set_error("Expected ; or , in PRINT");
        return FLOW_ERROR;
    }
}

static void free_fields(char **fields, int count) {
    for (int i = 0; i < count; i++) free(fields[i]);
    free(fields);
}

static int split_input_fields(char *line, char ***out_fields, int *out_count) {
    int cap = 8;
    int count = 0;
    char **fields = xmalloc(sizeof(char *) * (size_t)cap);
    const char *start = line;
    const char *p = line;
    int in_string = 0;
    for (;;) {
        if (*p == '"') in_string = !in_string;
        if ((*p == ',' && !in_string) || *p == '\0') {
            const char *field_start = start;
            const char *field_end = p;
            while (field_start < field_end && (*field_start == ' ' || *field_start == '\t')) field_start++;
            while (field_end > field_start && (field_end[-1] == ' ' || field_end[-1] == '\t')) field_end--;
            if (count == cap) {
                cap *= 2;
                fields = xrealloc(fields, sizeof(char *) * (size_t)cap);
            }
            fields[count++] = dup_range(field_start, (size_t)(field_end - field_start));
            if (*p == '\0') break;
            p++;
            start = p;
            continue;
        }
        p++;
    }
    *out_fields = fields;
    *out_count = count;
    return 1;
}

static Flow read_input_values(LValue *lvalues, int count, int line_input) {
    char **fields = NULL;
    int nfields = 0;
    int field_pos = 0;
    for (int i = 0; i < count; i++) {
        for (;;) {
            if (line_input) {
                fflush(stdout);
                char *line = read_line(stdin);
                if (!line) {
                    set_error(break_flag ? "Break" : "Input past end");
                    return FLOW_ERROR;
                }
                print_col = 0;
                Value value = val_str_take(line);
                int ok = set_lvalue(&lvalues[i], &value);
                val_free(&value);
                if (!ok) return FLOW_ERROR;
                break;
            }
            if (field_pos >= nfields) {
                if (fields) {
                    free_fields(fields, nfields);
                    fields = NULL;
                    nfields = 0;
                    field_pos = 0;
                    out_text("?? ");
                }
                fflush(stdout);
                char *line = read_line(stdin);
                if (!line) {
                    set_error(break_flag ? "Break" : "Input past end");
                    return FLOW_ERROR;
                }
                print_col = 0;
                split_input_fields(line, &fields, &nfields);
                free(line);
                field_pos = 0;
            }
            char *field = fields[field_pos++];
            if (lvalues[i].is_str) {
                char *text;
                if (field[0] == '"') {
                    const char *p = field;
                    if (!parse_string_literal(&p, &text)) {
                        clear_error();
                        text = dup_str(field);
                    }
                } else {
                    text = dup_str(field);
                }
                Value value = val_str_take(text);
                int ok = set_lvalue(&lvalues[i], &value);
                val_free(&value);
                if (!ok) {
                    free_fields(fields, nfields);
                    return FLOW_ERROR;
                }
                break;
            }
            double num;
            const char *end;
            int valid = parse_number_text(field, &num, &end);
            if (valid) {
                while (*end == ' ' || *end == '\t') end++;
                if (*end) valid = 0;
            }
            if (!valid) {
                out_text("Please enter a number\n");
                free_fields(fields, nfields);
                fields = NULL;
                nfields = 0;
                field_pos = 0;
                out_text("? ");
                continue;
            }
            Value value = val_num(num);
            int ok = set_lvalue(&lvalues[i], &value);
            val_free(&value);
            if (!ok) {
                free_fields(fields, nfields);
                return FLOW_ERROR;
            }
            break;
        }
    }
    if (fields) {
        int extra = 0;
        for (int i = field_pos; i < nfields; i++) {
            if (fields[i][0]) extra = 1;
        }
        if (extra) out_text("Extra input ignored\n");
        free_fields(fields, nfields);
    }
    return FLOW_NEXT;
}

static Flow stmt_input(const char **pp, int line_input) {
    skip_spaces(pp);
    char *prompt = NULL;
    int prompt_question = 0;
    int has_prompt = 0;
    if (**pp == '"') {
        if (!parse_string_literal(pp, &prompt)) return FLOW_ERROR;
        has_prompt = 1;
        skip_spaces(pp);
        if (**pp == ';') {
            prompt_question = 1;
            (*pp)++;
        } else if (**pp == ',') {
            (*pp)++;
        } else {
            free(prompt);
            set_error("Expected ; or , after INPUT prompt");
            return FLOW_ERROR;
        }
    }
    LValue lvalues[16];
    int count = 0;
    for (;;) {
        if (count >= 16) {
            free(prompt);
            set_error("Too many variables in INPUT");
            return FLOW_ERROR;
        }
        if (!parse_lvalue(pp, &lvalues[count])) {
            free(prompt);
            return FLOW_ERROR;
        }
        count++;
        skip_spaces(pp);
        if (**pp == ',') {
            (*pp)++;
            continue;
        }
        break;
    }
    if (line_input && (count != 1 || !lvalues[0].is_str || lvalues[0].is_array)) {
        free(prompt);
        set_error("LINE INPUT needs one string variable");
        return FLOW_ERROR;
    }
    if (has_prompt) {
        out_text(prompt);
        if (prompt_question) out_text("? ");
    } else if (!line_input) {
        out_text("? ");
    }
    free(prompt);
    return read_input_values(lvalues, count, line_input);
}

static Flow stmt_if(const char **pp) {
    int condition;
    if (!parse_condition(pp, &condition)) return FLOW_ERROR;
    skip_spaces(pp);
    if (consume_word(pp, "GOTO")) {
        int target;
        if (!parse_line_number(pp, &target)) return FLOW_ERROR;
        if (condition) return jump_to_line(target);
        skip_spaces(pp);
        if (at_else(*pp)) {
            consume_word(pp, "ELSE");
            skip_spaces(pp);
            if (isdigit((unsigned char)**pp)) {
                int else_target;
                if (!parse_line_number(pp, &else_target)) return FLOW_ERROR;
                return jump_to_line(else_target);
            }
            Flow flow = exec_branch(pp);
            return flow;
        }
        *pp = find_line_end(*pp);
        return FLOW_NEXT;
    }
    if (!consume_word(pp, "THEN")) {
        set_error("Expected THEN in IF statement");
        return FLOW_ERROR;
    }
    skip_spaces(pp);
    if (isdigit((unsigned char)**pp)) {
        int target;
        if (!parse_line_number(pp, &target)) return FLOW_ERROR;
        if (condition) return jump_to_line(target);
        skip_branch(pp);
        if (at_else(*pp)) {
            consume_word(pp, "ELSE");
            skip_spaces(pp);
            if (isdigit((unsigned char)**pp)) {
                int else_target;
                if (!parse_line_number(pp, &else_target)) return FLOW_ERROR;
                return jump_to_line(else_target);
            }
            return exec_branch(pp);
        }
        return FLOW_NEXT;
    }
    if (condition) {
        Flow flow = exec_branch(pp);
        if (flow == FLOW_JUMP || flow == FLOW_END) return flow;
        if (flow != FLOW_NEXT) return flow;
        if (at_else(*pp)) {
            consume_word(pp, "ELSE");
            skip_branch(pp);
        }
        return FLOW_NEXT;
    }
    skip_branch(pp);
    if (at_else(*pp)) {
        consume_word(pp, "ELSE");
        skip_spaces(pp);
        if (isdigit((unsigned char)**pp)) {
            int else_target;
            if (!parse_line_number(pp, &else_target)) return FLOW_ERROR;
            return jump_to_line(else_target);
        }
        return exec_branch(pp);
    }
    return FLOW_NEXT;
}

static Flow stmt_for(const char **pp) {
    LValue lv;
    if (!parse_lvalue(pp, &lv)) return FLOW_ERROR;
    if (lv.is_array || lv.is_str) {
        set_error("FOR variable must be a numeric variable");
        return FLOW_ERROR;
    }
    skip_spaces(pp);
    if (**pp != '=') {
        set_error("Expected = in FOR statement");
        return FLOW_ERROR;
    }
    (*pp)++;
    Value start_value;
    if (!parse_expr(pp, &start_value)) return FLOW_ERROR;
    double start;
    int ok = need_num(&start_value, &start);
    val_free(&start_value);
    if (!ok) return FLOW_ERROR;
    if (!consume_word(pp, "TO")) {
        set_error("Expected TO in FOR statement");
        return FLOW_ERROR;
    }
    Value end_value;
    if (!parse_expr(pp, &end_value)) return FLOW_ERROR;
    double end;
    ok = need_num(&end_value, &end);
    val_free(&end_value);
    if (!ok) return FLOW_ERROR;
    double step = 1;
    skip_spaces(pp);
    if (consume_word(pp, "STEP")) {
        Value step_value;
        if (!parse_expr(pp, &step_value)) return FLOW_ERROR;
        ok = need_num(&step_value, &step);
        val_free(&step_value);
        if (!ok) return FLOW_ERROR;
    }
    if (step == 0) {
        set_error("FOR STEP must not be zero");
        return FLOW_ERROR;
    }
    for (int i = nframes - 1; i >= 0; i--) {
        if (stack_frames[i].type == FRAME_FOR && strcmp(stack_frames[i].var, lv.name) == 0) {
            nframes = i;
            break;
        }
    }
    Var *var = find_var(lv.name, 0, 1);
    var->num = start;
    int runs = step > 0 ? start <= end : start >= end;
    if (!runs) {
        int out_line;
        const char *out_pos;
        if (!scan_match(pc_line, *pp, "FOR", "NEXT", &out_line, &out_pos)) {
            set_error("FOR without NEXT");
            return FLOW_ERROR;
        }
        pc_line = out_line;
        pc_pos = out_pos;
        skip_spaces(&pc_pos);
        if (isalpha((unsigned char)*pc_pos) && !at_else(pc_pos)) {
            char name[MAX_NAME + 1];
            int is_str;
            clear_error();
            if (parse_name(&pc_pos, name, &is_str)) {
                (void)name;
                (void)is_str;
            } else {
                clear_error();
            }
        }
        return FLOW_JUMP;
    }
    if (!push_frame(FRAME_FOR, lv.name, end, step, pc_line, *pp)) return FLOW_ERROR;
    return FLOW_NEXT;
}

static Flow stmt_next(const char **pp) {
    skip_spaces(pp);
    char name[MAX_NAME + 1];
    int has_name = 0;
    if (isalpha((unsigned char)**pp) && !at_else(*pp)) {
        int is_str;
        if (!parse_name(pp, name, &is_str)) return FLOW_ERROR;
        has_name = 1;
    }
    if (nframes == 0 || stack_frames[nframes - 1].type != FRAME_FOR) {
        set_error("NEXT without FOR");
        return FLOW_ERROR;
    }
    Frame frame = stack_frames[nframes - 1];
    if (has_name && strcmp(name, frame.var) != 0) {
        set_error("NEXT %s without matching FOR", name);
        return FLOW_ERROR;
    }
    Var *var = find_var(frame.var, 0, 1);
    var->num += frame.step;
    int runs = frame.step > 0 ? var->num <= frame.end : var->num >= frame.end;
    if (runs) {
        pc_line = frame.line;
        pc_pos = frame.pos;
        return FLOW_JUMP;
    }
    nframes--;
    return FLOW_NEXT;
}

static Flow stmt_while(const char **pp, const char *while_start) {
    int condition;
    if (!parse_condition(pp, &condition)) return FLOW_ERROR;
    if (condition) {
        if (nframes > 0 && stack_frames[nframes - 1].type == FRAME_WHILE &&
            stack_frames[nframes - 1].line == pc_line && stack_frames[nframes - 1].pos == while_start) {
            return FLOW_NEXT;
        }
        for (int i = nframes - 1; i >= 0; i--) {
            if (stack_frames[i].type == FRAME_WHILE && stack_frames[i].line == pc_line &&
                stack_frames[i].pos == while_start) {
                nframes = i;
                break;
            }
        }
        if (!push_frame(FRAME_WHILE, "", 0, 0, pc_line, while_start)) return FLOW_ERROR;
        return FLOW_NEXT;
    }
    if (nframes > 0 && stack_frames[nframes - 1].type == FRAME_WHILE &&
        stack_frames[nframes - 1].line == pc_line && stack_frames[nframes - 1].pos == while_start) {
        nframes--;
    }
    int out_line;
    const char *out_pos;
    if (!scan_match(pc_line, *pp, "WHILE", "WEND", &out_line, &out_pos)) {
        set_error("WHILE without WEND");
        return FLOW_ERROR;
    }
    pc_line = out_line;
    pc_pos = out_pos;
    return FLOW_JUMP;
}

static Flow stmt_gosub(const char **pp) {
    int target;
    if (!parse_line_number(pp, &target)) return FLOW_ERROR;
    int index = find_line_index(target);
    if (index < 0) {
        set_error("Undefined line %d", target);
        return FLOW_ERROR;
    }
    if (!push_frame(FRAME_GOSUB, "", 0, 0, pc_line, *pp)) return FLOW_ERROR;
    pc_line = index;
    pc_pos = prog[index].text;
    return FLOW_JUMP;
}

static Flow stmt_on(const char **pp) {
    Value value;
    if (!parse_expr(pp, &value)) return FLOW_ERROR;
    double num;
    int ok = need_num(&value, &num);
    val_free(&value);
    if (!ok) return FLOW_ERROR;
    int is_gosub;
    if (consume_word(pp, "GOTO")) is_gosub = 0;
    else if (consume_word(pp, "GOSUB")) is_gosub = 1;
    else {
        set_error("Expected GOTO or GOSUB after ON expression");
        return FLOW_ERROR;
    }
    int targets[64];
    int count = 0;
    for (;;) {
        if (count >= 64) {
            set_error("Too many targets in ON statement");
            return FLOW_ERROR;
        }
        if (!parse_line_number(pp, &targets[count])) return FLOW_ERROR;
        count++;
        skip_spaces(pp);
        if (**pp == ',') {
            (*pp)++;
            continue;
        }
        break;
    }
    int choice = (int)d_floor(num);
    if (choice < 1 || choice > count) return FLOW_NEXT;
    int target = targets[choice - 1];
    int index = find_line_index(target);
    if (index < 0) {
        set_error("Undefined line %d", target);
        return FLOW_ERROR;
    }
    if (is_gosub && !push_frame(FRAME_GOSUB, "", 0, 0, pc_line, *pp)) return FLOW_ERROR;
    pc_line = index;
    pc_pos = prog[index].text;
    return FLOW_JUMP;
}

static Flow stmt_dim(const char **pp) {
    for (;;) {
        char name[MAX_NAME + 1];
        int is_str;
        if (!parse_name(pp, name, &is_str)) return FLOW_ERROR;
        skip_spaces(pp);
        if (**pp != '(') {
            set_error("Expected ( in DIM statement");
            return FLOW_ERROR;
        }
        (*pp)++;
        int dims[2] = {0, 0};
        int ndims = 1;
        if (!parse_index(pp, &dims[0])) return FLOW_ERROR;
        skip_spaces(pp);
        if (**pp == ',') {
            (*pp)++;
            ndims = 2;
            if (!parse_index(pp, &dims[1])) return FLOW_ERROR;
            skip_spaces(pp);
        }
        if (**pp != ')') {
            set_error("Expected ) in DIM statement");
            return FLOW_ERROR;
        }
        (*pp)++;
        if (dims[0] < 0 || dims[1] < 0) {
            set_error("DIM size must not be negative");
            return FLOW_ERROR;
        }
        long long total = (long long)(dims[0] + 1) * (ndims == 2 ? dims[1] + 1 : 1);
        if (total > MAX_ARRAY_ELEMENTS) {
            set_error("Array too large");
            return FLOW_ERROR;
        }
        if (find_array(name, is_str)) {
            set_error("Array already dimensioned: %s%s", name, is_str ? "$" : "");
            return FLOW_ERROR;
        }
        create_array(name, is_str, ndims, dims[0], dims[1]);
        skip_spaces(pp);
        if (**pp == ',') {
            (*pp)++;
            continue;
        }
        break;
    }
    return FLOW_NEXT;
}

static Flow stmt_read(const char **pp) {
    if (!data_ready) collect_data();
    for (;;) {
        LValue lv;
        if (!parse_lvalue(pp, &lv)) return FLOW_ERROR;
        if (data_pos >= ndata) {
            set_error("Out of DATA");
            return FLOW_ERROR;
        }
        DataItem *item = &data_items[data_pos++];
        if (lv.is_str) {
            Value value = val_str_take(dup_str(item->text));
            int ok = set_lvalue(&lv, &value);
            val_free(&value);
            if (!ok) return FLOW_ERROR;
        } else {
            double num;
            const char *end;
            if (!parse_number_text(item->text, &num, &end)) {
                set_error("Bad DATA value '%s'", item->text);
                return FLOW_ERROR;
            }
            Value value = val_num(num);
            int ok = set_lvalue(&lv, &value);
            val_free(&value);
            if (!ok) return FLOW_ERROR;
        }
        skip_spaces(pp);
        if (**pp == ',') {
            (*pp)++;
            continue;
        }
        break;
    }
    return FLOW_NEXT;
}

static Flow stmt_swap(const char **pp) {
    LValue first;
    LValue second;
    if (!parse_lvalue(pp, &first)) return FLOW_ERROR;
    skip_spaces(pp);
    if (**pp != ',') {
        set_error("Expected , in SWAP statement");
        return FLOW_ERROR;
    }
    (*pp)++;
    if (!parse_lvalue(pp, &second)) return FLOW_ERROR;
    Value first_value;
    Value second_value;
    if (!get_lvalue(&first, &first_value)) return FLOW_ERROR;
    if (!get_lvalue(&second, &second_value)) {
        val_free(&first_value);
        return FLOW_ERROR;
    }
    int ok = set_lvalue(&first, &second_value) && set_lvalue(&second, &first_value);
    val_free(&first_value);
    val_free(&second_value);
    return ok ? FLOW_NEXT : FLOW_ERROR;
}

static Flow exec_statement(const char **pp) {
    skip_spaces(pp);
    const char *start = *pp;
    if (*start == '\0' || *start == ':') return FLOW_NEXT;
    if (*start == '\'') {
        *pp = find_line_end(start);
        return FLOW_NEXT;
    }
    if (*start == '?') {
        (*pp)++;
        return stmt_print(pp);
    }
    if (isalpha((unsigned char)*start) && assignment_lookahead(start)) {
        return do_assignment(pp);
    }
    if (consume_word(pp, "REM")) {
        *pp = find_line_end(*pp);
        return FLOW_NEXT;
    }
    if (consume_word(pp, "PRINT")) return stmt_print(pp);
    if (peek_word(*pp, "LINE")) {
        const char *save = *pp;
        consume_word(pp, "LINE");
        if (consume_word(pp, "INPUT")) return stmt_input(pp, 1);
        *pp = save;
    }
    if (consume_word(pp, "INPUT")) return stmt_input(pp, 0);
    if (consume_word(pp, "LET")) return do_assignment(pp);
    if (consume_word(pp, "IF")) return stmt_if(pp);
    if (consume_word(pp, "FOR")) return stmt_for(pp);
    if (consume_word(pp, "NEXT")) return stmt_next(pp);
    if (peek_word(*pp, "WHILE")) {
        const char *while_start = *pp;
        consume_word(pp, "WHILE");
        return stmt_while(pp, while_start);
    }
    if (consume_word(pp, "WEND")) {
        if (nframes == 0 || stack_frames[nframes - 1].type != FRAME_WHILE) {
            set_error("WEND without WHILE");
            return FLOW_ERROR;
        }
        Frame frame = stack_frames[nframes - 1];
        pc_line = frame.line;
        pc_pos = frame.pos;
        return FLOW_JUMP;
    }
    if (consume_word(pp, "GOTO")) {
        int target;
        if (!parse_line_number(pp, &target)) return FLOW_ERROR;
        return jump_to_line(target);
    }
    if (consume_word(pp, "GOSUB")) return stmt_gosub(pp);
    if (consume_word(pp, "RETURN")) {
        if (nframes == 0 || stack_frames[nframes - 1].type != FRAME_GOSUB) {
            set_error("RETURN without GOSUB");
            return FLOW_ERROR;
        }
        Frame frame = stack_frames[--nframes];
        pc_line = frame.line;
        pc_pos = frame.pos;
        return FLOW_JUMP;
    }
    if (consume_word(pp, "ON")) return stmt_on(pp);
    if (consume_word(pp, "DIM")) return stmt_dim(pp);
    if (consume_word(pp, "READ")) return stmt_read(pp);
    if (consume_word(pp, "DATA")) {
        *pp = find_line_end(*pp);
        return FLOW_NEXT;
    }
    if (consume_word(pp, "RESTORE")) {
        if (!data_ready) collect_data();
        skip_spaces(pp);
        if (isdigit((unsigned char)**pp)) {
            int target;
            if (!parse_line_number(pp, &target)) return FLOW_ERROR;
            data_pos = ndata;
            for (int i = 0; i < ndata; i++) {
                if (data_items[i].line_number >= target) {
                    data_pos = i;
                    break;
                }
            }
        } else {
            data_pos = 0;
        }
        return FLOW_NEXT;
    }
    if (consume_word(pp, "RANDOMIZE")) {
        skip_spaces(pp);
        if (at_line_end(*pp) || at_else(*pp)) {
            rng_seed((unsigned long long)time(NULL) ^ ((unsigned long long)getpid() << 32));
        } else {
            Value value;
            if (!parse_expr(pp, &value)) return FLOW_ERROR;
            double num;
            int ok = need_num(&value, &num);
            val_free(&value);
            if (!ok) return FLOW_ERROR;
            unsigned long long bits;
            memcpy(&bits, &num, sizeof(bits));
            rng_seed(bits);
        }
        return FLOW_NEXT;
    }
    if (consume_word(pp, "CLS")) {
        out_text("\033[2J\033[H");
        print_col = 0;
        return FLOW_NEXT;
    }
    if (consume_word(pp, "SWAP")) return stmt_swap(pp);
    if (consume_word(pp, "END")) {
        cont_valid = 0;
        return FLOW_END;
    }
    if (consume_word(pp, "STOP")) {
        char buf[64];
        int line = current_line_number();
        if (line > 0) snprintf(buf, sizeof(buf), "Break in line %d\n", line);
        else snprintf(buf, sizeof(buf), "Break\n");
        out_text(buf);
        return FLOW_STOP;
    }
    if (at_else(*pp)) {
        *pp = find_line_end(*pp);
        return FLOW_NEXT;
    }
    static const char *direct_only[] = {
        "RUN", "LIST", "NEW", "LOAD", "SAVE", "BYE", "QUIT", "SYSTEM", "EXIT", "HELP", "CONT", NULL
    };
    for (int i = 0; direct_only[i]; i++) {
        if (peek_word(*pp, direct_only[i])) {
            set_error("%s is only available in direct mode", direct_only[i]);
            return FLOW_ERROR;
        }
    }
    if (isalpha((unsigned char)*start)) {
        char name[MAX_NAME + 1];
        int is_str;
        const char *temp = start;
        clear_error();
        if (parse_name(&temp, name, &is_str)) {
            set_error("Unknown statement %s%s", name, is_str ? "$" : "");
        } else {
            clear_error();
            set_error("Syntax error");
        }
    } else {
        set_error("Syntax error");
    }
    return FLOW_ERROR;
}

static void free_data_items(void) {
    for (int i = 0; i < ndata; i++) free(data_items[i].text);
    free(data_items);
    data_items = NULL;
    ndata = 0;
    data_cap = 0;
    data_pos = 0;
    data_ready = 0;
}

static void clear_runtime(void) {
    for (int i = 0; i < nvars; i++) {
        free(vars[i].name);
        free(vars[i].str);
    }
    free(vars);
    vars = NULL;
    nvars = 0;
    vars_cap = 0;
    for (int i = 0; i < narrays; i++) {
        free(arrays[i].name);
        free(arrays[i].nums);
        if (arrays[i].strs) {
            int count = array_element_count(&arrays[i]);
            for (int j = 0; j < count; j++) free(arrays[i].strs[j]);
            free(arrays[i].strs);
        }
    }
    free(arrays);
    arrays = NULL;
    narrays = 0;
    arrays_cap = 0;
    free(stack_frames);
    stack_frames = NULL;
    nframes = 0;
    frames_cap = 0;
    free_data_items();
    cont_valid = 0;
    break_flag = 0;
    find_var("PI", 0, 1)->num = PI_VALUE;
    find_var("TRUE", 0, 1)->num = -1;
    find_var("FALSE", 0, 1)->num = 0;
}

static void add_data_item(char *text, int quoted, int line_number) {
    if (ndata == data_cap) {
        data_cap = data_cap ? data_cap * 2 : 32;
        data_items = xrealloc(data_items, sizeof(DataItem) * (size_t)data_cap);
    }
    data_items[ndata].text = text;
    data_items[ndata].quoted = quoted;
    data_items[ndata].line_number = line_number;
    ndata++;
}

static void collect_data(void) {
    free_data_items();
    for (int line = 0; line < nprog; line++) {
        const char *text = prog[line].text;
        const char *p = text;
        while (*p) {
            if (*p == '"') {
                p++;
                while (*p && *p != '"') {
                    if (*p == '\\' && p[1]) p++;
                    p++;
                }
                if (*p == '"') p++;
                continue;
            }
            int boundary = p == text || !(isalnum((unsigned char)p[-1]) || p[-1] == '_' || p[-1] == '$');
            if (boundary && (peek_word_strict(p, "REM") || *p == '\'')) break;
            if (boundary && peek_word_strict(p, "DATA")) {
                p += 4;
                skip_spaces(&p);
                if (*p) {
                    for (;;) {
                        skip_spaces(&p);
                        char *item;
                        int quoted = 0;
                        if (*p == '"') {
                            clear_error();
                            if (!parse_string_literal(&p, &item)) {
                                clear_error();
                                item = dup_str("");
                                p = find_line_end(p);
                            }
                            quoted = 1;
                        } else {
                            const char *start = p;
                            while (*p && *p != ',') p++;
                            const char *end = p;
                            while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
                            item = dup_range(start, (size_t)(end - start));
                        }
                        add_data_item(item, quoted, prog[line].number);
                        skip_spaces(&p);
                        if (*p == ',') {
                            p++;
                            continue;
                        }
                        break;
                    }
                }
                break;
            }
            p++;
        }
    }
    data_pos = 0;
    data_ready = 1;
}

static int compare_prog_lines(const void *a, const void *b) {
    const ProgLine *left = a;
    const ProgLine *right = b;
    if (left->number != right->number) return left->number < right->number ? -1 : 1;
    if (left->seq != right->seq) return left->seq < right->seq ? -1 : 1;
    return 0;
}

static int find_line_index(int number) {
    int lo = 0;
    int hi = nprog - 1;
    int found = -1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (prog[mid].number == number) {
            found = mid;
            hi = mid - 1;
        } else if (prog[mid].number < number) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return found;
}

static void free_program(void) {
    for (int i = 0; i < nprog; i++) free(prog[i].text);
    free(prog);
    prog = NULL;
    nprog = 0;
    prog_cap = 0;
}

static void append_prog_line(int number, int implicit, const char *text) {
    if (nprog == prog_cap) {
        prog_cap = prog_cap ? prog_cap * 2 : 64;
        prog = xrealloc(prog, sizeof(ProgLine) * (size_t)prog_cap);
    }
    prog[nprog].number = number;
    prog[nprog].implicit = implicit;
    prog[nprog].seq = prog_seq++;
    prog[nprog].text = dup_str(text);
    nprog++;
}

static void insert_program_line(int number, const char *text) {
    for (int i = 0; i < nprog; i++) {
        if (prog[i].number == number) {
            free(prog[i].text);
            prog[i].text = dup_str(text);
            prog[i].implicit = 0;
            return;
        }
    }
    append_prog_line(number, 0, text);
    qsort(prog, (size_t)nprog, sizeof(ProgLine), compare_prog_lines);
}

static void delete_program_line(int number) {
    for (int i = 0; i < nprog; i++) {
        if (prog[i].number == number) {
            free(prog[i].text);
            for (int j = i + 1; j < nprog; j++) prog[j - 1] = prog[j];
            nprog--;
            return;
        }
    }
}

static int load_program_stream(FILE *stream) {
    pc_line = -1;
    ProgLine *lines = NULL;
    int count = 0;
    int cap = 0;
    long seq = 0;
    int last_number = 0;
    char *raw;
    while ((raw = read_line(stream)) != NULL) {
        const char *p = raw;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') {
            free(raw);
            continue;
        }
        int number;
        int implicit;
        const char *text;
        if (isdigit((unsigned char)*p)) {
            long value = 0;
            while (isdigit((unsigned char)*p)) {
                value = value * 10 + (*p - '0');
                if (value > 999999) {
                    free(raw);
                    for (int i = 0; i < count; i++) free(lines[i].text);
                    free(lines);
                    set_error("Line number too large");
                    return 0;
                }
                p++;
            }
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '\0') {
                free(raw);
                continue;
            }
            number = (int)value;
            implicit = 0;
            text = p;
        } else {
            number = last_number > 0 ? last_number + 1 : 1;
            for (;;) {
                int taken = 0;
                for (int i = 0; i < count; i++) {
                    if (lines[i].number == number) taken = 1;
                }
                if (!taken) break;
                number++;
            }
            implicit = 1;
            text = p;
        }
        if (strlen(text) > MAX_LINE_TEXT) {
            free(raw);
            for (int i = 0; i < count; i++) free(lines[i].text);
            free(lines);
            set_error("Program line too long");
            return 0;
        }
        int replaced = 0;
        if (!implicit) {
            for (int i = 0; i < count; i++) {
                if (lines[i].number == number) {
                    free(lines[i].text);
                    lines[i].text = dup_str(text);
                    lines[i].implicit = 0;
                    replaced = 1;
                    break;
                }
            }
        }
        if (!replaced) {
            if (count == cap) {
                cap = cap ? cap * 2 : 64;
                lines = xrealloc(lines, sizeof(ProgLine) * (size_t)cap);
            }
            lines[count].number = number;
            lines[count].implicit = implicit;
            lines[count].seq = seq++;
            lines[count].text = dup_str(text);
            count++;
        }
        last_number = number;
        free(raw);
    }
    qsort(lines, (size_t)count, sizeof(ProgLine), compare_prog_lines);
    free_program();
    prog = lines;
    nprog = count;
    prog_cap = cap;
    prog_seq = seq;
    clear_runtime();
    return 1;
}

static int load_program_file(const char *path) {
    pc_line = -1;
    FILE *stream = fopen(path, "r");
    if (!stream) {
        set_error("Cannot open file '%s'", path);
        return 0;
    }
    int ok = load_program_stream(stream);
    fclose(stream);
    return ok;
}

static int save_program_file(const char *path) {
    pc_line = -1;
    FILE *stream = fopen(path, "w");
    if (!stream) {
        set_error("Cannot create file '%s'", path);
        return 0;
    }
    for (int i = 0; i < nprog; i++) {
        fprintf(stream, "%d %s\n", prog[i].number, prog[i].text);
    }
    if (fclose(stream) != 0) {
        set_error("Cannot write file '%s'", path);
        return 0;
    }
    return 1;
}

static void list_program(int start, int end) {
    for (int i = 0; i < nprog; i++) {
        if (prog[i].number >= start && prog[i].number <= end) {
            printf("%d %s\n", prog[i].number, prog[i].text);
        }
    }
    print_col = 0;
}

static Flow run_loop(void) {
    signal(SIGINT, on_break_signal);
    break_flag = 0;
    for (;;) {
        if (break_flag) {
            break_flag = 0;
            char buf[64];
            int line = current_line_number();
            if (line > 0) snprintf(buf, sizeof(buf), "Break in line %d\n", line);
            else snprintf(buf, sizeof(buf), "Break\n");
            out_text(buf);
            cont_line = pc_line;
            cont_pos = pc_pos;
            cont_valid = 1;
            return FLOW_BREAK;
        }
        if (pc_line == -2) {
            skip_spaces(&pc_pos);
            while (*pc_pos == ':') {
                pc_pos++;
                skip_spaces(&pc_pos);
            }
            if (*pc_pos == '\0') {
                cont_valid = 0;
                return FLOW_END;
            }
        } else if (pc_line < 0 || pc_line >= nprog) {
            cont_valid = 0;
            return FLOW_END;
        } else {
            skip_spaces(&pc_pos);
            while (*pc_pos == ':') {
                pc_pos++;
                skip_spaces(&pc_pos);
            }
            if (*pc_pos == '\0') {
                pc_line++;
                if (pc_line < nprog) pc_pos = prog[pc_line].text;
                continue;
            }
        }
        Flow flow = exec_statement(&pc_pos);
        if (flow == FLOW_NEXT || flow == FLOW_JUMP) continue;
        if (flow == FLOW_STOP) {
            cont_line = pc_line;
            cont_pos = pc_pos;
            cont_valid = 1;
            return FLOW_STOP;
        }
        if (flow == FLOW_END) cont_valid = 0;
        return flow;
    }
}

static void load_config(void) {
    const char *path = getenv("JAPBASIC_CONF");
    if (!path || !path[0]) path = "/etc/japbasic/japbasic.conf";
    FILE *stream = fopen(path, "r");
    if (!stream) return;
    char *line;
    while ((line = read_line(stream)) != NULL) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p && *p != '#') {
            char *equals = strchr(p, '=');
            if (equals) {
                *equals = '\0';
                char *key_end = equals;
                while (key_end > p && (key_end[-1] == ' ' || key_end[-1] == '\t')) *--key_end = '\0';
                char *value = equals + 1;
                while (*value == ' ' || *value == '\t') value++;
                char *value_end = value + strlen(value);
                while (value_end > value && (value_end[-1] == ' ' || value_end[-1] == '\t')) *--value_end = '\0';
                if (strcmp(p, "prompt") == 0 && value[0]) {
                    snprintf(config_prompt, sizeof(config_prompt), "%s", value);
                    size_t len = strlen(config_prompt);
                    if (len > 0 && config_prompt[len - 1] != ' ' && len + 2 < sizeof(config_prompt)) {
                        config_prompt[len] = ' ';
                        config_prompt[len + 1] = '\0';
                    }
                } else if (strcmp(p, "banner") == 0) {
                    config_banner = !(strcmp(value, "0") == 0 || strcmp(value, "off") == 0 ||
                                      strcmp(value, "no") == 0);
                }
            }
        }
        free(line);
    }
    fclose(stream);
}

static void print_help(void) {
    fputs(
        "JapBasic " JAPBASIC_VERSION " commands:\n"
        "  RUN [line]        run the program\n"
        "  LIST [a[-b]]      list program lines\n"
        "  NEW               clear program and variables\n"
        "  LOAD \"file\"       load a program\n"
        "  SAVE \"file\"       save the program\n"
        "  CONT              continue after STOP or Ctrl-C\n"
        "  HELP              show this help\n"
        "  BYE               exit (also QUIT, SYSTEM, EXIT)\n"
        "  10 PRINT \"Hi\"     enter or replace a program line\n"
        "  10                delete program line 10\n"
        "Statements:\n"
        "  PRINT (?), INPUT, LINE INPUT, LET, IF/THEN/ELSE, FOR/NEXT/STEP,\n"
        "  WHILE/WEND, GOTO, GOSUB/RETURN, ON GOTO/GOSUB, DIM, DATA/READ/RESTORE,\n"
        "  REM, END, STOP, RANDOMIZE, CLS, SWAP\n"
        "Functions:\n"
        "  ABS INT FIX SGN SQR RND SIN COS TAN ATN LOG EXP ROUND TIMER\n"
        "  LEN ASC VAL INSTR TAB SPC\n"
        "  LEFT$ RIGHT$ MID$ CHR$ STR$ STRING$ SPACE$ UPPER$ LOWER$\n"
        "Variables: numbers, strings with $, arrays with DIM A(10) or DIM A(3,4).\n"
        "Comparisons return -1 for true and 0 for false. PI, TRUE and FALSE are preset.\n",
        stdout);
    print_col = 0;
}

static void print_usage(FILE *stream) {
    fprintf(stream,
            "Usage: japbasic [file.bas]\n"
            "       japbasic --help\n"
            "       japbasic --version\n"
            "With no file, japbasic starts the interactive interpreter.\n");
}

static int parse_filename_arg(const char *p, char **out) {
    skip_spaces(&p);
    if (*p == '"') {
        if (!parse_string_literal(&p, out)) return 0;
    } else {
        const char *start = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (p == start) {
            set_error("File name expected");
            return 0;
        }
        *out = dup_range(start, (size_t)(p - start));
    }
    skip_spaces(&p);
    if (*p) {
        free(*out);
        *out = NULL;
        set_error("Unexpected text after file name");
        return 0;
    }
    return 1;
}

static int run_interactive(void) {
    load_config();
    if (config_banner) {
        printf("JapBasic %s\n", JAPBASIC_VERSION);
        printf("Type HELP for commands, BYE to exit.\n");
    }
    for (;;) {
        pc_line = -1;
        clear_error();
        fputs(config_prompt, stdout);
        fflush(stdout);
        char *line = read_line(stdin);
        if (!line) {
            printf("\n");
            return 0;
        }
        const char *p = line;
        skip_spaces(&p);
        if (*p == '\0') {
            free(line);
            continue;
        }
        if (isdigit((unsigned char)*p)) {
            long value = 0;
            while (isdigit((unsigned char)*p)) {
                value = value * 10 + (*p - '0');
                if (value > 999999) break;
                p++;
            }
            if (value > 999999) {
                fprintf(stderr, "Error: line number too large\n");
                free(line);
                continue;
            }
            skip_spaces(&p);
            if (*p == '\0') delete_program_line((int)value);
            else insert_program_line((int)value, p);
            cont_valid = 0;
            data_ready = 0;
            nframes = 0;
            free(line);
            continue;
        }
        char word[MAX_NAME + 1];
        int word_len = 0;
        const char *word_end = p;
        while (isalpha((unsigned char)*word_end) && word_len < MAX_NAME) {
            word[word_len++] = (char)toupper((unsigned char)*word_end);
            word_end++;
        }
        word[word_len] = '\0';
        int is_command = word_len > 0 && *word_end != '=' && *word_end != '$' && *word_end != '(' &&
                         !isalnum((unsigned char)*word_end) && *word_end != '_';
        const char *args = word_end;
        if (is_command && (strcmp(word, "BYE") == 0 || strcmp(word, "QUIT") == 0 ||
                           strcmp(word, "SYSTEM") == 0 || strcmp(word, "EXIT") == 0)) {
            free(line);
            return 0;
        }
        if (is_command && strcmp(word, "HELP") == 0) {
            print_help();
            free(line);
            continue;
        }
        if (is_command && strcmp(word, "NEW") == 0) {
            free_program();
            clear_runtime();
            free(line);
            continue;
        }
        if (is_command && strcmp(word, "LIST") == 0) {
            const char *q = args;
            skip_spaces(&q);
            int start = 0;
            int end = 999999;
            if (*q == '-') {
                q++;
                skip_spaces(&q);
                if (isdigit((unsigned char)*q)) {
                    end = 0;
                    while (isdigit((unsigned char)*q)) end = end * 10 + (*q++ - '0');
                }
            } else if (isdigit((unsigned char)*q)) {
                start = 0;
                while (isdigit((unsigned char)*q)) start = start * 10 + (*q++ - '0');
                skip_spaces(&q);
                if (*q == '-' || *q == ',') {
                    q++;
                    skip_spaces(&q);
                    if (isdigit((unsigned char)*q)) {
                        end = 0;
                        while (isdigit((unsigned char)*q)) end = end * 10 + (*q++ - '0');
                    }
                } else {
                    end = start;
                }
            }
            list_program(start, end);
            free(line);
            continue;
        }
        if (is_command && strcmp(word, "RUN") == 0) {
            const char *q = args;
            skip_spaces(&q);
            int start_line = -1;
            if (isdigit((unsigned char)*q)) {
                start_line = 0;
                while (isdigit((unsigned char)*q)) start_line = start_line * 10 + (*q++ - '0');
            }
            clear_runtime();
            collect_data();
            if (start_line >= 0) {
                int index = find_line_index(start_line);
                if (index < 0) {
                    fprintf(stderr, "Error: undefined line %d\n", start_line);
                    free(line);
                    continue;
                }
                pc_line = index;
                pc_pos = prog[index].text;
            } else {
                pc_line = 0;
                pc_pos = nprog > 0 ? prog[0].text : "";
            }
            Flow flow = run_loop();
            if (flow == FLOW_ERROR) {
                print_error();
                cont_valid = 0;
            }
            free(line);
            continue;
        }
        if (is_command && strcmp(word, "CONT") == 0) {
            if (!cont_valid) {
                fprintf(stderr, "Error: cannot continue\n");
            } else {
                pc_line = cont_line;
                pc_pos = cont_pos;
                Flow flow = run_loop();
                if (flow == FLOW_ERROR) {
                    print_error();
                    cont_valid = 0;
                }
            }
            free(line);
            continue;
        }
        if (is_command && (strcmp(word, "LOAD") == 0 || strcmp(word, "SAVE") == 0)) {
            char *path = NULL;
            if (!parse_filename_arg(args, &path)) {
                print_error();
                free(line);
                continue;
            }
            int ok = strcmp(word, "LOAD") == 0 ? load_program_file(path) : save_program_file(path);
            if (!ok) print_error();
            free(path);
            free(line);
            continue;
        }
        if (cont_valid && cont_line == -2) cont_valid = 0;
        for (int i = 0; i < nframes; i++) {
            if (stack_frames[i].line == -2) {
                nframes = 0;
                break;
            }
        }
        free(direct_buffer);
        direct_buffer = dup_str(line);
        pc_line = -2;
        pc_pos = direct_buffer;
        Flow flow = run_loop();
        if (flow == FLOW_ERROR) {
            print_error();
            cont_valid = 0;
        }
        free(line);
    }
}

int main(int argc, char **argv) {
    rng_seed((unsigned long long)time(NULL) ^ ((unsigned long long)getpid() << 32));
    clear_runtime();
    pc_line = -1;
    pc_pos = "";
    if (argc == 1) return run_interactive();
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        print_usage(stdout);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("japbasic %s\n", JAPBASIC_VERSION);
        return 0;
    }
    if (argc != 2) {
        print_usage(stderr);
        return 2;
    }
    int loaded;
    if (strcmp(argv[1], "-") == 0) loaded = load_program_stream(stdin);
    else loaded = load_program_file(argv[1]);
    if (!loaded) {
        print_error();
        return 1;
    }
    collect_data();
    pc_line = 0;
    pc_pos = nprog > 0 ? prog[0].text : "";
    Flow flow = run_loop();
    if (flow == FLOW_ERROR) {
        print_error();
        return 1;
    }
    if (flow == FLOW_BREAK) return 130;
    return 0;
}
