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

#define SOURCE_MAX 16384u
#define CODE_MAX 8192u
#define LOCALS_MAX 32
#define PATCH_MAX 64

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
    TK_COMMA
} token_kind;

typedef struct {
    token_kind kind;
    int value;
    int line;
    char text[32];
} token;

/* Line tracking turns "unknown identifier" into a message the user can act
 * on. The compiler reports the first error and stops, like a small tcc. */
static int compile_error;
static int current_line = 1;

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

static char source[SOURCE_MAX];
static u32 source_length, source_cursor;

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
        } else if (!strcmp(t.text, "char")) {
            t.kind = TK_CHAR;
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
            } else {
                t.kind = TK_PLUS;
            }
            break;
        case '-':
            if (source_cursor < source_length && source[source_cursor] == '-') {
                ++source_cursor;
                t.kind = TK_DEC;
            } else {
                t.kind = TK_MINUS;
            }
            break;
        case '*':
            t.kind = TK_STAR;
            break;
        case '/':
            t.kind = TK_SLASH;
            break;
        case '%':
            t.kind = TK_PERCENT;
            break;
        case '&':
            t.kind = TK_AMP;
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
            } else {
                t.kind = TK_LT;
            }
            break;
        case '>':
            if (source_cursor < source_length && source[source_cursor] == '=') {
                ++source_cursor;
                t.kind = TK_GE;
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
static int has_lookahead;

static token peek(void) {
    if (!has_lookahead) {
        lookahead = next_token();
        has_lookahead = 1;
    }
    return lookahead;
}

static token take(void) {
    token t = peek();
    has_lookahead = 0;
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
static void emit_prologue(int locals) {
    emit8(0x55);
    emit8(0x89);
    emit8(0xe5);
    emit8(0x83);
    emit8(0xec);
    emit8((u8)(locals * 4));
}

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

/* ------------------------------------------------------------------ parser */

static char local_names[LOCALS_MAX][32];
static int local_count;

/* Built-in libc thunks emitted into every ELF: they use the raw KintsugiOS
 * syscall ABI, so a compiled program needs no external runtime. */
#define KCC_BUILTINS 7
#define KCC_CALLS 64
static u32 builtin_offset[KCC_BUILTINS];
static u32 call_fields[KCC_CALLS];
static u8 call_targets[KCC_CALLS];
static u32 call_count;
static u32 main_call_field;

/* String literals are collected in a pool appended after the thunks. Each
 * `push imm32` is patched once the final code size is known. */
#define KCC_STRING_POOL 512u
#define KCC_STRING_PATCHES 64u
static u8 string_pool[KCC_STRING_POOL];
static u32 string_pool_length;
static u32 string_patch_fields[KCC_STRING_PATCHES];
static u32 string_patch_offsets[KCC_STRING_PATCHES];
static u32 string_patch_count;
static u32 string_base;

static u32 emit_push_patchable(void) {
    emit8(0x68);
    u32 field = code_length;
    emit32(0);
    if (string_patch_count < KCC_STRING_PATCHES) {
        string_patch_fields[string_patch_count] = field;
        string_patch_offsets[string_patch_count] = string_pool_length;
        ++string_patch_count;
    } else {
        compile_error = 1;
    }
    return field;
}

/* Append an exact byte run (plus NUL) to the pool and push its address. */
static void emit_string_chunk(const char* text, u32 length) {
    if (string_pool_length + length + 1 > KCC_STRING_POOL) {
        compile_error = 1;
        emit_push_imm(0);
        return;
    }
    /* Record the patch BEFORE advancing the pool cursor: the patch stores the
     * current pool_length as the literal's offset. */
    emit_push_patchable();
    memcpy(string_pool + string_pool_length, text, length);
    string_pool[string_pool_length + length] = 0;
    string_pool_length += length + 1;
}

static void emit_string(const char* text) {
    emit_string_chunk(text, strlen(text));
}

static void emit_builtin_call(int builtin);

/* Write a compile-time literal directly with the write syscall. */
static void emit_literal_write(const char* text, u32 length) {
    if (!length || call_count + 1 >= KCC_CALLS) {
        return;
    }
    emit_push_imm(length);
    emit_string_chunk(text, length);
    emit_push_imm(1);
    emit_builtin_call(1); /* write */
    emit8(0x83);
    emit8(0xc4);
    emit8(12);
}

static void emit_builtin_call(int builtin) {
    u32 field = emit_jump(0xe8);
    call_fields[call_count] = field;
    call_targets[call_count] = (u8)builtin;
    ++call_count;
}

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
        return 5; /* internal: eax value, esi base */
    }
    if (!strcmp(name, "print_str")) {
        return 6; /* internal: eax address */
    }
    return -1;
}

static int find_local(const char* name) {
    for (int i = 0; i < local_count; ++i) {
        if (!strcmp(local_names[i], name)) {
            return i;
        }
    }
    return -1;
}

static int declare_local(const char* name) {
    if (local_count >= LOCALS_MAX) {
        compile_error = 1;
        return -1;
    }
    strncpy(local_names[local_count], name, sizeof(local_names[0]));
    return local_count++;
}

static void emit_local_store(int index) {
    u32 displacement = (u32)(-(int)((index + 1) * 4));
    emit_pop_eax();
    emit8(0x89);
    emit8(0x85);
    emit32(displacement);
}

static void emit_local_load(int index) {
    u32 displacement = (u32)(-(int)((index + 1) * 4));
    emit8(0x8b);
    emit8(0x85);
    emit32(displacement);
    emit_push_eax();
}

/* Address of a local, for `&x` and for `*p = value`. */
static void emit_local_address(int index) {
    u32 displacement = (u32)(-(int)((index + 1) * 4));
    emit8(0x8d);
    emit8(0x85);
    emit32(displacement);
    emit_push_eax();
}

static void parse_expression(void);
static void parse_statement(void);

/* printf is expanded at compile time: literal runs become direct write
 * syscalls, conversions call the tiny print_int/print_str thunks. This keeps
 * the generated ELF free of a heavyweight variadic runtime. */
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
            if (conversion == 'd' || conversion == 'u' || conversion == 'x') {
                emit8(0xbe);
                emit32(conversion == 'x' ? 16u : 10u); /* mov esi, base */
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
}

/* IDENT has already been consumed and the next token is '('. Parse the
 * argument list, emit call rel32 and cdecl cleanup. Shared by expression
 * factors and call statements so `putchar('H');` parses like in real C. */
static void parse_call_suffix(token name) {
    if (!strcmp(name.text, "printf")) {
        parse_printf();
        return;
    }
    int builtin = builtin_index(name.text);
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
    if (builtin < 0 || call_count >= KCC_CALLS) {
        kcc_error_name("unknown function", name.text);
        emit_push_imm(0);
        return;
    }
    u32 field = emit_jump(0xe8); /* call rel32 */
    call_fields[call_count] = field;
    call_targets[call_count] = (u8)builtin;
    ++call_count;
    if (arguments) {
        emit8(0x83);
        emit8(0xc4);
        emit8((u8)(arguments * 4)); /* add esp, imm8 */
    }
}

static void parse_factor(void) {
    token t = take();
    if (t.kind == TK_MINUS) {
        /* Unary minus: negate the operand pushed by the recursive call. */
        parse_factor();
        emit_pop_eax();
        emit8(0xf7);
        emit8(0xd8); /* neg eax */
        emit_push_eax();
        return;
    }
    if (t.kind == TK_NOT) {
        parse_factor();
        emit_pop_eax();
        emit8(0x85);
        emit8(0xc0); /* test eax, eax */
        emit8(0x0f);
        emit8(0x94);
        emit8(0xc0); /* sete al */
        emit8(0x0f);
        emit8(0xb6);
        emit8(0xc0); /* movzx eax, al */
        emit_push_eax();
        return;
    }
    if (t.kind == TK_NUM) {
        emit_push_imm(t.value);
    } else if (t.kind == TK_STRING) {
        emit_string(t.text);
    } else if (t.kind == TK_AMP) {
        /* &local -> lea eax,[ebp-disp]; push eax */
        token name = take();
        int index = name.kind == TK_IDENT ? find_local(name.text) : -1;
        if (index < 0) {
            kcc_error_name("undeclared variable", name.text);
            emit_push_imm(0);
        } else {
            emit_local_address(index);
        }
    } else if (t.kind == TK_STAR) {
        /* *pointer -> pop address, load [address], push value */
        parse_factor();
        emit_pop_eax();
        emit8(0x8b);
        emit8(0x00);
        emit_push_eax();
    } else if (t.kind == TK_IDENT && peek().kind == TK_LPAREN) {
        parse_call_suffix(t);
    } else if (t.kind == TK_IDENT) {
        int index = find_local(t.text);
        if (index < 0) {
            kcc_error_name("undeclared variable", t.text);
            emit_push_imm(0);
        } else if (peek().kind == TK_INC || peek().kind == TK_DEC) {
            /* postfix i++ / i--: push old value, then update the local */
            int op = take().kind;
            u32 disp = (u32)(-(int)((index + 1) * 4));
            emit8(0x8b);
            emit8(0x85);
            emit32(disp);
            emit_push_eax();
            emit8(op == TK_INC ? 0x40 : 0x48);
            emit8(0x89);
            emit8(0x85);
            emit32(disp);
        } else {
            emit_local_load(index);
        }
    } else if (t.kind == TK_LPAREN) {
        parse_expression();
        if (!accept(TK_RPAREN)) {
            kcc_error("expected ')'");
        }
    } else {
        kcc_error("expected an expression");
        emit_push_imm(0);
    }
}

static void parse_term(void) {
    parse_factor();
    while (peek().kind == TK_STAR || peek().kind == TK_SLASH || peek().kind == TK_PERCENT) {
        int op = take().kind;
        parse_factor();
        emit_binary(op);
    }
}

static void parse_expression(void) {
    parse_term();
    while (peek().kind == TK_PLUS || peek().kind == TK_MINUS || peek().kind == TK_EQ || peek().kind == TK_NE
           || peek().kind == TK_LT || peek().kind == TK_LE || peek().kind == TK_GT || peek().kind == TK_GE) {
        int op = take().kind;
        parse_term();
        emit_binary(op);
    }
}

static void parse_statement(void) {
    token t = peek();
    if (t.kind == TK_LBRACE) {
        take();
        while (peek().kind != TK_RBRACE && peek().kind != TK_EOF && !compile_error) {
            parse_statement();
        }
        accept(TK_RBRACE);
        return;
    }
    if (t.kind == TK_INT || t.kind == TK_CHAR) {
        take();
        accept(TK_STAR); /* int *p — pointers use the same 4-byte slot */
        token name = take();
        int index = name.kind == TK_IDENT ? declare_local(name.text) : -1;
        if (accept(TK_ASSIGN)) {
            parse_expression();
            emit_local_store(index < 0 ? 0 : index);
        }
        accept(TK_SEMI);
        return;
    }
    if (t.kind == TK_STAR) {
        /* *p = value; — store through a pointer local. */
        take();
        token name = take();
        int index = name.kind == TK_IDENT ? find_local(name.text) : -1;
        if (!accept(TK_ASSIGN)) {
            compile_error = 1;
        } else {
            parse_expression();
            /* The local holds an ADDRESS: load its value, not its slot. */
            emit_local_load(index < 0 ? 0 : index);
            emit_pop_ecx();
            emit_pop_eax();
            emit8(0x89);
            emit8(0x01); /* mov [ecx], eax */
        }
        accept(TK_SEMI);
        return;
    }
    if (t.kind == TK_FOR) {
        take();
        if (!accept(TK_LPAREN)) {
            compile_error = 1;
        }
        if (peek().kind != TK_SEMI) {
            parse_statement(); /* init (declaration or assignment) */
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
        u32 skip_increment = emit_jump(0xe9); /* first entry jumps past inc */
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
        parse_statement();
        u32 after_body = emit_jump(0xe9);
        patch_jump(after_body, increment);
        if (has_condition) {
            patch_jump(exit_patch, code_length);
        }
        return;
    }
    if (t.kind == TK_INC || t.kind == TK_DEC) {
        int op = take().kind;
        token name = take();
        int index = name.kind == TK_IDENT ? find_local(name.text) : -1;
        u32 disp = (u32)(-(int)((index < 0 ? 0 : index + 1) * 4));
        emit8(0x8b);
        emit8(0x85);
        emit32(disp); /* mov eax,[ebp-disp] */
        if (op == TK_INC) {
            emit8(0x40); /* inc eax */
        } else {
            emit8(0x48); /* dec eax */
        }
        emit8(0x89);
        emit8(0x85);
        emit32(disp); /* mov [ebp-disp],eax */
        accept(TK_SEMI);
        return;
    }
    if (t.kind == TK_RETURN) {
        take();
        parse_expression();
        emit_pop_eax();
        emit_epilogue();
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
        emit8(0xc0); /* test eax, eax */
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
        parse_statement();
        u32 back = emit_jump(0xe9);
        patch_jump(back, loop_start);
        patch_jump(skip, code_length);
        return;
    }
    if (t.kind == TK_IDENT) {
        token name = take();
        if (peek().kind == TK_LPAREN) {
            parse_call_suffix(name); /* e.g. putchar('H'); */
        } else {
            int index = find_local(name.text);
            if (index < 0) {
                kcc_error_name("undeclared variable", name.text);
            }
            if (!accept(TK_ASSIGN)) {
                kcc_error("expected '='");
            } else {
                parse_expression();
                emit_local_store(index < 0 ? 0 : index);
            }
        }
        accept(TK_SEMI);
        return;
    }
    /* Empty statement or unsupported construct: consume to keep progress. */
    take();
    kcc_error("unsupported statement");
}

/* ELF entry thunk, byte-for-byte equivalent to src/user/start.asm. */
static void emit_start_thunk(void) {
    emit8(0x8b);
    emit8(0x04);
    emit8(0x24); /* mov eax,[esp]  (argc)  */
    emit8(0x8b);
    emit8(0x54);
    emit8(0x24);
    emit8(0x04); /* mov edx,[esp+4] (argv) */
    emit8(0x52); /* push edx */
    emit8(0x50); /* push eax */
    main_call_field = emit_jump(0xe8); /* call main */
    emit8(0x89);
    emit8(0xc3); /* mov ebx,eax */
    emit8(0x31);
    emit8(0xc0); /* xor eax,eax (SYS_EXIT) */
    emit8(0xcd);
    emit8(0x80); /* int 0x80 */
    emit8(0x0f);
    emit8(0x0b); /* ud2 */
}

static void parse_program(void) {
    emit_start_thunk();
    if (!accept(TK_INT)) {
        kcc_error("expected 'int main()'");
        return;
    }
    if (peek().kind != TK_IDENT || strcmp(peek().text, "main")) {
        kcc_error("expected 'int main()'");
        return;
    }
    take();
    if (!accept(TK_LPAREN) || !accept(TK_RPAREN) || !accept(TK_LBRACE)) {
        kcc_error("expected '() {' after main");
        return;
    }
    u32 main_offset = code_length;
    /* Reserve locals area after parsing body: we know the count only then. */
    emit_prologue(0);
    u32 locals_slot = main_offset + 5; /* 55(1) 89 E5(2) 83 EC(2) -> imm8 */
    while (peek().kind != TK_RBRACE && peek().kind != TK_EOF && !compile_error) {
        parse_statement();
    }
    accept(TK_RBRACE);
    code[locals_slot] = (u8)(local_count * 4);
    emit_epilogue();
    patch_jump(main_call_field, main_offset);

    /* Small syscall-backed libc, appended after main and patched into calls. */
    /* cdecl: the caller removes arguments with `add esp, imm8`, so every
     * thunk must end with a plain `ret` — `ret 4` would clean twice. */
    static const u8 putchar_thunk[] = { 0x55, 0x89, 0xe5, 0xb8, 0x17, 0, 0, 0, 0xbb, 1,    0,    0,   0,
                                        0x8d, 0x4d, 0x08, 0xba, 1,    0, 0, 0, 0xcd, 0x80, 0x5d, 0xc3 };
    static const u8 write_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0x8b, 0x4c, 0x24, 0x08, 0x8b, 0x54,
                                      0x24, 0x0c, 0xb8, 0x17, 0,    0,    0,    0xcd, 0x80, 0xc3 };
    static const u8 sleep_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0xb8, 0x34, 0, 0, 0, 0xcd, 0x80, 0xc3 };
    static const u8 exit_thunk[] = { 0x8b, 0x5c, 0x24, 0x04, 0x31, 0xc0, 0xcd, 0x80, 0xc3 };
    /* getchar(): read one byte from stdin into a stack slot. */
    static const u8 getchar_thunk[] = { 0x83, 0xec, 0x04, 0xb8, 0x16, 0,    0,    0,    0x31,
                                        0xdb, 0x89, 0xe1, 0xba, 1,    0,    0,    0,    0xcd,
                                        0x80, 0x0f, 0xb6, 0x04, 0x24, 0x83, 0xc4, 0x04, 0xc3 };
    /* print_int: eax = value, esi = base (10 or 16); digit buffer on stack. */
    static const u8 print_int_thunk[] = { 0x55, 0x89, 0xe5, 0x83, 0xec, 0x24, 0x89, 0x65, 0xec, 0x8d, 0x7c,
                                          0x24, 0x1f, 0x31, 0xc9, 0x31, 0xd2, 0xf7, 0xf6, 0x83, 0xfa, 0x0a,
                                          0x7c, 0x03, 0x83, 0xc2, 0x07, 0x80, 0xc2, 0x30, 0x88, 0x17, 0x4f,
                                          0x41, 0x85, 0xc0, 0x75, 0xe9, 0x47, 0x89, 0x4d, 0xf4, 0xb8, 0x17,
                                          0,    0,    0,    0xbb, 1,    0,    0,    0,    0x89, 0xf9, 0x8b,
                                          0x55, 0xf4, 0xcd, 0x80, 0xc9, 0xc3 };
    /* print_str: eax = NUL-terminated address, length computed inline. */
    static const u8 print_str_thunk[] = { 0x55, 0x89, 0xe5, 0x53, 0x50, 0x89, 0xc1, 0x31, 0xd2,
                                          0x80, 0x39, 0x00, 0x74, 0x04, 0x42, 0x41, 0xeb, 0xf7,
                                          0x58, 0x89, 0xc1, 0xb8, 0x17, 0,    0,    0,    0xbb,
                                          1,    0,    0,    0,    0xcd, 0x80, 0x5b, 0xc9, 0xc3 };
    const u8* thunks[KCC_BUILTINS] = { putchar_thunk, write_thunk,     sleep_thunk,    exit_thunk,
                                       getchar_thunk, print_int_thunk, print_str_thunk };
    const u32 sizes[KCC_BUILTINS] = { sizeof(putchar_thunk),  sizeof(write_thunk),   sizeof(sleep_thunk),
                                      sizeof(exit_thunk),     sizeof(getchar_thunk), sizeof(print_int_thunk),
                                      sizeof(print_str_thunk) };
    for (int i = 0; i < KCC_BUILTINS; ++i) {
        builtin_offset[i] = code_length;
        for (u32 b = 0; b < sizes[i]; ++b) {
            emit8(thunks[i][b]);
        }
    }
    for (u32 i = 0; i < call_count; ++i) {
        patch_jump(call_fields[i], builtin_offset[call_targets[i]]);
    }
    /* String pool lives at the end of .text; patch every push imm32 with its
     * final absolute address now that code_length is known. */
    string_base = 0x40000000u + code_length;
    for (u32 i = 0; i < string_patch_count; ++i) {
        u32 field = string_patch_fields[i];
        u32 address = string_base + string_patch_offsets[i];
        code[field] = (u8)address;
        code[field + 1] = (u8)(address >> 8);
        code[field + 2] = (u8)(address >> 16);
        code[field + 3] = (u8)(address >> 24);
    }
    for (u32 i = 0; i < string_pool_length; ++i) {
        emit8(string_pool[i]);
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
    u8 head[52 + 32];
    memset(head, 0, sizeof(head));
    head[0] = 0x7f;
    head[1] = 'E';
    head[2] = 'L';
    head[3] = 'F';
    head[4] = 1;
    head[5] = 1;
    head[6] = 1; /* ELFCLASS32, LSB, EV_CURRENT */
    head[16] = 2; /* ET_EXEC */
    head[18] = 3; /* EM_386 */
    put32(head + 20, 1); /* e_version */
    put32(head + 24, 0x40000000u); /* e_entry = _start */
    put32(head + 28, 52); /* e_phoff */
    head[40] = 52; /* e_ehsize */
    head[42] = 32; /* e_phentsize */
    head[44] = 1; /* e_phnum */
    u8* ph = head + 52;
    put32(ph, 1); /* PT_LOAD */
    put32(ph + 4, 52 + 32); /* p_offset */
    put32(ph + 8, 0x40000000u); /* p_vaddr */
    put32(ph + 12, 0x40000000u); /* p_paddr */
    put32(ph + 16, code_length); /* p_filesz */
    put32(ph + 20, code_length); /* p_memsz */
    put32(ph + 24, 5); /* PF_R | PF_X */
    put32(ph + 28, 1); /* p_align: the loader requires vaddr%align == offset%align */
    int header_written = write(fd, head, sizeof(head));
    int body_written = header_written == (int)sizeof(head) ? write(fd, code, code_length) : -1;
    int ok = header_written == (int)sizeof(head) && body_written == (int)code_length;
    if (!ok) {
        char line[128];
        int n = snprintf(line, sizeof(line), "kcc: write failed (%d/%d)\n", header_written, body_written);
        write(1, line, (u32)n);
    }
    close(fd);
    return ok;
}

/* ------------------------------------------------------------- front matter */

static const char demo_source[] =
    "int main() {\n"
    "    int a = 7;\n"
    "    int b = 5;\n"
    "    putchar('7');\n"
    "    putchar('+');\n"
    "    putchar('5');\n"
    "    putchar('=');\n"
    "    putchar('1');\n"
    "    putchar('2');\n"
    "    putchar('\\n');\n"
    "    if (a < b) return b - a;\n"
    "    return a + b;\n"
    "}\n";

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
    const char* banner = "KCC 0.2 - Kintsugi C compiler (ELF32 + syscall libc)\n";
    write(1, banner, strlen(banner));

    const char *source_path = 0, *output_path = 0;
    int dump = 0, demo = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) {
            output_path = argv[++i];
        } else if (!strcmp(argv[i], "-dump")) {
            dump = 1;
        } else if (!strcmp(argv[i], "-demo")) {
            demo = 1;
        } else if (argv[i][0] == '-') {
            char line[96];
            int n = snprintf(line, sizeof(line), "kcc: unknown option %s\n", argv[i]);
            write(1, line, (u32)n);
            return 2;
        } else {
            source_path = argv[i];
        }
    }
    if (!source_path && !demo) {
        const char* usage =
            "usage: kcc [-o out.elf] source.c\n"
            "       kcc -demo -o out.elf\n"
            "  -dump  print the emitted machine code instead of writing an ELF\n";
        write(1, usage, strlen(usage));
        return 2;
    }
    if (!output_path && !dump) {
        const char* message = "kcc: -o out.elf is required (or use -dump)\n";
        write(1, message, strlen(message));
        return 2;
    }

    source_length = 0;
    if (source_path) {
        int fd = open(source_path, KOS_O_READ);
        if (fd < 0) {
            const char* message = "kcc: cannot open input\n";
            write(1, message, strlen(message));
            return 1;
        }
        for (;;) {
            /* Kernel READ is capped at 4096 bytes per syscall: always ask for
             * a smaller chunk or the 16 KiB source would read as empty. */
            u32 remaining = SOURCE_MAX - 1 - source_length;
            if (!remaining) {
                break;
            }
            u32 chunk = remaining > 2048 ? 2048 : remaining;
            int n = read(fd, source + source_length, chunk);
            if (n <= 0) {
                break;
            }
            source_length += (u32)n;
        }
        close(fd);
    } else {
        strncpy(source, demo_source, SOURCE_MAX - 1);
        source_length = strlen(source);
    }
    source[source_length] = 0;
    source_cursor = 0;
    has_lookahead = 0;
    local_count = 0;
    code_length = 0;
    patch_count = 0;
    call_count = 0;
    compile_error = 0;
    memset(local_names, 0, sizeof(local_names));
    memset(call_fields, 0, sizeof(call_fields));
    memset(call_targets, 0, sizeof(call_targets));

    parse_program();
    if (compile_error) {
        return 2;
    }
    if (dump) {
        print_hex("x86-32 code");
    }
    if (output_path) {
        if (write_elf(output_path)) {
            char line[128];
            int n = snprintf(line, sizeof(line), "wrote %s (%u bytes of code)\n", output_path, code_length);
            write(1, line, (u32)n);
        } else {
            const char* message = "kcc: cannot write ELF output\n";
            write(1, message, strlen(message));
            return 1;
        }
    }
    return compile_error ? 2 : 0;
}
