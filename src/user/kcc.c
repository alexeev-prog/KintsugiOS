/* KCC — Kintsugi C Compiler (foothold / stage 0)
 *
 * This is not a production compiler. It is the smallest useful vertical slice
 * of one: lexer -> recursive-descent parser -> x86-32 code emitter. It exists
 * so the OS has a *place* to grow a self-hosting toolchain: every stage has a
 * clean interface, bounded buffers and no dependency on a host libc.
 *
 * Accepted subset (C89-flavoured, enough to compile its own test cases):
 *
 *   int main() { int a = 2; int b = 3; if (a < b) return a + b; return 0; }
 *
 *   - one function named main, int locals with optional initialisers
 *   - assignment, return, if/else, while, nested blocks
 *   - integer expressions: + - * / == < parentheses, literals, variables
 *
 * Output is a flat 32-bit x86 code buffer printed as hex (and optionally
 * written to /KCC.OUT). A later stage will wrap it in the kernel ELF ABI.
 *
 * Design notes: LL(1) grammar, no backtracking, no heap (fixed arenas),
 * O(n) lexing and O(1) per emitted byte. Code generation uses the x86 stack
 * as the expression stack; locals live at [ebp - 4*(index+1)].
 */

#include "runtime.h"

typedef unsigned char u8;

static int is_ident_start(int c);
static int is_ident_part(int c);
static void put32(u8* p, u32 value);
static void emit_dup_top(void);

#define SOURCE_MAX 49152u
#define CODE_MAX 65536u
#define LOCALS_MAX 128
#define PATCH_MAX 4096

/* ------------------------------------------------------------------ lexer */

typedef enum {
    TK_EOF = 0,
    TK_NUM,
    TK_IDENT,
    TK_INT,
    TK_RETURN,
    TK_IF,
    TK_ELSE,
    TK_WHILE,
    TK_FOR,
    TK_CHAR,
    TK_VOID,
    TK_LONG,
    TK_SHORT,
    TK_UNSIGNED,
    TK_SIGNED,
    TK_CONST,
    TK_VOLATILE,
    TK_STRUCT,
    TK_UNION,
    TK_ENUM,
    TK_STATIC,
    TK_EXTERN,
    TK_TYPEDEF,
    TK_SIZEOF,
    TK_STRING,
    TK_PLUS,
    TK_MINUS,
    TK_STAR,
    TK_SLASH,
    TK_PERCENT,
    TK_NOT,
    TK_ASSIGN,
    TK_EQ,
    TK_NE,
    TK_LT,
    TK_LE,
    TK_GT,
    TK_GE,
    TK_AMP,
    TK_INC,
    TK_DEC,
    TK_LPAREN,
    TK_RPAREN,
    TK_LBRACE,
    TK_RBRACE,
    TK_LBRACK,
    TK_RBRACK,
    TK_SEMI,
    TK_COMMA,
    TK_DOT,
    TK_ARROW,
    TK_COLON,
    TK_ELLIPSIS,
    TK_TILDE,
    TK_BITOR,
    TK_XOR,
    TK_LSHIFT,
    TK_RSHIFT,
    TK_PLUS_ASSIGN,
    TK_MINUS_ASSIGN,
    TK_STAR_ASSIGN,
    TK_SLASH_ASSIGN,
    TK_PERCENT_ASSIGN,
    TK_ANDAND,
    TK_OROR,
    TK_BREAK,
    TK_CONTINUE,
    TK_DO,
    TK_SWITCH,
    TK_CASE,
    TK_DEFAULT,
    TK_GOTO
} token_kind;

typedef struct {
    token_kind kind;
    int value;
    int line;
    char text[128];
} token;

/* Line tracking turns "unknown identifier" into a message the user can act
 * on. The compiler reports the first error and stops, like a small tcc. */
static int compile_error;
static int current_line = 1;
static char source[SOURCE_MAX];
static u32 source_length, source_cursor;

static void kcc_error_name(const char* prefix, const char* name) {
    if (compile_error) {
        return;
    }
    compile_error = 1;
    char buffer[128];
    int n = snprintf(buffer, sizeof(buffer), "kcc: line %d: %s '%s'\n", current_line, prefix, name);
    if (n > 0) {
        write(2, buffer, (u32)n);
    }
}

static void kcc_error(const char* message) {
    if (compile_error) {
        return;
    }
    compile_error = 1;
    char buffer[128];
    int n = snprintf(buffer, sizeof(buffer), "kcc: line %d: %s\n", current_line, message);
    if (n > 0) {
        write(2, buffer, (u32)n);
    }
}

/* ------------------------------------------------------------ preprocessor
 *
 * KCC used to read one flat .c file. A compiler without headers is a toy:
 * every prototype had to be repeated by hand and there was no way to share
 * declarations between translation units. The preprocessor below is small on
 * purpose (object-like macros, include guards, conditional blocks) but it is
 * a real one: it reads files from the filesystem, resolves quoted includes
 * relative to the including file and angle includes from /include, and keeps
 * a macro table. Standard headers are built in so the compiler still works
 * on a machine where /include has not been populated yet.
 */
#define PP_MAX 131072u
#define PP_INCLUDE_MAX 16384u
#define PP_MACROS_MAX 64
#define PP_DEPTH_MAX 8
#define PP_INCLUDE_DIRS 8

static char pp_output[PP_MAX];
static u32 pp_output_length;
static int pp_failed;
static char pp_directory[128];
static char pp_file_name[128];
static char pp_include_stack[PP_DEPTH_MAX][PP_INCLUDE_MAX];

typedef struct {
    char name[32];
    char value[96];
    char params[8][16];
    int param_count;
    int function_like;
} pp_macro_t;

static pp_macro_t pp_macros[PP_MACROS_MAX];
static int pp_macro_count;
static char pp_include_dirs[PP_INCLUDE_DIRS][128];
static int pp_include_dir_count;

static int pp_cond[PP_DEPTH_MAX];
static int pp_cond_parent[PP_DEPTH_MAX];
static int pp_depth;

static const char pp_header_stdio[] =
    "int printf();\n"
    "int putchar(int c);\n"
    "int getchar();\n"
    "int puts(char *s);\n"
    "int fputs(char *s);\n";
static const char pp_header_stdlib[] = "int atoi(char *s);\n" "int abs(int v);\n";
static const char pp_header_string[] =
    "int strlen(char *s);\n"
    "int strcmp(char *a, char *b);\n"
    "int strncmp(char *a, char *b, int n);\n"
    "int strcpy(char *d, char *s);\n"
    "int strncpy(char *d, char *s, int n);\n"
    "int memset(char *p, int c, int n);\n"
    "int memcpy(char *d, char *s, int n);\n";
static const char pp_header_unistd[] =
    "int write(int fd, char *buf, int count);\n"
    "int read(int fd, char *buf, int count);\n"
    "int open(char *path, int flags);\n"
    "int close(int fd);\n"
    "int sleep(int seconds);\n"
    "void exit(int status);\n";
static const char pp_header_fcntl[] =
    "#define O_RDONLY 1\n"
    "#define O_WRONLY 2\n"
    "#define O_CREAT 8\n"
    "#define O_TRUNC 16\n";
static const char pp_header_stddef[] = "#define NULL 0\n" "typedef int size_t;\n" "typedef int ptrdiff_t;\n";
static const char pp_header_stdint[] =
    "#define INT_MAX 2147483647\n"
    "#define INT_MIN (-2147483647 - 1)\n"
    "typedef int int8_t;\n"
    "typedef int int16_t;\n"
    "typedef int int32_t;\n"
    "typedef int uint8_t;\n"
    "typedef int uint16_t;\n"
    "typedef int uint32_t;\n";
static const char pp_header_errno[] = "#define ENOENT 2\n" "#define EIO 5\n" "#define EINVAL 22\n";
static const char pp_header_stdarg[] = "typedef char *va_list;\n";
static const char pp_header_stdbool[] = "#define bool int\n" "#define true 1\n" "#define false 0\n";

static const char* pp_builtin_header(const char* name) {
    if (!strcmp(name, "stdio.h")) {
        return pp_header_stdio;
    }
    if (!strcmp(name, "stdlib.h")) {
        return pp_header_stdlib;
    }
    if (!strcmp(name, "string.h")) {
        return pp_header_string;
    }
    if (!strcmp(name, "unistd.h")) {
        return pp_header_unistd;
    }
    if (!strcmp(name, "fcntl.h")) {
        return pp_header_fcntl;
    }
    if (!strcmp(name, "stddef.h")) {
        return pp_header_stddef;
    }
    if (!strcmp(name, "stdint.h")) {
        return pp_header_stdint;
    }
    if (!strcmp(name, "errno.h")) {
        return pp_header_errno;
    }
    if (!strcmp(name, "stdarg.h")) {
        return pp_header_stdarg;
    }
    if (!strcmp(name, "stdbool.h")) {
        return pp_header_stdbool;
    }
    if (!strcmp(name, "sys/types.h")) {
        return "";
    }
    return 0;
}

static void pp_error(const char* message) {
    if (pp_failed) {
        return;
    }
    pp_failed = 1;
    char line[160];
    int n = snprintf(line, sizeof(line), "kcc: %s: %s\n", pp_file_name, message);
    if (n > 0) {
        write(2, line, (u32)n);
    }
}

static void pp_put(const char* text, u32 length) {
    if (pp_output_length + length >= PP_MAX) {
        pp_error("preprocessed source is too large");
        return;
    }
    memcpy(pp_output + pp_output_length, text, length);
    pp_output_length += length;
}

static int pp_read_file(const char* path, char* out, u32 capacity) {
    int fd = open(path, KOS_O_READ);
    if (fd < 0) {
        return 0;
    }
    u32 total = 0;
    while (total + 1 < capacity) {
        u32 remaining = capacity - total - 1;
        /* The kernel caps a single user read; asking for the whole 16 KiB
         * buffer returns nothing. Keep chunks small, like every other KOS
         * userspace reader. */
        u32 chunk = remaining > 2048 ? 2048 : remaining;
        int n = read(fd, out + total, chunk);
        if (n <= 0) {
            break;
        }
        total += (u32)n;
    }
    close(fd);
    out[total] = 0;
    return 1;
}

static void pp_set_directory(const char* path) {
    u32 length = strlen(path);
    u32 cut = 0;
    for (u32 i = 0; i < length; ++i) {
        if (path[i] == '/') {
            cut = i;
        }
    }
    if (cut >= sizeof(pp_directory)) {
        cut = sizeof(pp_directory) - 1;
    }
    memcpy(pp_directory, path, cut);
    pp_directory[cut] = 0;
    u32 name = cut ? cut + 1 : 0;
    strncpy(pp_file_name, path + name, sizeof(pp_file_name) - 1);
    pp_file_name[sizeof(pp_file_name) - 1] = 0;
}

static int pp_macro_find(const char* name) {
    for (int i = 0; i < pp_macro_count; ++i) {
        if (!strcmp(pp_macros[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static void pp_macro_define(const char* name, u32 name_length, const char* value) {
    if (!name_length || name_length >= sizeof(pp_macros[0].name)) {
        return;
    }
    char key[32];
    memcpy(key, name, name_length);
    key[name_length] = 0;
    int existing = pp_macro_find(key);
    if (existing >= 0) {
        strncpy(pp_macros[existing].value, value, sizeof(pp_macros[0].value) - 1);
        pp_macros[existing].value[sizeof(pp_macros[0].value) - 1] = 0;
        pp_macros[existing].function_like = 0;
        pp_macros[existing].param_count = 0;
        return;
    }
    if (pp_macro_count >= PP_MACROS_MAX) {
        pp_error("too many macros");
        return;
    }
    strncpy(pp_macros[pp_macro_count].name, key, sizeof(pp_macros[0].name) - 1);
    pp_macros[pp_macro_count].name[sizeof(pp_macros[0].name) - 1] = 0;
    strncpy(pp_macros[pp_macro_count].value, value, sizeof(pp_macros[0].value) - 1);
    pp_macros[pp_macro_count].value[sizeof(pp_macros[0].value) - 1] = 0;
    pp_macros[pp_macro_count].function_like = 0;
    pp_macros[pp_macro_count].param_count = 0;
    ++pp_macro_count;
}

static void pp_macro_define_function(
    const char* name, u32 name_length, char params[8][16], int param_count, const char* value) {
    if (!name_length || name_length >= sizeof(pp_macros[0].name)) {
        return;
    }
    char key[32];
    memcpy(key, name, name_length);
    key[name_length] = 0;
    int existing = pp_macro_find(key);
    if (existing < 0) {
        if (pp_macro_count >= PP_MACROS_MAX) {
            pp_error("too many macros");
            return;
        }
        existing = pp_macro_count++;
    }
    strncpy(pp_macros[existing].name, key, sizeof(pp_macros[0].name) - 1);
    pp_macros[existing].name[sizeof(pp_macros[0].name) - 1] = 0;
    strncpy(pp_macros[existing].value, value, sizeof(pp_macros[0].value) - 1);
    pp_macros[existing].value[sizeof(pp_macros[0].value) - 1] = 0;
    pp_macros[existing].function_like = 1;
    pp_macros[existing].param_count = param_count;
    for (int i = 0; i < param_count && i < 8; ++i) {
        strncpy(pp_macros[existing].params[i], params[i], sizeof(pp_macros[existing].params[0]) - 1);
        pp_macros[existing].params[i][sizeof(pp_macros[existing].params[0]) - 1] = 0;
    }
}

static void pp_macro_undef(const char* name, u32 name_length) {
    if (!name_length || name_length >= sizeof(pp_macros[0].name)) {
        return;
    }
    char key[32];
    memcpy(key, name, name_length);
    key[name_length] = 0;
    int found = pp_macro_find(key);
    if (found < 0) {
        return;
    }
    for (int i = found; i + 1 < pp_macro_count; ++i) {
        pp_macros[i] = pp_macros[i + 1];
    }
    --pp_macro_count;
}

static void pp_add_include_dir(const char* path) {
    if (!path || !path[0] || pp_include_dir_count >= PP_INCLUDE_DIRS) {
        return;
    }
    strncpy(pp_include_dirs[pp_include_dir_count], path, sizeof(pp_include_dirs[0]) - 1);
    pp_include_dirs[pp_include_dir_count][sizeof(pp_include_dirs[0]) - 1] = 0;
    ++pp_include_dir_count;
}

static int pp_ident_at(const char* text, u32 at, u32 length, char* name, u32 capacity) {
    if (at >= length || !is_ident_start((unsigned char)text[at])) {
        return 0;
    }
    u32 n = 0;
    while (at < length && is_ident_part((unsigned char)text[at])) {
        if (n + 1 < capacity) {
            name[n++] = text[at];
        }
        ++at;
    }
    name[n] = 0;
    return (int)n;
}

static int pp_macro_param(const pp_macro_t* macro, const char* name) {
    for (int i = 0; i < macro->param_count; ++i) {
        if (!strcmp(macro->params[i], name)) {
            return i;
        }
    }
    return -1;
}

static void pp_expand(const char* text, u32 length, char* out, u32 capacity, int depth) {
    u32 at = 0, used = 0;
    while (at < length && used + 1 < capacity) {
        char c = text[at];
        if (c == '"' || c == '\'') {
            char quote = c;
            out[used++] = text[at++];
            while (at < length && used + 1 < capacity) {
                char ch = text[at++];
                out[used++] = ch;
                if (ch == '\\' && at < length && used + 1 < capacity) {
                    out[used++] = text[at++];
                } else if (ch == quote) {
                    break;
                }
            }
            continue;
        }
        if (is_ident_start((unsigned char)c) && depth < 6) {
            char name[32];
            int n = pp_ident_at(text, at, length, name, sizeof(name));
            int macro = pp_macro_find(name);
            if (macro >= 0) {
                pp_macro_t* m = &pp_macros[macro];
                if (m->function_like) {
                    u32 p = at + (u32)n;
                    while (p < length && (text[p] == ' ' || text[p] == '\t')) {
                        ++p;
                    }
                    if (p >= length || text[p] != '(') {
                        out[used++] = text[at++];
                        continue;
                    }
                    ++p;
                    u32 starts[8] = { 0 };
                    u32 lens[8] = { 0 };
                    int argc = 0;
                    int nesting = 0;
                    u32 start = p;
                    for (; p < length; ++p) {
                        char ch = text[p];
                        if (ch == '"') {
                            ++p;
                            while (p < length && text[p] != '"') {
                                if (text[p] == '\\' && p + 1 < length) {
                                    ++p;
                                }
                                ++p;
                            }
                            continue;
                        }
                        if (ch == '(') {
                            ++nesting;
                        } else if (ch == ')') {
                            if (nesting == 0) {
                                if (argc < 8 && p > start) {
                                    starts[argc] = start;
                                    lens[argc] = p - start;
                                    ++argc;
                                }
                                break;
                            }
                            --nesting;
                        } else if (ch == ',' && nesting == 0) {
                            if (argc < 8) {
                                starts[argc] = start;
                                lens[argc] = p - start;
                                ++argc;
                            }
                            start = p + 1;
                        }
                    }
                    if (p >= length) {
                        out[used++] = text[at++];
                        continue;
                    }
                    char substituted[512];
                    u32 so = 0;
                    for (const char* q = m->value; *q && so + 1 < sizeof(substituted);) {
                        if (is_ident_start((unsigned char)*q)) {
                            char pname[32];
                            int pn = 0;
                            const char* r = q;
                            while (is_ident_part((unsigned char)*r) && pn + 1 < (int)sizeof(pname)) {
                                pname[pn++] = *r++;
                            }
                            pname[pn] = 0;
                            int pi = pp_macro_param(m, pname);
                            if (pi >= 0 && pi < argc) {
                                for (u32 k = 0; k < lens[pi] && so + 1 < sizeof(substituted); ++k) {
                                    substituted[so++] = text[starts[pi] + k];
                                }
                            } else {
                                for (int k = 0; k < pn && so + 1 < sizeof(substituted); ++k) {
                                    substituted[so++] = pname[k];
                                }
                            }
                            q = r;
                            continue;
                        }
                        substituted[so++] = *q++;
                    }
                    substituted[so] = 0;
                    pp_expand(substituted, so, out + used, capacity - used, depth + 1);
                    used = strlen(out);
                    at = p + 1;
                    continue;
                }
                pp_expand(m->value, strlen(m->value), out + used, capacity - used, depth + 1);
                used = strlen(out);
                at += (u32)n;
                continue;
            }
        }
        out[used++] = text[at++];
    }
    out[used] = 0;
}

static int pp_active(void) {
    return !pp_depth || pp_cond[pp_depth - 1];
}

static void pp_process(const char* text, u32 length, int depth);

static void pp_include(const char* name, int quoted, int depth) {
    if (depth >= PP_DEPTH_MAX) {
        pp_error("include nesting is too deep");
        return;
    }
    const char* builtin = pp_builtin_header(name);
    if (builtin) {
        pp_process(builtin, strlen(builtin), depth + 1);
        return;
    }
    char path[256];
    char* buffer = pp_include_stack[depth];
    if (quoted && pp_directory[0]) {
        u32 n = snprintf(path, sizeof(path), "%s/%s", pp_directory, name);
        if (n > 0 && (u32)n < sizeof(path) && pp_read_file(path, buffer, PP_INCLUDE_MAX)) {
            char saved[128];
            memcpy(saved, pp_directory, sizeof(saved));
            pp_set_directory(path);
            pp_process(buffer, strlen(buffer), depth + 1);
            memcpy(pp_directory, saved, sizeof(saved));
            return;
        }
    }
    for (int i = 0; i < pp_include_dir_count; ++i) {
        u32 n = snprintf(path, sizeof(path), "%s/%s", pp_include_dirs[i], name);
        if (n > 0 && (u32)n < sizeof(path) && pp_read_file(path, buffer, PP_INCLUDE_MAX)) {
            char saved[128];
            memcpy(saved, pp_directory, sizeof(saved));
            pp_set_directory(path);
            pp_process(buffer, strlen(buffer), depth + 1);
            memcpy(pp_directory, saved, sizeof(saved));
            return;
        }
    }
    u32 n = snprintf(path, sizeof(path), "/include/%s", name);
    if (n > 0 && (u32)n < sizeof(path) && pp_read_file(path, buffer, PP_INCLUDE_MAX)) {
        char saved[128];
        memcpy(saved, pp_directory, sizeof(saved));
        pp_set_directory(path);
        pp_process(buffer, strlen(buffer), depth + 1);
        memcpy(pp_directory, saved, sizeof(saved));
        return;
    }
    if (pp_read_file(name, buffer, PP_INCLUDE_MAX)) {
        char saved[128];
        memcpy(saved, pp_directory, sizeof(saved));
        pp_set_directory(name);
        pp_process(buffer, strlen(buffer), depth + 1);
        memcpy(pp_directory, saved, sizeof(saved));
        return;
    }
    pp_error("cannot find include file");
}

static int pp_condition_value(const char* text) {
    while (*text == ' ' || *text == '\t') {
        ++text;
    }
    if (!*text) {
        return 0;
    }
    if (text[0] == '0' && !text[1]) {
        return 0;
    }
    if (text[0] == '1' && !text[1]) {
        return 1;
    }
    if (!strncmp(text, "defined", 7)) {
        const char* p = text + 7;
        while (*p == ' ' || *p == '(') {
            ++p;
        }
        char name[32];
        u32 n = 0;
        while (*p && *p != ')' && *p != ' ' && n + 1 < sizeof(name)) {
            name[n++] = *p++;
        }
        name[n] = 0;
        return pp_macro_find(name) >= 0;
    }
    if (*text == '!') {
        return !pp_condition_value(text + 1);
    }
    char name[32];
    u32 n = 0;
    while (*text && *text != ' ' && *text != ')' && n + 1 < sizeof(name)) {
        name[n++] = *text++;
    }
    name[n] = 0;
    int macro = pp_macro_find(name);
    return macro >= 0 ? (atoi(pp_macros[macro].value) != 0) : 0;
}

static void pp_process(const char* text, u32 length, int depth) {
    u32 at = 0;
    while (at < length) {
        char line[192];
        u32 n = 0;
        while (at < length && text[at] != '\n') {
            if (n + 1 < sizeof(line)) {
                line[n++] = text[at];
            }
            ++at;
        }
        line[n] = 0;
        if (at < length) {
            ++at;
        }
        u32 start = 0;
        while (line[start] == ' ' || line[start] == '\t') {
            ++start;
        }
        if (line[start] == '#') {
            char* directive = line + start + 1;
            while (*directive == ' ' || *directive == '\t') {
                ++directive;
            }
            if (!strncmp(directive, "include", 7)) {
                char* p = directive + 7;
                while (*p == ' ' || *p == '\t') {
                    ++p;
                }
                if (*p == '"' || *p == '<') {
                    char close = *p == '"' ? '"' : '>';
                    ++p;
                    char name[128];
                    u32 m = 0;
                    while (*p && *p != close && m + 1 < sizeof(name)) {
                        name[m++] = *p++;
                    }
                    name[m] = 0;
                    if (pp_active()) {
                        pp_include(name, close == '"', depth);
                    }
                }
                continue;
            }
            if (!strncmp(directive, "define", 6)) {
                char* p = directive + 6;
                while (*p == ' ' || *p == '\t') {
                    ++p;
                }
                char* name = p;
                while (*p && *p != ' ' && *p != '\t' && *p != '(') {
                    ++p;
                }
                u32 name_length = (u32)(p - name);
                if (*p == '(') {
                    ++p;
                    char params[8][16];
                    int param_count = 0;
                    memset(params, 0, sizeof(params));
                    while (*p) {
                        while (*p == ' ' || *p == '\t') {
                            ++p;
                        }
                        if (*p == ')') {
                            ++p;
                            break;
                        }
                        if (param_count < 8 && is_ident_start((unsigned char)*p)) {
                            int n = 0;
                            while (is_ident_part((unsigned char)*p) && n + 1 < 16) {
                                params[param_count][n++] = *p++;
                            }
                            params[param_count][n] = 0;
                            ++param_count;
                        } else {
                            ++p;
                        }
                        while (*p == ' ' || *p == '\t') {
                            ++p;
                        }
                        if (*p == ',') {
                            ++p;
                        } else if (*p == ')') {
                            ++p;
                            break;
                        } else {
                            break;
                        }
                    }
                    while (*p == ' ' || *p == '\t') {
                        ++p;
                    }
                    if (pp_active() && name_length) {
                        pp_macro_define_function(name, name_length, params, param_count, p);
                    }
                } else {
                    while (*p == ' ' || *p == '\t') {
                        ++p;
                    }
                    if (pp_active() && name_length) {
                        pp_macro_define(name, name_length, p);
                    }
                }
                continue;
            }
            if (!strncmp(directive, "undef", 5)) {
                char* p = directive + 5;
                while (*p == ' ' || *p == '\t') {
                    ++p;
                }
                char name[32];
                u32 m = 0;
                while (*p && *p != ' ' && *p != '\t' && m + 1 < sizeof(name)) {
                    name[m++] = *p++;
                }
                name[m] = 0;
                int macro = pp_macro_find(name);
                if (macro >= 0) {
                    pp_macros[macro] = pp_macros[--pp_macro_count];
                }
                continue;
            }
            if (!strncmp(directive, "ifdef", 5) || !strncmp(directive, "ifndef", 6)) {
                int negate = directive[2] == 'n';
                char* p = directive + (negate ? 6 : 5);
                while (*p == ' ' || *p == '\t') {
                    ++p;
                }
                char name[32];
                u32 m = 0;
                while (*p && *p != ' ' && *p != '\t' && m + 1 < sizeof(name)) {
                    name[m++] = *p++;
                }
                name[m] = 0;
                if (pp_depth < PP_DEPTH_MAX) {
                    pp_cond_parent[pp_depth] = pp_active();
                    pp_cond[pp_depth] = pp_cond_parent[pp_depth] && ((pp_macro_find(name) >= 0) != negate);
                    ++pp_depth;
                }
                continue;
            }
            if (!strncmp(directive, "if", 2)) {
                if (pp_depth < PP_DEPTH_MAX) {
                    pp_cond_parent[pp_depth] = pp_active();
                    pp_cond[pp_depth] = pp_cond_parent[pp_depth] && pp_condition_value(directive + 2);
                    ++pp_depth;
                }
                continue;
            }
            if (!strncmp(directive, "else", 4)) {
                if (pp_depth) {
                    pp_cond[pp_depth - 1] = pp_cond_parent[pp_depth - 1] && !pp_cond[pp_depth - 1];
                }
                continue;
            }
            if (!strncmp(directive, "endif", 5)) {
                if (pp_depth) {
                    --pp_depth;
                }
                continue;
            }
            if (!strncmp(directive, "pragma", 6)) {
                continue;
            }
            if (!strncmp(directive, "error", 5)) {
                if (pp_active()) {
                    pp_error("source contains #error");
                }
                continue;
            }
            continue;
        }
        if (!pp_active()) {
            continue;
        }
        char expanded[512];
        pp_expand(line, strlen(line), expanded, sizeof(expanded), 0);
        pp_put(expanded, strlen(expanded));
        pp_put("\n", 1);
    }
}

static int pp_load(const char* path) {
    pp_output_length = 0;
    pp_macro_count = 0;
    pp_depth = 0;
    pp_failed = 0;
    pp_directory[0] = 0;
    pp_file_name[0] = 0;
    if (!pp_read_file(path, source, SOURCE_MAX)) {
        char line[160];
        int n = snprintf(line, sizeof(line), "kcc: cannot open '%s'\n", path);
        if (n > 0) {
            write(2, line, (u32)n);
        }
        return 0;
    }
    pp_set_directory(path);
    pp_process(source, strlen(source), 0);
    if (pp_failed) {
        return 0;
    }
    if (pp_output_length >= SOURCE_MAX) {
        pp_error("preprocessed source is too large");
        return 0;
    }
    memcpy(source, pp_output, pp_output_length);
    source[pp_output_length] = 0;
    source_length = pp_output_length;
    source_cursor = 0;
    current_line = 1;
    return 1;
}

static int is_ident_start(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_ident_part(int c) {
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static void skip_space(void) {
    while (source_cursor < source_length) {
        char c = source[source_cursor];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (c == '\n') {
                ++current_line;
            }
            ++source_cursor;
        } else if (c == '/' && source_cursor + 1 < source_length && source[source_cursor + 1] == '/') {
            while (source_cursor < source_length && source[source_cursor] != '\n') {
                ++source_cursor;
            }
        } else if (c == '/' && source_cursor + 1 < source_length && source[source_cursor + 1] == '*') {
            source_cursor += 2;
            while (source_cursor + 1 < source_length
                   && !(source[source_cursor] == '*' && source[source_cursor + 1] == '/')) {
                ++source_cursor;
            }
            if (source_cursor + 1 < source_length) {
                source_cursor += 2;
            }
        } else {
            break;
        }
    }
}

static token next_token(void) {
    token t;
    memset(&t, 0, sizeof(t));
    skip_space();
    t.line = current_line;
    if (source_cursor >= source_length) {
        t.kind = TK_EOF;
        return t;
    }
    char c = source[source_cursor++];
    if (c == '\'') {
        /* Character literal ('A', '\n', '\t', '\\', '\0') -> numeric token. */
        int value = source_cursor < source_length ? (unsigned char)source[source_cursor++] : 0;
        if (value == '\\' && source_cursor < source_length) {
            char escaped = source[source_cursor++];
            value = escaped == 'n' ? '\n'
                : escaped == 't'   ? '\t'
                : escaped == 'r'   ? '\r'
                : escaped == '0'   ? 0
                : escaped == '\\'  ? '\\'
                : escaped == '\''  ? '\''
                                   : escaped;
        }
        if (source_cursor < source_length && source[source_cursor] == '\'') {
            ++source_cursor;
        }
        t.kind = TK_NUM;
        t.value = value;
        return t;
    }
    if (c == '"') {
        /* String literal: decode escapes into the token text (bounded). */
        u32 n = 0;
        while (source_cursor < source_length && source[source_cursor] != '"' && n + 1 < sizeof(t.text)) {
            char ch = source[source_cursor++];
            if (ch == '\\' && source_cursor < source_length) {
                char escaped = source[source_cursor++];
                ch = escaped == 'n'   ? '\n'
                    : escaped == 't'  ? '\t'
                    : escaped == 'r'  ? '\r'
                    : escaped == '0'  ? 0
                    : escaped == '\\' ? '\\'
                    : escaped == '"'  ? '"'
                                      : escaped;
            }
            t.text[n++] = ch;
        }
        if (source_cursor < source_length && source[source_cursor] == '"') {
            ++source_cursor;
        }
        t.text[n] = 0;
        t.kind = TK_STRING;
        return t;
    }
    if (c >= '0' && c <= '9') {
        int value = 0;
        if (c == '0' && source_cursor < source_length
            && (source[source_cursor] == 'x' || source[source_cursor] == 'X')) {
            ++source_cursor;
            while (source_cursor < source_length) {
                char digit = source[source_cursor];
                int nibble = digit >= '0' && digit <= '9' ? digit - '0'
                    : digit >= 'a' && digit <= 'f'        ? digit - 'a' + 10
                    : digit >= 'A' && digit <= 'F'        ? digit - 'A' + 10
                                                          : -1;
                if (nibble < 0) {
                    break;
                }
                value = value * 16 + nibble;
                ++source_cursor;
            }
            t.kind = TK_NUM;
            t.value = value;
            return t;
        }
        while (c >= '0' && c <= '9') {
            value = value * 10 + (c - '0');
            if (source_cursor >= source_length) {
                break;
            }
            c = source[source_cursor++];
        }
        if (source_cursor <= source_length && !(c >= '0' && c <= '9')) {
            --source_cursor; /* push back the first non-digit */
        }
        t.kind = TK_NUM;
        t.value = value;
        return t;
    }
    if (is_ident_start((unsigned char)c)) {
        u32 n = 0;
        while (is_ident_part((unsigned char)c) && n + 1 < sizeof(t.text)) {
            t.text[n++] = c;
            if (source_cursor >= source_length) {
                break;
            }
            c = source[source_cursor++];
        }
        if (source_cursor <= source_length && !is_ident_part((unsigned char)c)) {
            --source_cursor;
        }
        t.text[n] = 0;
        if (!strcmp(t.text, "int")) {
            t.kind = TK_INT;
        } else if (!strcmp(t.text, "return")) {
            t.kind = TK_RETURN;
        } else if (!strcmp(t.text, "if")) {
            t.kind = TK_IF;
        } else if (!strcmp(t.text, "else")) {
            t.kind = TK_ELSE;
        } else if (!strcmp(t.text, "while")) {
            t.kind = TK_WHILE;
        } else if (!strcmp(t.text, "for")) {
            t.kind = TK_FOR;
        } else if (!strcmp(t.text, "do")) {
            t.kind = TK_DO;
        } else if (!strcmp(t.text, "switch")) {
            t.kind = TK_SWITCH;
        } else if (!strcmp(t.text, "case")) {
            t.kind = TK_CASE;
        } else if (!strcmp(t.text, "default")) {
            t.kind = TK_DEFAULT;
        } else if (!strcmp(t.text, "goto")) {
            t.kind = TK_GOTO;
        } else if (!strcmp(t.text, "break")) {
            t.kind = TK_BREAK;
        } else if (!strcmp(t.text, "continue")) {
            t.kind = TK_CONTINUE;
        } else if (!strcmp(t.text, "char")) {
            t.kind = TK_CHAR;
        } else if (!strcmp(t.text, "void")) {
            t.kind = TK_VOID;
        } else if (!strcmp(t.text, "long")) {
            t.kind = TK_LONG;
        } else if (!strcmp(t.text, "short")) {
            t.kind = TK_SHORT;
        } else if (!strcmp(t.text, "unsigned")) {
            t.kind = TK_UNSIGNED;
        } else if (!strcmp(t.text, "signed")) {
            t.kind = TK_SIGNED;
        } else if (!strcmp(t.text, "const")) {
            t.kind = TK_CONST;
        } else if (!strcmp(t.text, "volatile")) {
            t.kind = TK_VOLATILE;
        } else if (!strcmp(t.text, "struct")) {
            t.kind = TK_STRUCT;
        } else if (!strcmp(t.text, "union")) {
            t.kind = TK_UNION;
        } else if (!strcmp(t.text, "enum")) {
            t.kind = TK_ENUM;
        } else if (!strcmp(t.text, "static")) {
            t.kind = TK_STATIC;
        } else if (!strcmp(t.text, "extern")) {
            t.kind = TK_EXTERN;
        } else if (!strcmp(t.text, "typedef")) {
            t.kind = TK_TYPEDEF;
        } else if (!strcmp(t.text, "sizeof")) {
            t.kind = TK_SIZEOF;
        } else {
            t.kind = TK_IDENT;
        }
        return t;
    }
    switch (c) {
        case '+':
            if (source_cursor < source_length && source[source_cursor] == '+') {
                ++source_cursor;
                t.kind = TK_INC;
            } else if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_PLUS_ASSIGN;
            } else {
                t.kind = TK_PLUS;
            }
            break;
        case '-':
            if (source_cursor < source_length && source[source_cursor] == '>') {
                ++source_cursor;
                t.kind = TK_ARROW;
            } else if (source_cursor < source_length && source[source_cursor] == '-') {
                ++source_cursor;
                t.kind = TK_DEC;
            } else if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_MINUS_ASSIGN;
            } else {
                t.kind = TK_MINUS;
            }
            break;
        case '*':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_STAR_ASSIGN;
            } else {
                t.kind = TK_STAR;
            }
            break;
        case '/':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_SLASH_ASSIGN;
            } else {
                t.kind = TK_SLASH;
            }
            break;
        case '%':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_PERCENT_ASSIGN;
            } else {
                t.kind = TK_PERCENT;
            }
            break;
        case '&':
            if (source_cursor < source_length && source[source_cursor] == '&') {
                ++source_cursor;
                t.kind = TK_ANDAND;
            } else {
                t.kind = TK_AMP;
            }
            break;
        case '|':
            if (source_cursor < source_length && source[source_cursor] == '|') {
                ++source_cursor;
                t.kind = TK_OROR;
            } else {
                t.kind = TK_BITOR;
            }
            break;
        case '^':
            t.kind = TK_XOR;
            break;
        case '~':
            t.kind = TK_TILDE;
            break;
        case ':':
            t.kind = TK_COLON;
            break;
        case '.':
            if (source_cursor + 1 < source_length && source[source_cursor] == '.'
                && source[source_cursor + 1] == '.') {
                source_cursor += 2;
                t.kind = TK_ELLIPSIS;
            } else {
                t.kind = TK_DOT;
            }
            break;
        case '(':
            t.kind = TK_LPAREN;
            break;
        case ')':
            t.kind = TK_RPAREN;
            break;
        case '{':
            t.kind = TK_LBRACE;
            break;
        case '}':
            t.kind = TK_RBRACE;
            break;
        case '[':
            t.kind = TK_LBRACK;
            break;
        case ']':
            t.kind = TK_RBRACK;
            break;
        case ';':
            t.kind = TK_SEMI;
            break;
        case ',':
            t.kind = TK_COMMA;
            break;
        case '=':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_EQ;
            } else {
                t.kind = TK_ASSIGN;
            }
            break;
        case '!':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_NE;
            } else {
                t.kind = TK_NOT;
            }
            break;
        case '<':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_LE;
            } else if (source_cursor < source_length && source[source_cursor] == '<') {
                ++source_cursor;
                t.kind = TK_LSHIFT;
            } else {
                t.kind = TK_LT;
            }
            break;
        case '>':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_GE;
            } else if (source_cursor < source_length && source[source_cursor] == '>') {
                ++source_cursor;
                t.kind = TK_RSHIFT;
            } else {
                t.kind = TK_GT;
            }
            break;
        default:
            t.kind = TK_EOF;
            break; /* unknown byte terminates parsing */
    }
    return t;
}

static token lookahead;
static token lookahead2;
static int has_lookahead;
static int has_lookahead2;

static token peek(void) {
    if (!has_lookahead) {
        lookahead = next_token();
        has_lookahead = 1;
    }
    return lookahead;
}

static token peek2(void) {
    peek();
    if (!has_lookahead2) {
        lookahead2 = next_token();
        has_lookahead2 = 1;
    }
    return lookahead2;
}

static token take(void) {
    token t = peek();
    if (has_lookahead2) {
        lookahead = lookahead2;
        has_lookahead = 1;
        has_lookahead2 = 0;
    } else {
        has_lookahead = 0;
    }
    return t;
}

static int accept(token_kind kind) {
    if (peek().kind == kind) {
        take();
        return 1;
    }
    return 0;
}

/* ----------------------------------------------------------------- emitter */

static u8 code[CODE_MAX];
static u32 code_length;
static u32 patch_offsets[PATCH_MAX];
static u32 patch_count;

static void emit8(u8 byte) {
    if (code_length < CODE_MAX) {
        code[code_length++] = byte;
    } else {
        compile_error = 1;
    }
}

static void emit32(u32 value) {
    emit8((u8)value);
    emit8((u8)(value >> 8));
    emit8((u8)(value >> 16));
    emit8((u8)(value >> 24));
}

/* Emit a condition-free jmp/call rel32 placeholder and remember its position. */
static u32 emit_jump(u8 opcode) {
    u32 position = code_length;
    emit8(opcode); /* E9 rel32 */
    emit32(0);
    if (patch_count < PATCH_MAX) {
        patch_offsets[patch_count++] = position + 1;
    } else {
        compile_error = 1;
    }
    return position + 1;
}

/* 0F 84 rel32 is six bytes, so the rel field starts two bytes in. Keeping it
 * separate from emit_jump avoids clobbering the preceding instruction. */
static u32 emit_jz(void) {
    u32 position = code_length;
    emit8(0x0f);
    emit8(0x84);
    emit32(0);
    if (patch_count < PATCH_MAX) {
        patch_offsets[patch_count++] = position + 2;
    } else {
        compile_error = 1;
    }
    return position + 2;
}

static u32 emit_jnz(void) {
    u32 position = code_length;
    emit8(0x0f);
    emit8(0x85);
    emit32(0);
    if (patch_count < PATCH_MAX) {
        patch_offsets[patch_count++] = position + 2;
    } else {
        compile_error = 1;
    }
    return position + 2;
}

static u32 emit_jns(void) {
    u32 position = code_length;
    emit8(0x0f);
    emit8(0x89);
    emit32(0);
    if (patch_count < PATCH_MAX) {
        patch_offsets[patch_count++] = position + 2;
    } else {
        compile_error = 1;
    }
    return position + 2;
}

static void patch_jump(u32 field, u32 target) {
    u32 relative = target - (field + 4);
    code[field] = (u8)relative;
    code[field + 1] = (u8)(relative >> 8);
    code[field + 2] = (u8)(relative >> 16);
    code[field + 3] = (u8)(relative >> 24);
}

/* Encodings used below (all valid on 80386+):
 *   55            push ebp
 *   89 E5         mov ebp, esp
 *   83 EC imm8    sub esp, imm8
 *   89 EC         mov esp, ebp
 *   5D            pop ebp / C3 ret
 *   68 imm32      push imm32
 *   50 / 58       push eax / pop eax
 *   59            pop ecx
 *   01 C8         add eax, ecx
 *   29 C8         sub eax, ecx
 *   AF C1         imul eax, ecx
 *   99 F7 F9      cdq; idiv ecx  (signed division)
 *   39 C8         cmp eax, ecx
 *   0F 94 C0      sete al
 *   0F 9C C0      setl al
 *   0F B6 C0      movzx eax, al
 *   89 85 disp32  mov [ebp+disp32], eax   (negative displacement = local)
 *   8B 85 disp32  mov eax, [ebp+disp32]
 *   E9 rel32      jmp / 0F 84 rel32 jz
 */
static void emit_epilogue(void) {
    emit8(0x89);
    emit8(0xec);
    emit8(0x5d);
    emit8(0xc3);
}

static void emit_push_imm(int value) {
    emit8(0x68);
    emit32((u32)value);
}

static void emit_push_eax(void) {
    emit8(0x50);
}

static void emit_pop_eax(void) {
    emit8(0x58);
}

static void emit_pop_ecx(void) {
    emit8(0x59);
}

static void emit_binary(int kind) {
    emit_pop_ecx();
    emit_pop_eax();
    if (kind == TK_PLUS) {
        emit8(0x01);
        emit8(0xc8);
    } else if (kind == TK_MINUS) {
        emit8(0x29);
        emit8(0xc8);
    } else if (kind == TK_STAR) {
        emit8(0x0f);
        emit8(0xaf);
        emit8(0xc1);
    } else if (kind == TK_SLASH) {
        emit8(0x99);
        emit8(0xf7);
        emit8(0xf9);
    } else if (kind == TK_PERCENT) {
        /* cdq; idiv ecx; mov eax, edx - the remainder of the same division. */
        emit8(0x99);
        emit8(0xf7);
        emit8(0xf9);
        emit8(0x89);
        emit8(0xd0);
    } else if (kind == TK_AMP) {
        emit8(0x21);
        emit8(0xc8);
    } else if (kind == TK_BITOR) {
        emit8(0x09);
        emit8(0xc8);
    } else if (kind == TK_XOR) {
        emit8(0x31);
        emit8(0xc8);
    } else if (kind == TK_LSHIFT) {
        emit8(0xd3);
        emit8(0xe0);
    } else if (kind == TK_RSHIFT) {
        emit8(0xd3);
        emit8(0xf8);
    } else if (
        kind == TK_EQ || kind == TK_NE || kind == TK_LT || kind == TK_LE || kind == TK_GT || kind == TK_GE) {
        static const u8 setcc[6] = { 0x94, 0x95, 0x9c, 0x9e, 0x9f, 0x9d };
        int index = kind == TK_EQ ? 0
            : kind == TK_NE       ? 1
            : kind == TK_LT       ? 2
            : kind == TK_LE       ? 3
            : kind == TK_GT       ? 4
                                  : 5;
        emit8(0x39);
        emit8(0xc8);
        emit8(0x0f);
        emit8(setcc[index]);
        emit8(0xc0);
        emit8(0x0f);
        emit8(0xb6);
        emit8(0xc0);
    }
    emit_push_eax();
}

/* --------------------------------------------------------------- type system */

#define FUNC_MAX 128
#define PARAM_MAX 16
#define KCC_BUILTINS 10
#define KCC_CALLS 1024
#define KCC_STRING_POOL 4096u
#define KCC_STRING_PATCHES 512u

#define TYPE_MAX 256
#define FIELD_MAX 512
#define TYPEDEF_MAX 96
#define TAG_MAX 96
#define ENUM_CONST_MAX 192
#define GLOBAL_MAX 96
#define GLOBAL_DATA_MAX 32768u
#define GLOBAL_PATCH_MAX 512
#define FUNC_ADDR_PATCH_MAX 512
#define GLOBAL_RELOC_MAX 256

enum {
    TY_VOID = 0,
    TY_CHAR,
    TY_SHORT,
    TY_INT,
    TY_LONG,
    TY_PTR,
    TY_ARRAY,
    TY_STRUCT,
    TY_UNION,
    TY_FUNC
};

typedef struct {
    int kind;
    int size;
    int align;
    int base;
    int count;
    int field_start;
    int field_count;
    int complete;
    int return_type;
    int param_count;
    int variadic;
    int params[PARAM_MAX];
} kcc_type_t;

typedef struct {
    char name[32];
    int type;
    int offset;
} kcc_field_t;

typedef struct {
    char name[32];
    int value;
} kcc_enum_const_t;

typedef struct {
    char name[32];
    int type;
} kcc_typedef_t;

typedef struct {
    char name[32];
    int type;
    int kind;
} kcc_tag_t;

static kcc_type_t types[TYPE_MAX];
static int type_count;
static kcc_field_t fields[FIELD_MAX];
static int field_count;
static kcc_enum_const_t enum_consts[ENUM_CONST_MAX];
static int enum_const_count;
static kcc_typedef_t typedefs[TYPEDEF_MAX];
static int typedef_count;
static kcc_tag_t tags[TAG_MAX];
static int tag_count;

static int type_void;
static int type_char;
static int type_short;
static int type_int;
static int type_long;

static u32 builtin_offset[KCC_BUILTINS];
static u32 call_fields[KCC_CALLS];
static u8 call_targets[KCC_CALLS];
static unsigned char call_is_function[KCC_CALLS];
static u32 call_count;
static u32 main_call_field;

static u8 string_pool[KCC_STRING_POOL];
static u32 string_pool_length;
static u32 string_patch_fields[KCC_STRING_PATCHES];
static u32 string_patch_offsets[KCC_STRING_PATCHES];
static u32 string_patch_count;
static u32 string_base;

static int type_new(int kind, int size, int align) {
    if (type_count >= TYPE_MAX) {
        compile_error = 1;
        return type_int;
    }
    int index = type_count++;
    memset(&types[index], 0, sizeof(types[index]));
    types[index].kind = kind;
    types[index].size = size;
    types[index].align = align ? align : 1;
    types[index].complete = 1;
    return index;
}

static void types_init(void) {
    type_count = field_count = enum_const_count = typedef_count = tag_count = 0;
    type_void = type_new(TY_VOID, 0, 1);
    type_char = type_new(TY_CHAR, 1, 1);
    type_short = type_new(TY_SHORT, 2, 2);
    type_int = type_new(TY_INT, 4, 4);
    type_long = type_new(TY_LONG, 4, 4);
}

static int type_size(int type) {
    return type >= 0 && type < type_count ? types[type].size : 0;
}

static int type_align(int type) {
    int align = type >= 0 && type < type_count ? types[type].align : 1;
    return align > 4 ? 4 : align;
}

static int type_base(int type) {
    return type >= 0 && type < type_count ? types[type].base : type_int;
}

static int type_kind(int type) {
    return type >= 0 && type < type_count ? types[type].kind : TY_INT;
}

static int type_is_pointer(int type) {
    return type_kind(type) == TY_PTR;
}

static int type_is_function(int type) {
    return type_kind(type) == TY_FUNC;
}

static int type_is_function_pointer(int type) {
    return type_kind(type) == TY_PTR && type_is_function(type_base(type));
}

static int type_pointer(int base) {
    for (int i = 0; i < type_count; ++i) {
        if (types[i].kind == TY_PTR && types[i].base == base) {
            return i;
        }
    }
    int index = type_new(TY_PTR, 4, 4);
    types[index].base = base;
    return index;
}

static int type_array(int base, int count) {
    if (count < 0) {
        count = 0;
    }
    int size = type_size(base) * count;
    int index = type_new(TY_ARRAY, size, type_align(base));
    types[index].base = base;
    types[index].count = count;
    return index;
}

static int type_function(int result, const int* params, int count, int variadic) {
    int index = type_new(TY_FUNC, 0, 1);
    types[index].return_type = result;
    types[index].variadic = variadic;
    if (count > PARAM_MAX) {
        compile_error = 1;
        count = PARAM_MAX;
    }
    types[index].param_count = count;
    for (int i = 0; i < count; ++i) {
        types[index].params[i] = params[i];
    }
    return index;
}

static int type_return(int type) {
    return type_kind(type) == TY_FUNC ? types[type].return_type : type_int;
}

static int align_up(int value, int align) {
    if (align < 1) {
        align = 1;
    }
    return (value + align - 1) / align * align;
}

static int tag_find(const char* name, int kind) {
    for (int i = 0; i < tag_count; ++i) {
        if (tags[i].kind == kind && !strcmp(tags[i].name, name)) {
            return tags[i].type;
        }
    }
    return -1;
}

static void tag_add(const char* name, int type, int kind) {
    if (!name || !name[0] || tag_count >= TAG_MAX) {
        return;
    }
    strncpy(tags[tag_count].name, name, sizeof(tags[0].name) - 1);
    tags[tag_count].name[sizeof(tags[0].name) - 1] = 0;
    tags[tag_count].type = type;
    tags[tag_count].kind = kind;
    ++tag_count;
}

static int typedef_find(const char* name) {
    for (int i = 0; i < typedef_count; ++i) {
        if (!strcmp(typedefs[i].name, name)) {
            return typedefs[i].type;
        }
    }
    return -1;
}

static void typedef_add(const char* name, int type) {
    if (!name || !name[0]) {
        return;
    }
    for (int i = 0; i < typedef_count; ++i) {
        if (!strcmp(typedefs[i].name, name)) {
            typedefs[i].type = type;
            return;
        }
    }
    if (typedef_count >= TYPEDEF_MAX) {
        compile_error = 1;
        return;
    }
    strncpy(typedefs[typedef_count].name, name, sizeof(typedefs[0].name) - 1);
    typedefs[typedef_count].name[sizeof(typedefs[0].name) - 1] = 0;
    typedefs[typedef_count].type = type;
    ++typedef_count;
}

static int enum_const_find(const char* name) {
    for (int i = 0; i < enum_const_count; ++i) {
        if (!strcmp(enum_consts[i].name, name)) {
            return enum_consts[i].value;
        }
    }
    return -2147483647 - 1;
}

static void enum_const_add(const char* name, int value) {
    if (!name || !name[0] || enum_const_count >= ENUM_CONST_MAX) {
        compile_error = 1;
        return;
    }
    strncpy(enum_consts[enum_const_count].name, name, sizeof(enum_consts[0].name) - 1);
    enum_consts[enum_const_count].name[sizeof(enum_consts[0].name) - 1] = 0;
    enum_consts[enum_const_count].value = value;
    ++enum_const_count;
}

static int struct_new(int kind, const char* tag) {
    int index = type_new(kind, 0, 1);
    types[index].complete = 0;
    types[index].field_start = field_count;
    types[index].field_count = 0;
    if (tag && tag[0]) {
        tag_add(tag, index, kind);
    }
    return index;
}

static void struct_add_field(int aggregate, const char* name, int type) {
    if (aggregate < 0 || aggregate >= type_count || field_count >= FIELD_MAX) {
        compile_error = 1;
        return;
    }
    int size = type_size(type);
    int align = type_align(type);
    if (!size) {
        kcc_error_name("incomplete field type", name ? name : "?");
        size = 4;
        align = 4;
    }
    kcc_field_t* field = &fields[field_count++];
    strncpy(field->name, name ? name : "", sizeof(field->name) - 1);
    field->name[sizeof(field->name) - 1] = 0;
    field->type = type;
    if (types[aggregate].kind == TY_UNION) {
        field->offset = 0;
        if (size > types[aggregate].size) {
            types[aggregate].size = size;
        }
    } else {
        int offset = align_up(types[aggregate].size, align);
        field->offset = offset;
        types[aggregate].size = offset + size;
    }
    if (align > types[aggregate].align) {
        types[aggregate].align = align;
    }
    types[aggregate].field_count++;
    types[aggregate].complete = 1;
}

static int struct_field_find(int aggregate, const char* name) {
    if (aggregate < 0 || aggregate >= type_count) {
        return -1;
    }
    for (int i = 0; i < types[aggregate].field_count; ++i) {
        int index = types[aggregate].field_start + i;
        if (index >= 0 && index < field_count && !strcmp(fields[index].name, name)) {
            return index;
        }
    }
    return -1;
}

/* ---------------------------------------------------------- symbols/storage */

static char local_names[LOCALS_MAX][32];
static int local_offset[LOCALS_MAX];
static int local_type[LOCALS_MAX];
static int local_count;
static int frame_size;
static int function_param_count;

typedef struct {
    char name[32];
    int type;
    u32 offset;
    int defined;
} kcc_function_t;

static kcc_function_t functions[FUNC_MAX];
static int function_count;

typedef struct {
    char name[32];
    int type;
    u32 offset;
    int defined;
    int external;
} kcc_global_t;

static kcc_global_t globals[GLOBAL_MAX];
static int global_count;
static u8 global_data[GLOBAL_DATA_MAX];
static u32 global_data_length;
static u32 global_base;

typedef struct {
    u32 offset;
    int kind;
    int target;
} kcc_global_reloc_t;

static kcc_global_reloc_t global_relocs[GLOBAL_RELOC_MAX];
static int global_reloc_count;

static u32 global_patch_fields[GLOBAL_PATCH_MAX];
static int global_patch_indices[GLOBAL_PATCH_MAX];
static int global_patch_count;

typedef struct {
    u32 field;
    int function;
} kcc_func_addr_patch_t;

static kcc_func_addr_patch_t func_addr_patches[FUNC_ADDR_PATCH_MAX];
static int func_addr_patch_count;

static u32 return_patches[512];
static int return_patch_count;

static int function_find(const char* name) {
    for (int i = 0; i < function_count; ++i) {
        if (!strcmp(functions[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static int function_get(const char* name, int type) {
    int existing = function_find(name);
    if (existing >= 0) {
        if (type && type_kind(type) == TY_FUNC && !functions[existing].defined) {
            functions[existing].type = type;
        }
        return existing;
    }
    if (function_count >= FUNC_MAX) {
        compile_error = 1;
        return 0;
    }
    memset(&functions[function_count], 0, sizeof(functions[0]));
    strncpy(functions[function_count].name, name, sizeof(functions[0].name) - 1);
    functions[function_count].type = type ? type : type_function(type_int, 0, 0, 0);
    return function_count++;
}

static int global_find(const char* name) {
    for (int i = 0; i < global_count; ++i) {
        if (!strcmp(globals[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static int global_register(const char* name, int type, int external) {
    int index = global_find(name);
    if (index < 0) {
        if (global_count >= GLOBAL_MAX) {
            compile_error = 1;
            return 0;
        }
        index = global_count++;
        memset(&globals[index], 0, sizeof(globals[index]));
        strncpy(globals[index].name, name, sizeof(globals[0].name) - 1);
        globals[index].type = type;
        globals[index].offset = 0;
    } else if (globals[index].type != type && type_kind(type) == type_kind(globals[index].type)) {
        globals[index].type = type;
    }
    if (external) {
        globals[index].external = 1;
        return index;
    }
    if (globals[index].defined) {
        kcc_error_name("duplicate global", name);
        return index;
    }
    int size = type_size(type);
    if (size < 1) {
        kcc_error_name("incomplete global type", name);
        size = 4;
    }
    u32 offset = (u32)align_up((int)global_data_length, type_align(type));
    if (offset + (u32)size > GLOBAL_DATA_MAX) {
        compile_error = 1;
        return index;
    }
    memset(global_data + offset, 0, (u32)size);
    globals[index].offset = offset;
    globals[index].defined = 1;
    globals[index].external = 0;
    global_data_length = offset + (u32)size;
    return index;
}

static int global_patch_add(int index) {
    (void)index;
    return 0;
}

static void emit_global_address(int index) {
    emit8(0x68);
    u32 field = code_length;
    emit32(0);
    if (global_patch_count < GLOBAL_PATCH_MAX) {
        global_patch_fields[global_patch_count] = field;
        global_patch_indices[global_patch_count] = index;
        ++global_patch_count;
    } else {
        compile_error = 1;
    }
}

static void emit_global_load(int index) {
    int type = globals[index].type;
    int size = type_size(type);
    if (size == 1) {
        emit8(0x0f);
        emit8(0xbe);
    } else if (size == 2) {
        emit8(0x0f);
        emit8(0xbf);
    } else {
        emit8(0x8b);
    }
    emit8(0x05);
    u32 field = code_length;
    emit32(0);
    if (global_patch_count < GLOBAL_PATCH_MAX) {
        global_patch_fields[global_patch_count] = field;
        global_patch_indices[global_patch_count] = index;
        ++global_patch_count;
    } else {
        compile_error = 1;
    }
    emit_push_eax();
}

static void emit_global_store(int index) {
    int type = globals[index].type;
    int size = type_size(type);
    emit_pop_eax();
    if (size == 1) {
        emit8(0x88);
    } else if (size == 2) {
        emit8(0x66);
        emit8(0x89);
    } else {
        emit8(0x89);
    }
    emit8(0x05);
    u32 field = code_length;
    emit32(0);
    if (global_patch_count < GLOBAL_PATCH_MAX) {
        global_patch_fields[global_patch_count] = field;
        global_patch_indices[global_patch_count] = index;
        ++global_patch_count;
    } else {
        compile_error = 1;
    }
}

static void emit_function_address(int index) {
    emit8(0x68);
    u32 field = code_length;
    emit32(0);
    if (func_addr_patch_count < FUNC_ADDR_PATCH_MAX) {
        func_addr_patches[func_addr_patch_count].field = field;
        func_addr_patches[func_addr_patch_count].function = index;
        ++func_addr_patch_count;
    } else {
        compile_error = 1;
    }
}

static int find_local(const char* name) {
    for (int i = 0; i < local_count; ++i) {
        if (!strcmp(local_names[i], name)) {
            return i;
        }
    }
    return -1;
}

static int declare_local(const char* name, int type) {
    if (local_count >= LOCALS_MAX) {
        compile_error = 1;
        return -1;
    }
    int size = type_size(type);
    int align = type_align(type);
    if (size < 1) {
        size = 1;
    }
    if (align < 1) {
        align = 1;
    }
    frame_size = align_up(frame_size + size, align);
    strncpy(local_names[local_count], name, sizeof(local_names[0]) - 1);
    local_names[local_count][sizeof(local_names[0]) - 1] = 0;
    local_offset[local_count] = -frame_size;
    local_type[local_count] = type;
    return local_count++;
}

static int declare_parameter(const char* name, int type) {
    if (local_count >= LOCALS_MAX) {
        compile_error = 1;
        return -1;
    }
    strncpy(local_names[local_count], name, sizeof(local_names[0]) - 1);
    local_names[local_count][sizeof(local_names[0]) - 1] = 0;
    local_offset[local_count] = 8 + 4 * function_param_count;
    local_type[local_count] = type;
    ++function_param_count;
    return local_count++;
}

static void emit_local_address(int index) {
    emit8(0x8d);
    emit8(0x85);
    emit32((u32)local_offset[index]);
    emit_push_eax();
}

static void emit_local_load(int index) {
    int type = local_type[index];
    int size = type_size(type);
    if (size == 1) {
        emit8(0x0f);
        emit8(0xbe);
        emit8(0x85);
    } else if (size == 2) {
        emit8(0x0f);
        emit8(0xbf);
        emit8(0x85);
    } else {
        emit8(0x8b);
        emit8(0x85);
    }
    emit32((u32)local_offset[index]);
    emit_push_eax();
}

static void emit_local_store(int index) {
    int type = local_type[index];
    int size = type_size(type);
    emit_pop_eax();
    if (size == 1) {
        emit8(0x88);
        emit8(0x85);
    } else if (size == 2) {
        emit8(0x66);
        emit8(0x89);
        emit8(0x85);
    } else {
        emit8(0x89);
        emit8(0x85);
    }
    emit32((u32)local_offset[index]);
}

static void emit_load_indirect(int type) {
    int size = type_size(type);
    emit_pop_eax();
    if (size == 1) {
        emit8(0x0f);
        emit8(0xbe);
        emit8(0x00);
    } else if (size == 2) {
        emit8(0x0f);
        emit8(0xbf);
        emit8(0x00);
    } else {
        emit8(0x8b);
        emit8(0x00);
    }
    emit_push_eax();
}

static void emit_store_indirect(int type) {
    int size = type_size(type);
    emit_pop_eax();
    emit_pop_ecx();
    if (size == 1) {
        emit8(0x88);
        emit8(0x01);
    } else if (size == 2) {
        emit8(0x66);
        emit8(0x89);
        emit8(0x01);
    } else {
        emit8(0x89);
        emit8(0x01);
    }
}

/* Postfix ++/--: the address is on top of the stack. Keep the old value as
 * the expression result while storing the updated value back through the
 * duplicated address. EDX holds the old value across the store. */
static void emit_postfix_update(int type, int op) {
    emit_dup_top();
    emit_load_indirect(type);
    emit_pop_eax();
    emit8(0x89);
    emit8(0xc2);
    emit8(op == TK_INC ? 0x40 : 0x48);
    emit_push_eax();
    emit_store_indirect(type);
    emit8(0x52);
}

static void emit_dup_top(void) {
    emit_pop_eax();
    emit_push_eax();
    emit_push_eax();
}

static void emit_add_top(int value) {
    emit_pop_eax();
    emit8(0x05);
    emit32((u32)value);
    emit_push_eax();
}

static void emit_load_from_top(int type) {
    emit_load_indirect(type);
}

/* ------------------------------------------------------------- string pool */

static u32 string_pool_add(const char* text, u32 length) {
    if (string_pool_length + length + 1 > KCC_STRING_POOL) {
        compile_error = 1;
        return 0;
    }
    u32 offset = string_pool_length;
    memcpy(string_pool + offset, text, length);
    string_pool[offset + length] = 0;
    string_pool_length += length + 1;
    return offset;
}

static u32 emit_push_patchable_offset(u32 offset) {
    emit8(0x68);
    u32 field = code_length;
    emit32(0);
    if (string_patch_count < KCC_STRING_PATCHES) {
        string_patch_fields[string_patch_count] = field;
        string_patch_offsets[string_patch_count] = offset;
        ++string_patch_count;
    } else {
        compile_error = 1;
    }
    return field;
}

static void emit_string_chunk(const char* text, u32 length) {
    u32 offset = string_pool_length;
    if (string_pool_length + length + 1 > KCC_STRING_POOL) {
        compile_error = 1;
        emit_push_imm(0);
        return;
    }
    emit_push_patchable_offset(offset);
    memcpy(string_pool + offset, text, length);
    string_pool[offset + length] = 0;
    string_pool_length += length + 1;
}

static void emit_string(const char* text) {
    emit_string_chunk(text, strlen(text));
}

/* --------------------------------------------------------- declarator parser */

typedef struct {
    int type;
    char name[32];
    int param_count;
    int param_types[PARAM_MAX];
    char param_names[PARAM_MAX][32];
    int variadic;
} decl_info_t;

typedef struct {
    int type;
    int is_typedef;
    int is_static;
    int is_extern;
} decl_spec_t;

static int parse_struct_spec(int kind);
static int parse_enum_spec(void);
static void parse_declarator(int base, int allow_abstract, decl_info_t* out);
static void parse_parameters(decl_info_t* out);
static int const_expression(void);

static int token_is_type_keyword(token_kind kind) {
    return kind == TK_INT || kind == TK_CHAR || kind == TK_VOID || kind == TK_LONG || kind == TK_SHORT
        || kind == TK_UNSIGNED || kind == TK_SIGNED || kind == TK_CONST || kind == TK_VOLATILE
        || kind == TK_STATIC || kind == TK_EXTERN || kind == TK_STRUCT || kind == TK_UNION || kind == TK_ENUM
        || kind == TK_TYPEDEF;
}

static int is_decl_start(void) {
    token_kind kind = peek().kind;
    if (token_is_type_keyword(kind)) {
        return 1;
    }
    return kind == TK_IDENT && typedef_find(peek().text) >= 0;
}

static void parse_decl_spec(decl_spec_t* spec) {
    memset(spec, 0, sizeof(*spec));
    int base = -1;
    int saw = 0;
    int is_char = 0;
    int is_short = 0;
    int is_long = 0;
    int is_void = 0;
    for (;;) {
        token_kind kind = peek().kind;
        if (kind == TK_TYPEDEF) {
            spec->is_typedef = 1;
            take();
        } else if (kind == TK_STATIC) {
            spec->is_static = 1;
            take();
        } else if (kind == TK_EXTERN) {
            spec->is_extern = 1;
            take();
        } else if (kind == TK_CONST || kind == TK_VOLATILE) {
            take();
        } else if (kind == TK_UNSIGNED || kind == TK_SIGNED) {
            saw = 1;
            take();
        } else if (kind == TK_INT) {
            saw = 1;
            take();
        } else if (kind == TK_CHAR) {
            is_char = 1;
            saw = 1;
            take();
        } else if (kind == TK_SHORT) {
            is_short = 1;
            saw = 1;
            take();
        } else if (kind == TK_LONG) {
            is_long = 1;
            saw = 1;
            take();
        } else if (kind == TK_VOID) {
            is_void = 1;
            saw = 1;
            take();
        } else if (kind == TK_STRUCT) {
            base = parse_struct_spec(TY_STRUCT);
            saw = 1;
            break;
        } else if (kind == TK_UNION) {
            base = parse_struct_spec(TY_UNION);
            saw = 1;
            break;
        } else if (kind == TK_ENUM) {
            base = parse_enum_spec();
            saw = 1;
            break;
        } else if (kind == TK_IDENT && !saw) {
            int alias = typedef_find(peek().text);
            if (alias >= 0) {
                base = alias;
                saw = 1;
                take();
                break;
            }
            break;
        } else {
            break;
        }
    }
    if (base < 0) {
        if (is_void) {
            base = type_void;
        } else if (is_char) {
            base = type_char;
        } else if (is_short) {
            base = type_short;
        } else if (is_long) {
            base = type_long;
        } else {
            base = type_int;
        }
    }
    if (!saw) {
        kcc_error("expected a type");
        base = type_int;
    }
    spec->type = base;
}

static int parse_struct_spec(int aggregate_kind) {
    take();
    char tag[32];
    tag[0] = 0;
    if (peek().kind == TK_IDENT) {
        token name = take();
        strncpy(tag, name.text, sizeof(tag) - 1);
        tag[sizeof(tag) - 1] = 0;
    }
    int existing = tag[0] ? tag_find(tag, aggregate_kind) : -1;
    if (accept(TK_LBRACE)) {
        int aggregate = existing;
        if (aggregate < 0) {
            aggregate = struct_new(aggregate_kind, tag);
        } else {
            if (types[aggregate].complete) {
                kcc_error_name("duplicate aggregate", tag);
            }
            types[aggregate].complete = 0;
            types[aggregate].size = 0;
            types[aggregate].align = 1;
            types[aggregate].field_start = field_count;
            types[aggregate].field_count = 0;
        }
        while (peek().kind != TK_RBRACE && peek().kind != TK_EOF && !compile_error) {
            decl_spec_t field_spec;
            parse_decl_spec(&field_spec);
            if (accept(TK_SEMI)) {
                continue;
            }
            for (;;) {
                decl_info_t field;
                parse_declarator(field_spec.type, 0, &field);
                if (!field.name[0]) {
                    kcc_error("expected a field name");
                } else {
                    struct_add_field(aggregate, field.name, field.type);
                }
                if (!accept(TK_COMMA)) {
                    break;
                }
            }
            accept(TK_SEMI);
        }
        accept(TK_RBRACE);
        types[aggregate].complete = 1;
        if (types[aggregate].size == 0) {
            types[aggregate].size = 0;
        }
        return aggregate;
    }
    if (existing >= 0) {
        return existing;
    }
    return struct_new(aggregate_kind, tag);
}

static int parse_enum_spec(void) {
    take();
    char tag[32];
    tag[0] = 0;
    if (peek().kind == TK_IDENT) {
        token name = take();
        strncpy(tag, name.text, sizeof(tag) - 1);
        tag[sizeof(tag) - 1] = 0;
    }
    int existing = tag[0] ? tag_find(tag, TY_INT) : -1;
    if (accept(TK_LBRACE)) {
        int value = 0;
        while (peek().kind != TK_RBRACE && peek().kind != TK_EOF && !compile_error) {
            token name = take();
            if (name.kind != TK_IDENT) {
                kcc_error("expected an enumerator");
                break;
            }
            if (accept(TK_ASSIGN)) {
                value = const_expression();
            }
            enum_const_add(name.text, value++);
            if (!accept(TK_COMMA)) {
                break;
            }
        }
        accept(TK_RBRACE);
        if (existing < 0) {
            existing = type_int;
            if (tag[0]) {
                tag_add(tag, existing, TY_INT);
            }
        }
        return existing;
    }
    if (existing >= 0) {
        return existing;
    }
    if (tag[0]) {
        tag_add(tag, type_int, TY_INT);
    }
    return type_int;
}

static int apply_pointer_count(int base, int count) {
    while (count-- > 0) {
        base = type_pointer(base);
    }
    return base;
}

static void parse_parameters(decl_info_t* out) {
    out->param_count = 0;
    out->variadic = 0;
    if (accept(TK_RPAREN)) {
        return;
    }
    if (peek().kind == TK_VOID) {
        take();
        if (accept(TK_RPAREN)) {
            return;
        }
    }
    for (;;) {
        if (peek().kind == TK_ELLIPSIS) {
            take();
            out->variadic = 1;
            accept(TK_RPAREN);
            return;
        }
        decl_spec_t spec;
        parse_decl_spec(&spec);
        decl_info_t parameter;
        parse_declarator(spec.type, 1, &parameter);
        int parameter_type = parameter.type;
        if (type_kind(parameter_type) == TY_ARRAY) {
            parameter_type = type_pointer(type_base(parameter_type));
        } else if (type_kind(parameter_type) == TY_FUNC) {
            parameter_type = type_pointer(parameter_type);
        }
        if (out->param_count < PARAM_MAX) {
            out->param_types[out->param_count] = parameter_type;
            strncpy(out->param_names[out->param_count], parameter.name, sizeof(out->param_names[0]) - 1);
            out->param_names[out->param_count][sizeof(out->param_names[0]) - 1] = 0;
            ++out->param_count;
        } else {
            compile_error = 1;
        }
        if (!accept(TK_COMMA)) {
            break;
        }
    }
    accept(TK_RPAREN);
}

static void parse_declarator(int base, int allow_abstract, decl_info_t* out) {
    memset(out, 0, sizeof(*out));
    out->type = base;
    int stars = 0;
    while (accept(TK_STAR)) {
        ++stars;
        while (peek().kind == TK_CONST || peek().kind == TK_VOLATILE) {
            take();
        }
    }
    base = apply_pointer_count(base, stars);
    out->type = base;

    if (peek().kind == TK_LPAREN) {
        take();
        if (accept(TK_STAR)) {
            int inner_stars = 1;
            while (accept(TK_STAR)) {
                ++inner_stars;
            }
            if (peek().kind == TK_IDENT) {
                token name = take();
                strncpy(out->name, name.text, sizeof(out->name) - 1);
            } else if (!allow_abstract) {
                kcc_error("expected a declarator name");
            }
            if (!accept(TK_RPAREN)) {
                kcc_error("expected ')' in declarator");
                return;
            }
            if (peek().kind == TK_LPAREN) {
                take();
                parse_parameters(out);
                int function_type = type_function(base, out->param_types, out->param_count, out->variadic);
                int pointer_type = type_pointer(function_type);
                for (int i = 1; i < inner_stars; ++i) {
                    pointer_type = type_pointer(pointer_type);
                }
                out->type = pointer_type;
            } else {
                int pointer_type = type_pointer(base);
                for (int i = 1; i < inner_stars; ++i) {
                    pointer_type = type_pointer(pointer_type);
                }
                out->type = pointer_type;
            }
            return;
        }
        decl_info_t inner;
        parse_declarator(base, allow_abstract, &inner);
        if (!accept(TK_RPAREN)) {
            kcc_error("expected ')' in declarator");
            return;
        }
        *out = inner;
        if (peek().kind == TK_LPAREN) {
            take();
            parse_parameters(out);
            out->type = type_function(inner.type, out->param_types, out->param_count, out->variadic);
        }
        return;
    }

    if (peek().kind == TK_IDENT) {
        token name = take();
        strncpy(out->name, name.text, sizeof(out->name) - 1);
    } else if (!allow_abstract) {
        kcc_error("expected a declarator name");
    }

    int type = base;
    for (;;) {
        if (accept(TK_LBRACK)) {
            int count = 0;
            if (peek().kind != TK_RBRACK) {
                count = const_expression();
            }
            accept(TK_RBRACK);
            type = type_array(type, count);
            continue;
        }
        if (peek().kind == TK_LPAREN) {
            take();
            parse_parameters(out);
            type = type_function(type, out->param_types, out->param_count, out->variadic);
            continue;
        }
        break;
    }
    out->type = type;
}

static int parse_type_name(void) {
    decl_spec_t spec;
    parse_decl_spec(&spec);
    decl_info_t info;
    parse_declarator(spec.type, 1, &info);
    return info.type;
}

/* ------------------------------------------------------ constant expressions */

static int const_primary(void) {
    token t = take();
    if (t.kind == TK_NUM) {
        return t.value;
    }
    if (t.kind == TK_IDENT) {
        int value = enum_const_find(t.text);
        if (value != (-2147483647 - 1)) {
            return value;
        }
        kcc_error_name("unknown constant", t.text);
        return 0;
    }
    if (t.kind == TK_LPAREN) {
        int value = const_expression();
        accept(TK_RPAREN);
        return value;
    }
    if (t.kind == TK_SIZEOF) {
        if (!accept(TK_LPAREN)) {
            kcc_error("sizeof requires a type in a constant expression");
            return 4;
        }
        int type = parse_type_name();
        accept(TK_RPAREN);
        return type_size(type);
    }
    kcc_error("expected a constant expression");
    return 0;
}

static int const_unary(void) {
    if (accept(TK_MINUS)) {
        return -const_unary();
    }
    if (accept(TK_PLUS)) {
        return const_unary();
    }
    if (accept(TK_NOT)) {
        return !const_unary();
    }
    if (accept(TK_TILDE)) {
        return ~const_unary();
    }
    return const_primary();
}

static int const_mul(void) {
    int value = const_unary();
    for (;;) {
        if (accept(TK_STAR)) {
            value *= const_unary();
        } else if (accept(TK_SLASH)) {
            int right = const_unary();
            if (!right) {
                kcc_error("division by zero in constant expression");
                right = 1;
            }
            value /= right;
        } else if (accept(TK_PERCENT)) {
            int right = const_unary();
            if (!right) {
                kcc_error("division by zero in constant expression");
                right = 1;
            }
            value %= right;
        } else {
            return value;
        }
    }
}

static int const_add(void) {
    int value = const_mul();
    for (;;) {
        if (accept(TK_PLUS)) {
            value += const_mul();
        } else if (accept(TK_MINUS)) {
            value -= const_mul();
        } else {
            return value;
        }
    }
}

static int const_shift(void) {
    int value = const_add();
    for (;;) {
        if (accept(TK_LSHIFT)) {
            value <<= (const_add() & 31);
        } else if (accept(TK_RSHIFT)) {
            value >>= (const_add() & 31);
        } else {
            return value;
        }
    }
}

static int const_bitand(void) {
    int value = const_shift();
    while (accept(TK_AMP)) {
        value &= const_shift();
    }
    return value;
}

static int const_bitxor(void) {
    int value = const_bitand();
    while (accept(TK_XOR)) {
        value ^= const_bitand();
    }
    return value;
}

static int const_bitor(void) {
    int value = const_bitxor();
    while (accept(TK_BITOR)) {
        value |= const_bitxor();
    }
    return value;
}

static int const_expression(void) {
    return const_bitor();
}

/* ---------------------------------------------------------- calls and output */

static int builtin_index(const char* name) {
    if (!strcmp(name, "putchar")) {
        return 0;
    }
    if (!strcmp(name, "write")) {
        return 1;
    }
    if (!strcmp(name, "sleep")) {
        return 2;
    }
    if (!strcmp(name, "exit")) {
        return 3;
    }
    if (!strcmp(name, "getchar")) {
        return 4;
    }
    if (!strcmp(name, "print_int")) {
        return 5;
    }
    if (!strcmp(name, "print_str")) {
        return 6;
    }
    return -1;
}

static void emit_builtin_call(int builtin) {
    if (call_count >= KCC_CALLS) {
        compile_error = 1;
        return;
    }
    u32 field = emit_jump(0xe8);
    call_fields[call_count] = field;
    call_targets[call_count] = (u8)builtin;
    call_is_function[call_count] = 0;
    ++call_count;
}

/* %d keeps the sign of the value; %u and %x continue to use the unsigned
 * print_int thunk. EAX holds the value when this is called. */
static void emit_signed_int(void) {
    emit_push_eax();
    emit8(0x85);
    emit8(0xc0);
    u32 positive = emit_jns();
    emit_push_imm('-');
    emit_builtin_call(0);
    emit8(0x83);
    emit8(0xc4);
    emit8(4);
    emit_pop_eax();
    emit8(0xf7);
    emit8(0xd8);
    u32 done = emit_jump(0xe9);
    patch_jump(positive, code_length);
    emit_pop_eax();
    patch_jump(done, code_length);
    emit8(0xbe);
    emit32(10);
    emit_builtin_call(5);
}

static void emit_function_call_index(int index) {
    if (call_count >= KCC_CALLS) {
        compile_error = 1;
        return;
    }
    u32 field = emit_jump(0xe8);
    call_fields[call_count] = field;
    call_targets[call_count] = (u8)index;
    call_is_function[call_count] = 1;
    ++call_count;
}

static void emit_literal_write(const char* text, u32 length) {
    if (!length || call_count + 1 >= KCC_CALLS) {
        return;
    }
    emit_push_imm(length);
    emit_string_chunk(text, length);
    emit_push_imm(1);
    emit_builtin_call(1);
    emit8(0x83);
    emit8(0xc4);
    emit8(12);
}

static int expr_type;

static void parse_expression(void);

static void parse_printf(void) {
    if (!accept(TK_LPAREN)) {
        compile_error = 1;
        return;
    }
    token format = take();
    if (format.kind != TK_STRING) {
        compile_error = 1;
        accept(TK_RPAREN);
        return;
    }
    const char* p = format.text;
    while (*p) {
        if (*p != '%') {
            const char* begin = p;
            while (*p && *p != '%') {
                ++p;
            }
            emit_literal_write(begin, (u32)(p - begin));
            continue;
        }
        ++p;
        if (*p == '%') {
            emit_literal_write("%", 1);
            ++p;
            continue;
        }
        if (!*p) {
            break;
        }
        char conversion = *p++;
        if (conversion == 'd' || conversion == 'u' || conversion == 'x' || conversion == 'c'
            || conversion == 's') {
            if (peek().kind == TK_COMMA) {
                take();
            } else {
                compile_error = 1;
            }
            parse_expression();
            emit_pop_eax();
            if (conversion == 'd') {
                emit_signed_int();
            } else if (conversion == 'u' || conversion == 'x') {
                emit8(0xbe);
                emit32(conversion == 'x' ? 16u : 10u);
                emit_builtin_call(5);
            } else if (conversion == 'c') {
                emit_builtin_call(0);
            } else {
                emit_builtin_call(6);
            }
        } else {
            emit_literal_write(&conversion, 1);
        }
    }
    while (peek().kind == TK_COMMA) {
        take();
        parse_expression();
    }
    accept(TK_RPAREN);
    expr_type = type_int;
}

static void parse_va_start(void) {
    if (!accept(TK_LPAREN)) {
        compile_error = 1;
        return;
    }
    token ap = take();
    if (ap.kind != TK_IDENT || !accept(TK_COMMA)) {
        kcc_error("va_start expects (ap, last)");
        return;
    }
    token last = take();
    accept(TK_RPAREN);
    int ap_index = find_local(ap.text);
    int last_index = find_local(last.text);
    if (ap_index < 0 || last_index < 0) {
        kcc_error("va_start: unknown parameter");
        return;
    }
    int offset = local_offset[last_index] + 4;
    emit8(0x8d);
    emit8(0x85);
    emit32((u32)offset);
    emit_push_eax();
    emit_local_store(ap_index);
    expr_type = type_void;
}

static void parse_va_arg(void) {
    if (!accept(TK_LPAREN)) {
        compile_error = 1;
        return;
    }
    token ap = take();
    if (ap.kind != TK_IDENT || !accept(TK_COMMA)) {
        kcc_error("va_arg expects (ap, type)");
        return;
    }
    int type = parse_type_name();
    accept(TK_RPAREN);
    int index = find_local(ap.text);
    if (index < 0) {
        kcc_error("va_arg: unknown va_list");
        return;
    }
    emit_local_load(index);
    emit_load_indirect(type);
    emit_local_load(index);
    emit_add_top(type_size(type));
    emit_local_store(index);
    emit_pop_eax();
    expr_type = type;
}

static void parse_va_end(void) {
    if (!accept(TK_LPAREN)) {
        compile_error = 1;
        return;
    }
    if (peek().kind == TK_IDENT) {
        take();
    }
    accept(TK_RPAREN);
    expr_type = type_void;
}

static void emit_reverse_arguments(int count) {
    for (int i = 0; i < count / 2; ++i) {
        int left = i * 4;
        int right = (count - 1 - i) * 4;
        emit8(0x8b);
        emit8(0x44);
        emit8(0x24);
        emit8((u8)left);
        emit8(0x8b);
        emit8(0x54);
        emit8(0x24);
        emit8((u8)right);
        emit8(0x89);
        emit8(0x54);
        emit8(0x24);
        emit8((u8)left);
        emit8(0x89);
        emit8(0x44);
        emit8(0x24);
        emit8((u8)right);
    }
}

static void parse_call_suffix(token name) {
    if (!strcmp(name.text, "printf")) {
        parse_printf();
        return;
    }
    if (!strcmp(name.text, "va_start")) {
        parse_va_start();
        return;
    }
    if (!strcmp(name.text, "va_arg")) {
        parse_va_arg();
        return;
    }
    if (!strcmp(name.text, "va_end")) {
        parse_va_end();
        return;
    }

    int local_index = find_local(name.text);
    int global_index = global_find(name.text);
    int function_index = function_find(name.text);
    int indirect = 0;
    int return_type = type_int;
    int callee_type = type_int;
    if (local_index >= 0 && type_is_function_pointer(local_type[local_index])) {
        indirect = 1;
        callee_type = local_type[local_index];
    } else if (global_index >= 0 && type_is_function_pointer(globals[global_index].type)) {
        indirect = 2;
        callee_type = globals[global_index].type;
    } else if (
        function_index >= 0
        && type_is_function(function_index >= 0 ? functions[function_index].type : type_int)) {
        callee_type = functions[function_index].type;
        return_type = type_return(callee_type);
    } else {
        function_index = function_get(name.text, type_function(type_int, 0, 0, 0));
        callee_type = functions[function_index].type;
        return_type = type_int;
    }
    if (indirect) {
        return_type = type_return(type_base(callee_type));
    }
    accept(TK_LPAREN);
    int arguments = 0;
    if (peek().kind != TK_RPAREN) {
        for (;;) {
            parse_expression();
            ++arguments;
            if (!accept(TK_COMMA)) {
                break;
            }
        }
    }
    accept(TK_RPAREN);
    emit_reverse_arguments(arguments);
    int builtin = indirect ? -1 : builtin_index(name.text);
    if (indirect == 1) {
        emit_local_load(local_index);
        emit_pop_eax();
        emit8(0xff);
        emit8(0xd0);
    } else if (indirect == 2) {
        emit_global_load(global_index);
        emit_pop_eax();
        emit8(0xff);
        emit8(0xd0);
    } else if (builtin >= 0) {
        emit_builtin_call(builtin);
    } else {
        emit_function_call_index(function_index);
    }
    if (arguments) {
        emit8(0x83);
        emit8(0xc4);
        emit8((u8)(arguments * 4));
    }
    expr_type = return_type;
}

/* --------------------------------------------------------------- expressions */

static int parse_lvalue_suffix(int type) {
    for (;;) {
        if (accept(TK_DOT) || accept(TK_ARROW)) {
            token field_name = take();
            if (field_name.kind != TK_IDENT) {
                kcc_error("expected a field name");
                break;
            }
            if (type_kind(type) == TY_PTR && type_kind(type_base(type)) == TY_STRUCT) {
                emit_load_indirect(type);
                type = type_base(type);
            }
            if (type_kind(type) != TY_STRUCT && type_kind(type) != TY_UNION) {
                kcc_error("field access on a non-aggregate");
                break;
            }
            int field = struct_field_find(type, field_name.text);
            if (field < 0) {
                kcc_error_name("unknown field", field_name.text);
                break;
            }
            emit_add_top(fields[field].offset);
            type = fields[field].type;
            continue;
        }
        if (accept(TK_LBRACK)) {
            int element = type_int;
            if (type_kind(type) == TY_ARRAY) {
                element = type_base(type);
            } else if (type_kind(type) == TY_PTR) {
                emit_load_indirect(type);
                element = type_base(type);
            } else {
                kcc_error("subscript on a non-array");
                element = type_int;
            }
            parse_expression();
            emit_push_imm(type_size(element));
            emit_binary(TK_STAR);
            emit_binary(TK_PLUS);
            type = element;
            accept(TK_RBRACK);
            continue;
        }
        break;
    }
    return type;
}

static int parse_lvalue(void) {
    int type = type_int;
    if (accept(TK_STAR)) {
        parse_expression();
        type = expr_type;
        if (!type_is_pointer(type)) {
            kcc_error("dereference of a non-pointer");
            type = type_int;
        } else {
            type = type_base(type);
        }
    } else if (peek().kind == TK_IDENT) {
        token name = take();
        int local_index = find_local(name.text);
        int global_index = global_find(name.text);
        int function_index = function_find(name.text);
        if (local_index >= 0) {
            emit_local_address(local_index);
            type = local_type[local_index];
        } else if (global_index >= 0) {
            emit_global_address(global_index);
            type = globals[global_index].type;
        } else if (function_index >= 0) {
            emit_function_address(function_index);
            type = functions[function_index].type;
        } else {
            kcc_error_name("undeclared variable", name.text);
            emit_push_imm(0);
            type = type_int;
        }
    } else if (accept(TK_LPAREN)) {
        type = parse_lvalue();
        accept(TK_RPAREN);
    } else {
        kcc_error("expected an lvalue");
        emit_push_imm(0);
    }
    return parse_lvalue_suffix(type);
}

static void parse_factor(void) {
    token t = peek();
    if (t.kind == TK_NUM) {
        take();
        emit_push_imm(t.value);
        expr_type = type_int;
        return;
    }
    if (t.kind == TK_STRING) {
        take();
        emit_string(t.text);
        expr_type = type_pointer(type_char);
        return;
    }
    if (t.kind == TK_SIZEOF) {
        take();
        int size = 4;
        if (accept(TK_LPAREN)) {
            int type = parse_type_name();
            size = type_size(type);
            accept(TK_RPAREN);
        } else if (peek().kind == TK_IDENT) {
            token name = take();
            int index = find_local(name.text);
            if (index >= 0) {
                size = type_size(local_type[index]);
            } else {
                int global = global_find(name.text);
                if (global >= 0) {
                    size = type_size(globals[global].type);
                }
            }
        }
        emit_push_imm(size);
        expr_type = type_int;
        return;
    }
    if (accept(TK_MINUS)) {
        parse_factor();
        emit_pop_eax();
        emit8(0xf7);
        emit8(0xd8);
        emit_push_eax();
        expr_type = type_int;
        return;
    }
    if (accept(TK_PLUS)) {
        parse_factor();
        expr_type = type_int;
        return;
    }
    if (accept(TK_NOT)) {
        parse_factor();
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        emit8(0x0f);
        emit8(0x94);
        emit8(0xc0);
        emit8(0x0f);
        emit8(0xb6);
        emit8(0xc0);
        emit_push_eax();
        expr_type = type_int;
        return;
    }
    if (accept(TK_TILDE)) {
        parse_factor();
        emit_pop_eax();
        emit8(0xf7);
        emit8(0xd0);
        emit_push_eax();
        expr_type = type_int;
        return;
    }
    if (accept(TK_AMP)) {
        int type = parse_lvalue();
        if (type_kind(type) == TY_FUNC) {
            expr_type = type_pointer(type);
        } else {
            expr_type = type_pointer(type);
        }
        return;
    }
    if (accept(TK_STAR)) {
        parse_factor();
        int type = type_base(expr_type);
        emit_load_indirect(type);
        expr_type = type;
        return;
    }
    if (t.kind == TK_INC || t.kind == TK_DEC) {
        int op = take().kind;
        int type = parse_lvalue();
        emit_dup_top();
        emit_load_indirect(type);
        emit_pop_eax();
        emit8(op == TK_INC ? 0x40 : 0x48);
        emit_push_eax();
        /* The duplicate address is still below the new value. Store it and
         * leave the new value as the result of ++/-- for the caller. */
        emit_store_indirect(type);
        emit_push_eax();
        expr_type = type;
        return;
    }
    if (t.kind == TK_IDENT) {
        token name = take();
        if (peek().kind == TK_LPAREN) {
            parse_call_suffix(name);
            if (expr_type != type_void && strcmp(name.text, "printf")) {
                emit_push_eax();
            }
            return;
        }
        int local_index = find_local(name.text);
        int global_index = global_find(name.text);
        int function_index = function_find(name.text);
        int type = type_int;
        if (local_index >= 0) {
            emit_local_address(local_index);
            type = local_type[local_index];
        } else if (global_index >= 0) {
            emit_global_address(global_index);
            type = globals[global_index].type;
        } else if (function_index >= 0) {
            emit_function_address(function_index);
            type = functions[function_index].type;
        } else {
            int constant = enum_const_find(name.text);
            if (constant != (-2147483647 - 1)) {
                emit_push_imm(constant);
                expr_type = type_int;
                return;
            }
            kcc_error_name("undeclared variable", name.text);
            emit_push_imm(0);
            expr_type = type_int;
            return;
        }
        if (peek().kind == TK_DOT || peek().kind == TK_ARROW || peek().kind == TK_LBRACK) {
            type = parse_lvalue_suffix(type);
        }
        if (peek().kind == TK_INC || peek().kind == TK_DEC) {
            int op = take().kind;
            if (type_kind(type) == TY_ARRAY || type_kind(type) == TY_FUNC) {
                kcc_error("++/-- requires a scalar lvalue");
                emit_pop_eax();
                emit_push_imm(0);
                expr_type = type_int;
                return;
            }
            emit_postfix_update(type, op);
            expr_type = type;
            return;
        }
        if (type_kind(type) == TY_FUNC) {
            expr_type = type_pointer(type);
        } else if (type_kind(type) == TY_ARRAY) {
            expr_type = type_pointer(type_base(type));
        } else {
            emit_load_indirect(type);
            expr_type = type;
        }
        return;
    }
    if (accept(TK_LPAREN)) {
        parse_expression();
        accept(TK_RPAREN);
        return;
    }
    kcc_error("expected an expression");
    emit_push_imm(0);
    expr_type = type_int;
}

static void parse_term(void) {
    parse_factor();
    while (peek().kind == TK_STAR || peek().kind == TK_SLASH || peek().kind == TK_PERCENT) {
        int op = take().kind;
        parse_factor();
        emit_binary(op);
        expr_type = type_int;
    }
}

static void parse_additive(void) {
    parse_term();
    while (peek().kind == TK_PLUS || peek().kind == TK_MINUS) {
        int op = take().kind;
        parse_term();
        emit_binary(op);
        expr_type = type_int;
    }
}

static void parse_shift(void) {
    parse_additive();
    while (peek().kind == TK_LSHIFT || peek().kind == TK_RSHIFT) {
        int op = take().kind;
        parse_additive();
        emit_binary(op);
        expr_type = type_int;
    }
}

static void parse_relational(void) {
    parse_shift();
    while (peek().kind == TK_LT || peek().kind == TK_LE || peek().kind == TK_GT || peek().kind == TK_GE) {
        int op = take().kind;
        parse_shift();
        emit_binary(op);
        expr_type = type_int;
    }
}

static void parse_equality(void) {
    parse_relational();
    while (peek().kind == TK_EQ || peek().kind == TK_NE) {
        int op = take().kind;
        parse_relational();
        emit_binary(op);
        expr_type = type_int;
    }
}

static void parse_bitand(void) {
    parse_equality();
    while (peek().kind == TK_AMP) {
        take();
        parse_equality();
        emit_binary(TK_AMP);
        expr_type = type_int;
    }
}

static void parse_bitxor(void) {
    parse_bitand();
    while (peek().kind == TK_XOR) {
        take();
        parse_bitand();
        emit_binary(TK_XOR);
        expr_type = type_int;
    }
}

static void parse_bitor(void) {
    parse_bitxor();
    while (peek().kind == TK_BITOR) {
        take();
        parse_bitxor();
        emit_binary(TK_BITOR);
        expr_type = type_int;
    }
}

static void parse_logical_and(void) {
    parse_bitor();
    while (peek().kind == TK_ANDAND) {
        take();
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        u32 skip = emit_jz();
        parse_bitor();
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        emit8(0x0f);
        emit8(0x95);
        emit8(0xc0);
        emit8(0x0f);
        emit8(0xb6);
        emit8(0xc0);
        u32 end = emit_jump(0xe9);
        patch_jump(skip, code_length);
        emit8(0x31);
        emit8(0xc0);
        patch_jump(end, code_length);
        emit_push_eax();
        expr_type = type_int;
    }
}

static void parse_logical_or(void) {
    parse_logical_and();
    while (peek().kind == TK_OROR) {
        take();
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        u32 skip = emit_jnz();
        parse_logical_and();
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        emit8(0x0f);
        emit8(0x95);
        emit8(0xc0);
        emit8(0x0f);
        emit8(0xb6);
        emit8(0xc0);
        u32 end = emit_jump(0xe9);
        patch_jump(skip, code_length);
        emit8(0xb8);
        emit32(1);
        patch_jump(end, code_length);
        emit_push_eax();
        expr_type = type_int;
    }
}

static void parse_expression(void) {
    parse_logical_or();
}

/* ------------------------------------------------------------------ statements */

#define LOOP_MAX 16
#define LOOP_PATCHES 128
static int loop_depth;
static u32 loop_continue[LOOP_MAX];
static int loop_continue_known[LOOP_MAX];
static u32 loop_breaks[LOOP_MAX][LOOP_PATCHES];
static int loop_break_count[LOOP_MAX];
static u32 loop_continues[LOOP_MAX][LOOP_PATCHES];
static int loop_continue_count[LOOP_MAX];

#define BREAK_MAX 32
static int break_kind[BREAK_MAX];
static u32 break_fields[BREAK_MAX][LOOP_PATCHES];
static int break_count[BREAK_MAX];
static int break_depth;

static void break_push(int kind) {
    if (break_depth >= BREAK_MAX) {
        compile_error = 1;
        return;
    }
    break_kind[break_depth] = kind;
    break_count[break_depth] = 0;
    ++break_depth;
}

static void break_add(u32 field) {
    if (break_depth <= 0) {
        kcc_error("'break' outside a loop or switch");
        return;
    }
    int level = break_depth - 1;
    if (break_count[level] < LOOP_PATCHES) {
        break_fields[level][break_count[level]++] = field;
    } else {
        compile_error = 1;
    }
}

static void break_pop(u32 target) {
    if (break_depth <= 0) {
        return;
    }
    --break_depth;
    for (int i = 0; i < break_count[break_depth]; ++i) {
        patch_jump(break_fields[break_depth][i], target);
    }
}

static void loop_push(int continue_known, u32 continue_target) {
    if (loop_depth >= LOOP_MAX) {
        compile_error = 1;
        return;
    }
    loop_continue[loop_depth] = continue_target;
    loop_continue_known[loop_depth] = continue_known;
    loop_break_count[loop_depth] = 0;
    loop_continue_count[loop_depth] = 0;
    ++loop_depth;
    break_push(0);
}

static void loop_set_continue(u32 target) {
    if (loop_depth) {
        loop_continue[loop_depth - 1] = target;
        loop_continue_known[loop_depth - 1] = 1;
    }
}

static void loop_pop(u32 break_target) {
    if (!loop_depth) {
        return;
    }
    --loop_depth;
    break_pop(break_target);
    if (loop_continue_known[loop_depth]) {
        for (int i = 0; i < loop_continue_count[loop_depth]; ++i) {
            patch_jump(loop_continues[loop_depth][i], loop_continue[loop_depth]);
        }
    }
}

#define LABEL_MAX 128
#define LABEL_PATCH_MAX 64

typedef struct {
    char name[32];
    u32 offset;
    u32 patches[LABEL_PATCH_MAX];
    int patch_count;
    int defined;
} kcc_label_t;

static kcc_label_t labels[LABEL_MAX];
static int label_count;

static void labels_reset(void) {
    label_count = 0;
    memset(labels, 0, sizeof(labels));
}

static int label_get(const char* name) {
    for (int i = 0; i < label_count; ++i) {
        if (!strcmp(labels[i].name, name)) {
            return i;
        }
    }
    if (label_count >= LABEL_MAX) {
        kcc_error("too many labels");
        return -1;
    }
    strncpy(labels[label_count].name, name, sizeof(labels[0].name) - 1);
    labels[label_count].name[sizeof(labels[0].name) - 1] = 0;
    return label_count++;
}

static void label_define(const char* name) {
    int index = label_get(name);
    if (index < 0) {
        return;
    }
    if (labels[index].defined) {
        kcc_error_name("duplicate label", name);
        return;
    }
    labels[index].defined = 1;
    labels[index].offset = code_length;
    for (int i = 0; i < labels[index].patch_count; ++i) {
        patch_jump(labels[index].patches[i], code_length);
    }
}

static void label_goto(const char* name) {
    int index = label_get(name);
    if (index < 0) {
        return;
    }
    u32 field = emit_jump(0xe9);
    if (labels[index].defined) {
        patch_jump(field, labels[index].offset);
    } else if (labels[index].patch_count < LABEL_PATCH_MAX) {
        labels[index].patches[labels[index].patch_count++] = field;
    } else {
        kcc_error("too many goto references");
    }
}

static void labels_finish(void) {
    for (int i = 0; i < label_count; ++i) {
        if (!labels[i].defined) {
            kcc_error_name("undefined label", labels[i].name);
        }
    }
}

static void parse_statement(void);

#define SWITCH_MAX 16
#define SWITCH_CASES 64

typedef struct {
    int temp_local;
    u32 entry_jump;
    u32 case_offsets[SWITCH_CASES];
    int case_values[SWITCH_CASES];
    int case_count;
    u32 default_offset;
    int has_default;
} switch_ctx_t;

static switch_ctx_t switches[SWITCH_MAX];
static int switch_depth;

static void parse_switch(void) {
    if (!accept(TK_LPAREN)) {
        compile_error = 1;
        return;
    }
    parse_expression();
    accept(TK_RPAREN);
    if (switch_depth >= SWITCH_MAX) {
        kcc_error("too many nested switches");
        return;
    }
    char temp_name[32];
    snprintf(temp_name, sizeof(temp_name), "__kcc_sw_%d", switch_depth);
    int temp = declare_local(temp_name, type_int);
    if (temp < 0) {
        return;
    }
    emit_local_store(temp);

    switch_ctx_t* ctx = &switches[switch_depth++];
    ctx->temp_local = temp;
    ctx->case_count = 0;
    ctx->has_default = 0;
    ctx->default_offset = 0;
    ctx->entry_jump = emit_jump(0xe9);

    break_push(1);
    parse_statement();
    u32 normal_exit = emit_jump(0xe9);
    u32 dispatch = code_length;
    patch_jump(ctx->entry_jump, dispatch);

    for (int i = 0; i < ctx->case_count; ++i) {
        emit_local_load(temp);
        emit_push_imm(ctx->case_values[i]);
        emit_binary(TK_EQ);
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        u32 jump = emit_jnz();
        patch_jump(jump, ctx->case_offsets[i]);
    }
    if (ctx->has_default) {
        u32 jump = emit_jump(0xe9);
        patch_jump(jump, ctx->default_offset);
    }
    u32 end = code_length;
    patch_jump(normal_exit, end);
    break_pop(end);
    --switch_depth;
}

static int assignment_operator(token_kind kind) {
    if (kind == TK_ASSIGN) {
        return TK_ASSIGN;
    }
    if (kind == TK_PLUS_ASSIGN) {
        return TK_PLUS;
    }
    if (kind == TK_MINUS_ASSIGN) {
        return TK_MINUS;
    }
    if (kind == TK_STAR_ASSIGN) {
        return TK_STAR;
    }
    if (kind == TK_SLASH_ASSIGN) {
        return TK_SLASH;
    }
    if (kind == TK_PERCENT_ASSIGN) {
        return TK_PERCENT;
    }
    return 0;
}

static void parse_assignment_statement(void) {
    int type = parse_lvalue();
    if (peek().kind == TK_INC || peek().kind == TK_DEC) {
        int op = take().kind;
        emit_dup_top();
        emit_load_indirect(type);
        emit_pop_eax();
        emit8(op == TK_INC ? 0x40 : 0x48);
        emit_push_eax();
        emit_store_indirect(type);
        accept(TK_SEMI);
        return;
    }
    int op = assignment_operator(peek().kind);
    if (!op) {
        kcc_error("expected an assignment");
        accept(TK_SEMI);
        return;
    }
    take();
    if (op == TK_ASSIGN) {
        parse_expression();
        emit_store_indirect(type);
    } else {
        emit_dup_top();
        emit_load_indirect(type);
        parse_expression();
        emit_binary(op);
        emit_store_indirect(type);
    }
    accept(TK_SEMI);
}

static void parse_declaration_statement(void) {
    decl_spec_t spec;
    parse_decl_spec(&spec);
    if (accept(TK_SEMI)) {
        return;
    }
    for (;;) {
        decl_info_t info;
        parse_declarator(spec.type, 0, &info);
        if (!info.name[0]) {
            kcc_error("expected a variable name");
            break;
        }
        if (spec.is_typedef) {
            typedef_add(info.name, info.type);
        } else if (type_kind(info.type) == TY_FUNC) {
            function_get(info.name, info.type);
        } else {
            int index = declare_local(info.name, info.type);
            if (accept(TK_ASSIGN)) {
                if (type_kind(local_type[index]) == TY_ARRAY) {
                    kcc_error("array initialisers are not supported yet");
                    parse_expression();
                } else {
                    parse_expression();
                    emit_local_store(index);
                }
            }
        }
        if (!accept(TK_COMMA)) {
            break;
        }
    }
    accept(TK_SEMI);
}

static void parse_statement(void) {
    token t = peek();
    if (t.kind == TK_IDENT && peek2().kind == TK_COLON) {
        token name = take();
        take();
        label_define(name.text);
        if (peek().kind != TK_RBRACE && peek().kind != TK_EOF) {
            parse_statement();
        }
        return;
    }
    if (t.kind == TK_CASE) {
        take();
        int value = const_expression();
        accept(TK_COLON);
        if (switch_depth <= 0) {
            kcc_error("'case' outside a switch");
            return;
        }
        switch_ctx_t* ctx = &switches[switch_depth - 1];
        if (ctx->case_count >= SWITCH_CASES) {
            kcc_error("too many case labels");
            return;
        }
        ctx->case_values[ctx->case_count] = value;
        ctx->case_offsets[ctx->case_count] = code_length;
        ++ctx->case_count;
        return;
    }
    if (t.kind == TK_DEFAULT) {
        take();
        accept(TK_COLON);
        if (switch_depth <= 0) {
            kcc_error("'default' outside a switch");
            return;
        }
        switch_ctx_t* ctx = &switches[switch_depth - 1];
        if (ctx->has_default) {
            kcc_error("duplicate default label");
            return;
        }
        ctx->has_default = 1;
        ctx->default_offset = code_length;
        return;
    }
    if (t.kind == TK_GOTO) {
        take();
        token name = take();
        accept(TK_SEMI);
        label_goto(name.text);
        return;
    }
    if (t.kind == TK_LBRACE) {
        take();
        while (peek().kind != TK_RBRACE && peek().kind != TK_EOF && !compile_error) {
            parse_statement();
        }
        accept(TK_RBRACE);
        return;
    }
    if (is_decl_start()) {
        parse_declaration_statement();
        return;
    }
    if (t.kind == TK_SWITCH) {
        take();
        parse_switch();
        return;
    }
    if (t.kind == TK_FOR) {
        take();
        if (!accept(TK_LPAREN)) {
            compile_error = 1;
        }
        if (peek().kind != TK_SEMI) {
            parse_statement();
        } else {
            take();
        }
        u32 condition_start = code_length;
        int has_condition = peek().kind != TK_SEMI;
        if (has_condition) {
            parse_expression();
            emit_pop_eax();
            emit8(0x85);
            emit8(0xc0);
        }
        accept(TK_SEMI);
        u32 exit_patch = has_condition ? emit_jz() : 0;
        u32 skip_increment = emit_jump(0xe9);
        u32 increment = code_length;
        int has_increment = peek().kind != TK_RPAREN;
        if (has_increment) {
            parse_expression();
            emit_pop_eax();
        }
        accept(TK_RPAREN);
        u32 back = emit_jump(0xe9);
        patch_jump(back, condition_start);
        u32 body = code_length;
        patch_jump(skip_increment, body);
        loop_push(1, increment);
        parse_statement();
        u32 after_body = emit_jump(0xe9);
        patch_jump(after_body, increment);
        loop_pop(code_length);
        if (has_condition) {
            patch_jump(exit_patch, code_length);
        }
        return;
    }
    if (t.kind == TK_RETURN) {
        take();
        if (peek().kind != TK_SEMI) {
            parse_expression();
            emit_pop_eax();
        } else {
            emit8(0x31);
            emit8(0xc0);
        }
        u32 field = emit_jump(0xe9);
        if (return_patch_count < (int)(sizeof(return_patches) / sizeof(return_patches[0]))) {
            return_patches[return_patch_count++] = field;
        } else {
            compile_error = 1;
        }
        accept(TK_SEMI);
        return;
    }
    if (t.kind == TK_IF) {
        take();
        if (!accept(TK_LPAREN)) {
            compile_error = 1;
        }
        parse_expression();
        accept(TK_RPAREN);
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        u32 skip = emit_jz();
        parse_statement();
        u32 after = emit_jump(0xe9);
        patch_jump(skip, code_length);
        if (accept(TK_ELSE)) {
            parse_statement();
        }
        patch_jump(after, code_length);
        return;
    }
    if (t.kind == TK_WHILE) {
        u32 loop_start = code_length;
        take();
        accept(TK_LPAREN);
        parse_expression();
        accept(TK_RPAREN);
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        u32 skip = emit_jz();
        loop_push(1, loop_start);
        parse_statement();
        u32 back = emit_jump(0xe9);
        patch_jump(back, loop_start);
        loop_pop(code_length);
        patch_jump(skip, code_length);
        return;
    }
    if (t.kind == TK_DO) {
        take();
        u32 body = code_length;
        loop_push(0, 0);
        parse_statement();
        accept(TK_WHILE);
        accept(TK_LPAREN);
        u32 condition = code_length;
        loop_set_continue(condition);
        parse_expression();
        accept(TK_RPAREN);
        accept(TK_SEMI);
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0);
        u32 back = emit_jnz();
        patch_jump(back, body);
        loop_pop(code_length);
        return;
    }
    if (t.kind == TK_BREAK || t.kind == TK_CONTINUE) {
        int is_break = t.kind == TK_BREAK;
        take();
        accept(TK_SEMI);
        if (is_break) {
            if (!break_depth) {
                kcc_error("'break' outside a loop or switch");
                return;
            }
            break_add(emit_jump(0xe9));
            return;
        }
        if (!loop_depth) {
            kcc_error("'continue' outside a loop");
            return;
        }
        u32 field = emit_jump(0xe9);
        int level = loop_depth - 1;
        if (loop_continue_count[level] < LOOP_PATCHES) {
            loop_continues[level][loop_continue_count[level]++] = field;
        }
        return;
    }
    if (t.kind == TK_STAR) {
        parse_assignment_statement();
        return;
    }
    if (t.kind == TK_INC || t.kind == TK_DEC) {
        int op = take().kind;
        int type = parse_lvalue();
        emit_dup_top();
        emit_load_indirect(type);
        emit_pop_eax();
        emit8(op == TK_INC ? 0x40 : 0x48);
        emit_push_eax();
        emit_store_indirect(type);
        accept(TK_SEMI);
        return;
    }
    if (t.kind == TK_IDENT) {
        token_kind next = peek2().kind;
        if (next == TK_ASSIGN || next == TK_PLUS_ASSIGN || next == TK_MINUS_ASSIGN || next == TK_STAR_ASSIGN
            || next == TK_SLASH_ASSIGN || next == TK_PERCENT_ASSIGN || next == TK_INC || next == TK_DEC
            || next == TK_DOT || next == TK_ARROW || next == TK_LBRACK) {
            parse_assignment_statement();
            return;
        }
        if (next == TK_LPAREN) {
            token name = take();
            parse_call_suffix(name);
            if (peek().kind == TK_SEMI) {
                take();
            }
            return;
        }
    }
    if (t.kind == TK_SEMI) {
        take();
        return;
    }
    parse_expression();
    emit_pop_eax();
    accept(TK_SEMI);
}

/* --------------------------------------------------------------- top level */

static u32 emit_frame_prologue(void) {
    emit8(0x55);
    emit8(0x89);
    emit8(0xe5);
    emit8(0x81);
    emit8(0xec);
    u32 field = code_length;
    emit32(0);
    return field;
}

static void write_global_int(int index, int value) {
    u32 offset = globals[index].offset;
    int size = type_size(globals[index].type);
    if (offset + (u32)size > GLOBAL_DATA_MAX) {
        compile_error = 1;
        return;
    }
    for (int i = 0; i < size && i < 4; ++i) {
        global_data[offset + (u32)i] = (u8)((u32)value >> (i * 8));
    }
}

static void add_global_reloc(u32 offset, int kind, int target) {
    if (global_reloc_count >= GLOBAL_RELOC_MAX) {
        compile_error = 1;
        return;
    }
    global_relocs[global_reloc_count].offset = offset;
    global_relocs[global_reloc_count].kind = kind;
    global_relocs[global_reloc_count].target = target;
    ++global_reloc_count;
}

static void parse_global_initializer(int index) {
    int type = globals[index].type;
    u32 offset = globals[index].offset;
    if (type_kind(type) == TY_ARRAY) {
        int element = type_base(type);
        int count = types[type].count;
        if (peek().kind == TK_STRING && type_kind(element) == TY_CHAR) {
            token text = take();
            int length = (int)strlen(text.text);
            for (int i = 0; i < count; ++i) {
                global_data[offset + (u32)i] = i < length ? (u8)text.text[i] : 0;
            }
            if (length >= count) {
                kcc_error("string initialiser is too long");
            }
            return;
        }
        if (accept(TK_LBRACE)) {
            int i = 0;
            while (peek().kind != TK_RBRACE && peek().kind != TK_EOF) {
                if (i < count) {
                    int value = const_expression();
                    if (offset + (u32)(i * type_size(element)) + (u32)type_size(element) > GLOBAL_DATA_MAX) {
                        compile_error = 1;
                        break;
                    }
                    for (int b = 0; b < type_size(element) && b < 4; ++b) {
                        global_data[offset + (u32)(i * type_size(element)) + (u32)b] =
                            (u8)((u32)value >> (b * 8));
                    }
                } else {
                    (void)const_expression();
                }
                ++i;
                if (!accept(TK_COMMA)) {
                    break;
                }
            }
            accept(TK_RBRACE);
            return;
        }
        kcc_error("expected an array initialiser");
        return;
    }
    if (type_kind(type) == TY_STRUCT || type_kind(type) == TY_UNION) {
        if (!accept(TK_LBRACE)) {
            kcc_error("expected an aggregate initialiser");
            return;
        }
        int field_index = 0;
        while (peek().kind != TK_RBRACE && peek().kind != TK_EOF) {
            if (field_index >= types[type].field_count) {
                (void)const_expression();
            } else {
                int field = types[type].field_start + field_index;
                int value = 0;
                if (peek().kind == TK_STRING && type_kind(fields[field].type) == TY_PTR
                    && type_kind(type_base(fields[field].type)) == TY_CHAR) {
                    token text = take();
                    u32 string_offset = string_pool_add(text.text, (u32)strlen(text.text));
                    add_global_reloc(offset + (u32)fields[field].offset, 1, (int)string_offset);
                    ++field_index;
                    if (!accept(TK_COMMA)) {
                        break;
                    }
                    continue;
                }
                value = const_expression();
                int size = type_size(fields[field].type);
                u32 at = offset + (u32)fields[field].offset;
                for (int b = 0; b < size && b < 4; ++b) {
                    global_data[at + (u32)b] = (u8)((u32)value >> (b * 8));
                }
            }
            ++field_index;
            if (!accept(TK_COMMA)) {
                break;
            }
        }
        accept(TK_RBRACE);
        return;
    }
    if (peek().kind == TK_STRING) {
        if (type_kind(type) != TY_PTR || type_kind(type_base(type)) != TY_CHAR) {
            kcc_error("string initialiser for a non-character pointer");
        }
        token text = take();
        u32 string_offset = string_pool_add(text.text, (u32)strlen(text.text));
        write_global_int(index, 0);
        add_global_reloc(offset, 1, (int)string_offset);
        return;
    }
    if (accept(TK_AMP)) {
        token name = take();
        int function = function_find(name.text);
        int global = global_find(name.text);
        write_global_int(index, 0);
        if (function >= 0) {
            add_global_reloc(offset, 2, function);
        } else if (global >= 0) {
            add_global_reloc(offset, 3, global);
        } else {
            kcc_error_name("unknown address", name.text);
        }
        return;
    }
    if (peek().kind == TK_IDENT) {
        token name = take();
        int function = function_find(name.text);
        if (function >= 0 && type_is_function_pointer(type)) {
            write_global_int(index, 0);
            add_global_reloc(offset, 2, function);
            return;
        }
        int constant = enum_const_find(name.text);
        if (constant != (-2147483647 - 1)) {
            write_global_int(index, constant);
            return;
        }
        int global = global_find(name.text);
        if (global >= 0 && type_is_pointer(type)) {
            write_global_int(index, 0);
            add_global_reloc(offset, 3, global);
            return;
        }
        kcc_error_name("unknown initialiser", name.text);
        return;
    }
    write_global_int(index, const_expression());
}

static void parse_function_definition(decl_info_t* info) {
    int symbol = function_get(info->name, info->type);
    if (functions[symbol].defined) {
        kcc_error_name("duplicate function", info->name);
        return;
    }
    functions[symbol].defined = 1;
    functions[symbol].offset = code_length;
    local_count = 0;
    frame_size = 0;
    function_param_count = 0;
    return_patch_count = 0;
    loop_depth = 0;
    switch_depth = 0;
    break_depth = 0;
    labels_reset();
    for (int i = 0; i < info->param_count; ++i) {
        if (!info->param_names[i][0]) {
            kcc_error("function parameter needs a name");
            continue;
        }
        declare_parameter(info->param_names[i], info->param_types[i]);
    }
    if (!accept(TK_LBRACE)) {
        kcc_error("expected '{' after function header");
        return;
    }
    u32 frame_field = emit_frame_prologue();
    while (peek().kind != TK_RBRACE && peek().kind != TK_EOF && !compile_error) {
        parse_statement();
    }
    accept(TK_RBRACE);
    labels_finish();
    emit8(0x31);
    emit8(0xc0);
    u32 epilogue = code_length;
    emit8(0x89);
    emit8(0xec);
    emit8(0x5d);
    emit8(0xc3);
    for (int i = 0; i < return_patch_count; ++i) {
        patch_jump(return_patches[i], epilogue);
    }
    put32(code + frame_field, (u32)frame_size);
}

static void parse_external(void) {
    decl_spec_t spec;
    parse_decl_spec(&spec);
    if (accept(TK_SEMI)) {
        return;
    }
    if (spec.is_typedef) {
        for (;;) {
            decl_info_t info;
            parse_declarator(spec.type, 0, &info);
            if (info.name[0]) {
                typedef_add(info.name, info.type);
            }
            if (!accept(TK_COMMA)) {
                break;
            }
        }
        accept(TK_SEMI);
        return;
    }
    for (;;) {
        decl_info_t info;
        parse_declarator(spec.type, 0, &info);
        if (!info.name[0]) {
            kcc_error("expected a declaration name");
            while (peek().kind != TK_SEMI && peek().kind != TK_EOF) {
                take();
            }
            accept(TK_SEMI);
            return;
        }
        if (type_kind(info.type) == TY_FUNC) {
            if (peek().kind == TK_LBRACE) {
                parse_function_definition(&info);
                return;
            }
            function_get(info.name, info.type);
            accept(TK_SEMI);
            return;
        }
        int index = global_register(info.name, info.type, spec.is_extern);
        if (accept(TK_ASSIGN)) {
            parse_global_initializer(index);
        }
        if (!accept(TK_COMMA)) {
            break;
        }
    }
    accept(TK_SEMI);
}

static void kcc_parse_translation_unit(void) {
    while (peek().kind != TK_EOF && !compile_error) {
        parse_external();
    }
}

static void emit_start_thunk(void) {
    emit8(0x8b);
    emit8(0x04);
    emit8(0x24);
    emit8(0x8b);
    emit8(0x54);
    emit8(0x24);
    emit8(0x04);
    emit8(0x52);
    emit8(0x50);
    main_call_field = emit_jump(0xe8);
    emit8(0x89);
    emit8(0xc3);
    emit8(0x31);
    emit8(0xc0);
    emit8(0xcd);
    emit8(0x80);
    emit8(0x0f);
    emit8(0x0b);
}

/* ------------------------------------------------------------ final layout */

static void patch32(u32 field, u32 value) {
    code[field] = (u8)value;
    code[field + 1] = (u8)(value >> 8);
    code[field + 2] = (u8)(value >> 16);
    code[field + 3] = (u8)(value >> 24);
}

static void kcc_finish_program(void) {
    int main_function = function_find("main");
    if (main_function < 0 || !functions[main_function].defined) {
        kcc_error("no 'main' function");
        return;
    }
    patch_jump(main_call_field, functions[main_function].offset);

    static const u8 putchar_thunk[] = { 0x55, 0x89, 0xe5, 0xb8, 0x17, 0, 0, 0, 0xbb, 1,    0,    0,   0,
                                        0x8d, 0x4d, 0x08, 0xba, 1,    0, 0, 0, 0xcd, 0x80, 0x5d, 0xc3 };
    static const u8 write_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0x8b, 0x4c, 0x24, 0x08, 0x8b, 0x54,
                                      0x24, 0x0c, 0xb8, 0x17, 0,    0,    0,    0xcd, 0x80, 0xc3 };
    static const u8 sleep_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0xb8, 0x34, 0, 0, 0, 0xcd, 0x80, 0xc3 };
    static const u8 exit_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0x31, 0xc0, 0xcd, 0x80, 0xc3 };
    static const u8 getchar_thunk[] = { 0x83, 0xec, 0x04, 0xb8, 0x16, 0,    0,    0,    0x31,
                                        0xdb, 0x89, 0xe1, 0xba, 1,    0,    0,    0xcd, 0x80,
                                        0x0f, 0xb6, 0x04, 0x24, 0x83, 0xc4, 0x04, 0xc3 };
    static const u8 print_int_thunk[] = { 0x55, 0x89, 0xe5, 0x83, 0xec, 0x24, 0x89, 0x65, 0xec, 0x8d, 0x7c,
                                          0x24, 0x1f, 0x31, 0xc9, 0x31, 0xd2, 0xf7, 0xf6, 0x83, 0xfa, 0x0a,
                                          0x7c, 0x03, 0x83, 0xc2, 0x07, 0x80, 0xc2, 0x30, 0x88, 0x17, 0x4f,
                                          0x41, 0x85, 0xc0, 0x75, 0xe9, 0x47, 0x89, 0x4d, 0xf4, 0xb8, 0x17,
                                          0,    0,    0,    0xbb, 1,    0,    0,    0,    0x89, 0xf9, 0x8b,
                                          0x55, 0xf4, 0xcd, 0x80, 0xc9, 0xc3 };
    static const u8 print_str_thunk[] = { 0x55, 0x89, 0xe5, 0x53, 0x50, 0x89, 0xc1, 0x31, 0xd2,
                                          0x80, 0x39, 0x00, 0x74, 0x04, 0x42, 0x41, 0xeb, 0xf7,
                                          0x58, 0x89, 0xc1, 0xb8, 0x17, 0,    0,    0,    0xbb,
                                          1,    0,    0,    0,    0xcd, 0x80, 0x5b, 0xc9, 0xc3 };
    static const u8 read_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0x8b, 0x4c, 0x24, 0x08, 0x8b, 0x54,
                                     0x24, 0x0c, 0xb8, 0x16, 0,    0,    0,    0xcd, 0x80, 0xc3 };
    static const u8 open_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0x8b, 0x4c, 0x24, 0x08,
                                     0xb8, 0x14, 0,    0,    0,    0xcd, 0x80, 0xc3 };
    static const u8 close_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0xb8, 0x15, 0, 0, 0, 0xcd, 0x80, 0xc3 };
    const u8* thunks[KCC_BUILTINS] = { putchar_thunk, write_thunk,     sleep_thunk,     exit_thunk,
                                       getchar_thunk, print_int_thunk, print_str_thunk, read_thunk,
                                       open_thunk,    close_thunk };
    const u32 sizes[KCC_BUILTINS] = { sizeof(putchar_thunk),   sizeof(write_thunk),   sizeof(sleep_thunk),
                                      sizeof(exit_thunk),      sizeof(getchar_thunk), sizeof(print_int_thunk),
                                      sizeof(print_str_thunk), sizeof(read_thunk),    sizeof(open_thunk),
                                      sizeof(close_thunk) };
    for (int i = 0; i < KCC_BUILTINS; ++i) {
        builtin_offset[i] = code_length;
        for (u32 b = 0; b < sizes[i]; ++b) {
            emit8(thunks[i][b]);
        }
    }
    for (u32 i = 0; i < call_count; ++i) {
        if (call_is_function[i]) {
            int index = (int)call_targets[i];
            if (index < 0 || index >= function_count || !functions[index].defined) {
                if (!compile_error) {
                    char line[128];
                    int n = snprintf(
                        line,
                        sizeof(line),
                        "kcc: undefined function '%s'\n",
                        index >= 0 && index < function_count ? functions[index].name : "?");
                    if (n > 0) {
                        write(2, line, (u32)n);
                    }
                    compile_error = 1;
                }
                continue;
            }
            patch_jump(call_fields[i], functions[index].offset);
        } else {
            int builtin = call_targets[i];
            if (builtin >= 0 && builtin < KCC_BUILTINS) {
                patch_jump(call_fields[i], builtin_offset[builtin]);
            }
        }
    }

    string_base = 0x40000000u + code_length;
    for (u32 i = 0; i < string_patch_count; ++i) {
        u32 address = string_base + string_patch_offsets[i];
        patch32(string_patch_fields[i], address);
    }
    for (u32 i = 0; i < string_pool_length; ++i) {
        emit8(string_pool[i]);
    }

    global_base = 0x40000000u + (u32)align_up((int)code_length, 4096);
    for (int i = 0; i < global_patch_count; ++i) {
        int index = global_patch_indices[i];
        if (!globals[index].defined) {
            kcc_error_name("undefined global", globals[index].name);
            continue;
        }
        patch32(global_patch_fields[i], global_base + globals[index].offset);
    }
    for (int i = 0; i < func_addr_patch_count; ++i) {
        int index = func_addr_patches[i].function;
        if (index < 0 || index >= function_count || !functions[index].defined) {
            kcc_error_name(
                "undefined function pointer target",
                index >= 0 && index < function_count ? functions[index].name : "?");
            continue;
        }
        patch32(func_addr_patches[i].field, 0x40000000u + functions[index].offset);
    }
    for (int i = 0; i < global_reloc_count; ++i) {
        kcc_global_reloc_t* reloc = &global_relocs[i];
        u32 value = 0;
        if (reloc->kind == 1) {
            value = string_base + (u32)reloc->target;
        } else if (reloc->kind == 2) {
            if (reloc->target < 0 || reloc->target >= function_count || !functions[reloc->target].defined) {
                kcc_error("undefined function in global initialiser");
                continue;
            }
            value = 0x40000000u + functions[reloc->target].offset;
        } else if (reloc->kind == 3) {
            if (reloc->target < 0 || reloc->target >= global_count || !globals[reloc->target].defined) {
                kcc_error("undefined global in initialiser");
                continue;
            }
            value = global_base + globals[reloc->target].offset;
        }
        if (reloc->offset + 4 <= GLOBAL_DATA_MAX) {
            global_data[reloc->offset] = (u8)value;
            global_data[reloc->offset + 1] = (u8)(value >> 8);
            global_data[reloc->offset + 2] = (u8)(value >> 16);
            global_data[reloc->offset + 3] = (u8)(value >> 24);
        }
    }
}

/* ---------------------------------------------------------------- ELF32 out */

static void put32(u8* p, u32 value) {
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
    p[2] = (u8)(value >> 16);
    p[3] = (u8)(value >> 24);
}

/* Minimal ET_EXEC ELF32: one R+X PT_LOAD at the same base as user.ld.
 * The kernel ELF loader only needs e_entry and the program header. */
static int write_elf(const char* path) {
    if (!path || !code_length) {
        return 0;
    }
    int fd = open(path, KOS_O_CREATE | KOS_O_WRITE | KOS_O_TRUNC);
    if (fd < 0) {
        char line[128];
        int n = snprintf(line, sizeof(line), "kcc: cannot create output (%d)\n", fd);
        write(1, line, (u32)n);
        return 0;
    }
    int segments = global_data_length ? 2 : 1;
    u32 header_size = 52u + (u32)segments * 32u;
    u32 data_address = 0x40000000u + (u32)align_up((int)code_length, 4096);
    u8 head[52 + 64];
    memset(head, 0, sizeof(head));
    head[0] = 0x7f;
    head[1] = 'E';
    head[2] = 'L';
    head[3] = 'F';
    head[4] = 1;
    head[5] = 1;
    head[6] = 1;
    head[16] = 2;
    head[18] = 3;
    put32(head + 20, 1);
    put32(head + 24, 0x40000000u);
    put32(head + 28, 52);
    head[40] = 52;
    head[42] = 32;
    head[44] = (u8)segments;
    u8* ph = head + 52;
    put32(ph, 1);
    put32(ph + 4, header_size);
    put32(ph + 8, 0x40000000u);
    put32(ph + 12, 0x40000000u);
    put32(ph + 16, code_length);
    put32(ph + 20, code_length);
    put32(ph + 24, 5);
    put32(ph + 28, 1);
    if (segments == 2) {
        ph += 32;
        put32(ph, 1);
        put32(ph + 4, header_size + code_length);
        put32(ph + 8, data_address);
        put32(ph + 12, data_address);
        put32(ph + 16, global_data_length);
        put32(ph + 20, global_data_length);
        put32(ph + 24, 6);
        put32(ph + 28, 1);
    }
    int header_written = write(fd, head, header_size);
    int body_written = header_written == (int)header_size ? write(fd, code, code_length) : -1;
    int data_written = 0;
    if (body_written == (int)code_length && global_data_length) {
        data_written = write(fd, global_data, global_data_length);
    }
    int ok = header_written == (int)header_size && body_written == (int)code_length
        && (!global_data_length || data_written == (int)global_data_length);
    if (!ok) {
        char line[128];
        int n = snprintf(
            line, sizeof(line), "kcc: write failed (%d/%d/%d)\n", header_written, body_written, data_written);
        write(1, line, (u32)n);
    }
    close(fd);
    return ok;
}

/* ------------------------------------------------------------- front matter */

static const char demo_source[] =
    "int main() {\n"
    "    int a = 0x10;\n"
    "    int b = 3;\n"
    "    int sum = 0;\n"
    "    int i = 0;\n"
    "    while (i < 10) {\n"
    "        i += 1;\n"
    "        if (i == 2) continue;\n"
    "        if (i == 8) break;\n"
    "        sum += i;\n"
    "    }\n"
    "    do {\n"
    "        a -= 1;\n"
    "    } while (a > 12);\n"
    "    if (sum > 20 && b < 5) {\n"
    "        putchar('o');\n"
    "        putchar('k');\n"
    "    } else {\n"
    "        putchar('n');\n"
    "        putchar('o');\n"
    "    }\n"
    "    putchar(' ');\n"
    "    putchar('0' + sum / 10);\n"
    "    putchar('0' + sum % 10);\n"
    "    putchar(' ');\n"
    "    putchar('0' + a / 10);\n"
    "    putchar('0' + a % 10);\n"
    "    putchar('\\n');\n"
    "    return sum;\n"
    "}\n";

/* A small, freestanding libc written in the subset KCC itself understands.
 * It is compiled into every program (unless -nostdlib is given), so headers
 * can promise the POSIX-shaped string helpers without dragging in a runtime
 * object or a dynamic linker. */
static const char kcc_runtime_source[] =
    "int strlen(char *s) { int n = 0; while (*s) { s = s + 1; n = n + 1; } return n; }\n"
    "int strcmp(char *a, char *b) { while (*a && *a == *b) { a = a + 1; b = b + 1; } return *a - *b; }\n"
    "int strncmp(char *a, char *b, int n) { while (n > 0 && *a && *a == *b) { a = a + 1; b = b + 1; n = n - 1; } if (n > 0) { return *a - *b; } return 0; }\n"
    "char *strcpy(char *d, char *s) { char *r = d; while (*s) { *d = *s; d = d + 1; s = s + 1; } *d = 0; return r; }\n"
    "char *strncpy(char *d, char *s, int n) { char *r = d; while (n > 0 && *s) { *d = *s; d = d + 1; s = s + 1; n = n - 1; } while (n > 0) { *d = 0; d = d + 1; n = n - 1; } return r; }\n"
    "void *memset(char *p, int c, int n) { char *r = p; while (n > 0) { *p = c; p = p + 1; n = n - 1; } return r; }\n"
    "void *memcpy(char *d, char *s, int n) { char *r = d; while (n > 0) { *d = *s; d = d + 1; s = s + 1; n = n - 1; } return r; }\n"
    "int memcmp(char *a, char *b, int n) { while (n > 0 && *a == *b) { a = a + 1; b = b + 1; n = n - 1; } if (n > 0) { return *a - *b; } return 0; }\n"
    "int atoi(char *s) { int n = 0; int sign = 1; while (*s == ' ') { s = s + 1; } if (*s == '-') { sign = -1; s = s + 1; } while (*s >= '0' && *s <= '9') { n = n * 10 + (*s - '0'); s = s + 1; } return n * sign; }\n"
    "int abs(int v) { if (v < 0) { return -v; } return v; }\n"
    "int puts(char *s) { write(1, s, strlen(s)); write(1, \"\\n\", 1); return 0; }\n"
    "int fputs(char *s, int stream) { return puts(s); }\n";

static void kcc_compile_prelude(void) {
    strncpy(source, kcc_runtime_source, SOURCE_MAX - 1);
    source[SOURCE_MAX - 1] = 0;
    source_length = strlen(source);
    source_cursor = 0;
    current_line = 1;
    has_lookahead = 0;
    has_lookahead2 = 0;
    kcc_parse_translation_unit();
}

static void print_hex(const char* label) {
    char line[80];
    u32 used = 0;
    int n = snprintf(line, sizeof(line), "%s: %u bytes\n", label, code_length);
    write(1, line, (u32)n);
    for (u32 i = 0; i < code_length; i += 16) {
        used = 0;
        for (u32 j = 0; j < 16 && i + j < code_length; ++j) {
            used += (u32)snprintf(line + used, sizeof(line) - used, "%02x ", code[i + j]);
        }
        write(1, line, used);
        write(1, "\n", 1);
    }
}

int main(int argc, char** argv) {
    const char* banner =
        "KCC 0.4 - Kintsugi C compiler (C99 core, types, globals, function pointers, varargs)\n";
    write(1, banner, strlen(banner));

    const char* sources[16];
    int source_count = 0;
    const char* output_path = 0;
    int dump = 0, demo = 0, no_stdlib = 0, preprocess_only = 0;
    int standard = 99;
    int verbose = 0;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (!strcmp(arg, "-o") && i + 1 < argc) {
            output_path = argv[++i];
        } else if (!strcmp(arg, "-dump") || !strcmp(arg, "-S")) {
            dump = 1;
        } else if (!strcmp(arg, "-E")) {
            preprocess_only = 1;
        } else if (!strcmp(arg, "-demo")) {
            demo = 1;
        } else if (!strcmp(arg, "-nostdlib")) {
            no_stdlib = 1;
        } else if (!strcmp(arg, "-v") || !strcmp(arg, "--version")) {
            verbose = 1;
        } else if (!strcmp(arg, "-c")) {
            const char* message = "kcc: -c object output is not implemented; use -S or -dump\n";
            write(1, message, strlen(message));
            return 2;
        } else if (!strncmp(arg, "-std=", 5)) {
            if (!strcmp(arg + 5, "c99") || !strcmp(arg + 5, "gnu99")) {
                standard = 99;
            } else {
                char line[128];
                int n = snprintf(
                    line, sizeof(line), "kcc: unsupported standard '%s' (only c99/gnu99)\n", arg + 5);
                write(1, line, (u32)n);
                return 2;
            }
        } else if (!strcmp(arg, "-ansi")) {
            const char* message = "kcc: C89 mode is not implemented; use -std=c99\n";
            write(1, message, strlen(message));
            return 2;
        } else if (!strncmp(arg, "-D", 2)) {
            const char* definition = arg + 2;
            if (!definition[0] && i + 1 < argc) {
                definition = argv[++i];
            }
            const char* equals = definition;
            while (*equals && *equals != '=') {
                ++equals;
            }
            int name_length = (int)(equals - definition);
            if (name_length > 0) {
                pp_macro_define(definition, (u32)name_length, *equals == '=' ? equals + 1 : "1");
            }
        } else if (!strncmp(arg, "-U", 2)) {
            const char* name = arg + 2;
            if (!name[0] && i + 1 < argc) {
                name = argv[++i];
            }
            pp_macro_undef(name, (u32)strlen(name));
        } else if (!strncmp(arg, "-I", 2)) {
            const char* path = arg + 2;
            if (!path[0] && i + 1 < argc) {
                path = argv[++i];
            }
            pp_add_include_dir(path);
        } else if (
            !strcmp(arg, "-Wall") || !strcmp(arg, "-Wextra") || !strcmp(arg, "-Werror")
            || !strcmp(arg, "-pedantic") || !strcmp(arg, "-O0") || !strcmp(arg, "-O1") || !strcmp(arg, "-O2")
            || !strcmp(arg, "-g") || !strcmp(arg, "-m32") || !strcmp(arg, "-ffreestanding")
            || !strcmp(arg, "-fno-builtin") || !strcmp(arg, "-fno-stack-protector")) {
            /* Accepted for build-system compatibility; the emitter is fixed. */
        } else if (arg[0] == '-') {
            char line[128];
            int n = snprintf(line, sizeof(line), "kcc: unknown option %s\n", arg);
            write(1, line, (u32)n);
            return 2;
        } else if (source_count < (int)(sizeof(sources) / sizeof(sources[0]))) {
            sources[source_count++] = arg;
        } else {
            const char* message = "kcc: too many input files\n";
            write(1, message, strlen(message));
            return 2;
        }
    }
    if (verbose) {
        char line[128];
        int n = snprintf(
            line,
            sizeof(line),
            "kcc: standard C%d, target i386, output %s\n",
            standard,
            output_path ? output_path : "(none)");
        write(1, line, (u32)n);
    }
    if (!source_count && !demo) {
        const char* usage =
            "usage: kcc [-std=c99] [-Wall] [-O0] [-g] [-Dname[=value]] [-Ipath] [-o out.elf] source.c ...\n"
            "       kcc -E source.c        preprocess to stdout\n"
            "       kcc -S source.c        print emitted machine code\n"
            "       kcc -demo -o out.elf\n"
            "  -dump  print the emitted machine code instead of writing an ELF\n"
            "Headers are searched next to the source, then -I paths, then /include.\n";
        write(1, usage, strlen(usage));
        return 2;
    }
    if (!output_path && !dump && !preprocess_only) {
        const char* message = "kcc: -o out.elf is required (or use -S/-E)\n";
        write(1, message, strlen(message));
        return 2;
    }

    local_count = 0;
    frame_size = 0;
    function_param_count = 0;
    code_length = 0;
    patch_count = 0;
    call_count = 0;
    function_count = 0;
    string_pool_length = 0;
    string_patch_count = 0;
    return_patch_count = 0;
    global_count = 0;
    global_data_length = 0;
    global_reloc_count = 0;
    global_patch_count = 0;
    func_addr_patch_count = 0;
    compile_error = 0;
    pp_failed = 0;
    pp_macro_count = 0;
    pp_include_dir_count = 0;
    types_init();
    memset(local_names, 0, sizeof(local_names));
    memset(local_offset, 0, sizeof(local_offset));
    memset(local_type, 0, sizeof(local_type));
    memset(functions, 0, sizeof(functions));
    memset(globals, 0, sizeof(globals));
    memset(global_data, 0, sizeof(global_data));
    memset(call_fields, 0, sizeof(call_fields));
    memset(call_targets, 0, sizeof(call_targets));
    memset(call_is_function, 0, sizeof(call_is_function));
    memset(return_patches, 0, sizeof(return_patches));
    emit_start_thunk();

    if (preprocess_only) {
        for (int i = 0; i < source_count && !compile_error; ++i) {
            if (!pp_load(sources[i])) {
                compile_error = 1;
                break;
            }
            write(1, source, source_length);
        }
        return compile_error ? 2 : 0;
    }

    if (!no_stdlib) {
        kcc_compile_prelude();
    }
    if (demo) {
        strncpy(source, demo_source, SOURCE_MAX - 1);
        source[SOURCE_MAX - 1] = 0;
        source_length = strlen(source);
        source_cursor = 0;
        current_line = 1;
        has_lookahead = 0;
        has_lookahead2 = 0;
        kcc_parse_translation_unit();
    }
    for (int i = 0; i < source_count && !compile_error; ++i) {
        if (!pp_load(sources[i])) {
            compile_error = 1;
            break;
        }
        has_lookahead = 0;
        has_lookahead2 = 0;
        kcc_parse_translation_unit();
    }
    if (!compile_error) {
        kcc_finish_program();
    }
    if (compile_error) {
        return 2;
    }
    if (dump) {
        print_hex("x86-32 code");
    }
    if (output_path) {
        if (write_elf(output_path)) {
            char line[128];
            int n = snprintf(
                line,
                sizeof(line),
                "wrote %s (%u text + %u data bytes)\n",
                output_path,
                code_length,
                global_data_length);
            write(1, line, (u32)n);
        } else {
            const char* message = "kcc: cannot write ELF output\n";
            write(1, message, strlen(message));
            return 1;
        }
    }
    return 0;
}
