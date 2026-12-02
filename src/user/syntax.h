/* Extension-driven lexer shared by the editor and the host tests.
 *
 * The scanner is a small state machine: `syntax_token` returns the class of
 * the character under the cursor and remembers where the current token ends,
 * so colouring a 64 KiB buffer costs one pass and continuation lines (block
 * comments, strings, Markdown fences) keep their state off-screen too.
 *
 * Classes are language independent; the editor maps them onto a colour theme,
 * while `syntax_color` keeps the old semantic-slot API for the plain editor. */
enum {
    SYN_TEXT,
    SYN_C,
    SYN_ASM,
    SYN_SCRIPT,
    SYN_CONFIG,
    SYN_MARKDOWN
};

enum {
    ST_TEXT,
    ST_COMMENT,
    ST_STRING,
    ST_NUMBER,
    ST_KEYWORD,
    ST_TYPE,
    ST_PREPROC,
    ST_FUNC,
    ST_CONSTANT,
    ST_OP,
    ST_PUNCT,
    ST_HEADING,
    ST_BOLD,
    ST_ITALIC,
    ST_CODE,
    ST_LINK,
    ST_TAG,
    ST_LABEL,
    ST_REGISTER,
    ST_DIRECTIVE,
    ST_VARIABLE
};

typedef struct {
    int language, mode, quote, escaped;
    u32 token_end;
    unsigned char token;
} syntax_state;

static int syntax_equal(const char* a, const char* b) {
    while (*a && *b) {
        char c = *a++, d = *b++;
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
        if (d >= 'A' && d <= 'Z') {
            d += 'a' - 'A';
        }
        if (c != d) {
            return 0;
        }
    }
    return !*a && !*b;
}

static int syntax_suffix(const char* ext, const char* word) {
    return syntax_equal(ext, word);
}

static int syntax_language(const char* path) {
    const char* ext = "";
    for (const char* p = path; *p; ++p) {
        if (*p == '/') {
            ext = "";
        } else if (*p == '.') {
            ext = p + 1;
        }
    }
    if (syntax_suffix(ext, "c") || syntax_suffix(ext, "h") || syntax_suffix(ext, "cpp")
        || syntax_suffix(ext, "cc") || syntax_suffix(ext, "hpp") || syntax_suffix(ext, "js")
        || syntax_suffix(ext, "ts")) {
        return SYN_C;
    }
    if (syntax_suffix(ext, "md") || syntax_suffix(ext, "markdown")) {
        return SYN_MARKDOWN;
    }
    if (syntax_suffix(ext, "asm") || syntax_suffix(ext, "s") || syntax_suffix(ext, "inc")
        || syntax_suffix(ext, "kasm")) {
        return SYN_ASM;
    }
    if (syntax_suffix(ext, "sh") || syntax_suffix(ext, "bash") || syntax_suffix(ext, "zsh")
        || syntax_suffix(ext, "py")) {
        return SYN_SCRIPT;
    }
    if (syntax_suffix(ext, "cfg") || syntax_suffix(ext, "ini") || syntax_suffix(ext, "conf")
        || syntax_suffix(ext, "thm")) {
        return SYN_CONFIG;
    }
    return SYN_TEXT;
}

static int syntax_word(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static int syntax_digit(char c) {
    return c >= '0' && c <= '9';
}

static int syntax_space(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static u32 syntax_word_end(const char* t, u32 n, u32 i) {
    while (i < n && (syntax_word(t[i]) || t[i] == '.')) {
        ++i;
    }
    return i;
}

static int syntax_in(const char* t, u32 start, u32 end, const char* const* list, u32 count) {
    for (u32 w = 0; w < count; ++w) {
        u32 j = 0;
        while (start + j < end && list[w][j] == t[start + j]) {
            ++j;
        }
        if (start + j == end && !list[w][j]) {
            return 1;
        }
    }
    return 0;
}

static const char* const syntax_c_words[] = {
    "if",       "else",   "for",      "while",    "do",        "switch",   "case",   "default",   "break",
    "continue", "return", "goto",     "sizeof",   "typedef",   "struct",   "union",  "enum",      "static",
    "extern",   "inline", "volatile", "register", "const",     "restrict", "auto",   "signed",    "unsigned",
    "void",     "class",  "public",   "private",  "protected", "new",      "delete", "namespace", "using",
    "template", "try",    "catch",    "throw",    "import",    "from",     "def",    "elif",      "then",
    "fi",       "done",   "esac",     "function", "local",     "export",   "echo",   "shift",     "exit"
};

static const char* const syntax_c_types[] = { "int",      "char",     "short",  "long",    "float",
                                              "double",   "bool",     "_Bool",  "size_t",  "ssize_t",
                                              "u8",       "u16",      "u32",    "u64",     "s8",
                                              "s16",      "s32",      "s64",    "uint8_t", "uint16_t",
                                              "uint32_t", "uint64_t", "int8_t", "int16_t", "int32_t",
                                              "int64_t",  "string",   "va_list" };

static const char* const syntax_c_constants[] = { "NULL",    "true",    "false",    "EOF",
                                                  "INT_MAX", "INT_MIN", "UINT_MAX", "SIZE_MAX" };

static const char* const syntax_sh_keywords[] = { "if",       "then",   "else",  "elif",     "fi",
                                                  "for",      "while",  "until", "do",       "done",
                                                  "case",     "esac",   "in",    "select",   "time",
                                                  "function", "return", "break", "continue", "local" };

static const char* const syntax_sh_builtins[] = { "echo",  "cd",     "pwd",   "export", "read",  "printf",
                                                  "test",  "source", "alias", "unset",  "shift", "exit",
                                                  "set",   "eval",   "exec",  "trap",   "umask", "wait",
                                                  "kill",  "type",   "true",  "false",  "ls",    "cat",
                                                  "mkdir", "rm",     "cp",    "mv",     "grep",  "sed" };

static const char* const syntax_asm_registers[] = { "al",  "ah",  "ax",  "eax",   "bl", "bh",  "bx",  "ebx",
                                                    "cl",  "ch",  "cx",  "ecx",   "dl", "dh",  "dx",  "edx",
                                                    "si",  "esi", "di",  "edi",   "sp", "esp", "bp",  "ebp",
                                                    "cs",  "ds",  "es",  "fs",    "gs", "ss",  "cr0", "cr2",
                                                    "cr3", "cr4", "eip", "eflags" };

static const char* const syntax_asm_words[] = {
    "mov",   "movzx", "movsx", "add",   "adc",   "sub",  "sbb",   "mul",   "imul",   "div",
    "idiv",  "inc",   "dec",   "and",   "or",    "xor",  "not",   "shl",   "shr",    "sal",
    "sar",   "rol",   "ror",   "cmp",   "test",  "jmp",  "je",    "jne",   "jz",     "jnz",
    "jl",    "jle",   "jg",    "jge",   "jb",    "jbe",  "ja",    "jae",   "call",   "ret",
    "push",  "pop",   "lea",   "int",   "iret",  "cli",  "sti",   "hlt",   "nop",    "loop",
    "in",    "out",   "xchg",  "cdq",   "cld",   "std",  "rep",   "stosb", "stosd",  "movsb",
    "movsd", "lodsb", "scasb", "leave", "enter", "sete", "setne", "cmove", "cmovne", "bswap"
};

static const char* const syntax_asm_directives[] = {
    "section",  "global", "extern",  "bits",   "org",   "db",     "dw",      "dd",        "dq",
    "resb",     "resw",   "resd",    "times",  "equ",   "incbin", "%macro",  "%endmacro", "%define",
    "%include", "%ifdef", "%ifndef", "%endif", "%else", "align",  "default", "cpu"
};

/* Returns the class of a Markdown token; sets *end to its last byte + 1. */
static unsigned char syntax_markdown(syntax_state* s, const char* t, u32 n, u32 i, u32* end) {
    u32 line = i;
    while (line && t[line - 1] != '\n') {
        --line;
    }
    int at_start = 1;
    for (u32 p = line; p < i; ++p) {
        if (!syntax_space(t[p])) {
            at_start = 0;
            break;
        }
    }
    if (s->mode == 1) { /* fenced code block */
        if (at_start && i + 2 < n && t[i] == '`' && t[i + 1] == '`' && t[i + 2] == '`') {
            s->mode = 0;
            while (*end < n && t[*end] != '\n') {
                ++*end;
            }
            return ST_CODE;
        }
        while (*end < n && t[*end] != '\n') {
            ++*end;
        }
        return ST_CODE;
    }
    if (at_start && i + 2 < n && t[i] == '`' && t[i + 1] == '`' && t[i + 2] == '`') {
        s->mode = 1;
        while (*end < n && t[*end] != '\n') {
            ++*end;
        }
        return ST_CODE;
    }
    if (at_start && t[i] == '#') {
        u32 hashes = 0;
        while (i + hashes < n && t[i + hashes] == '#') {
            ++hashes;
        }
        if (hashes <= 6) {
            while (*end < n && t[*end] != '\n') {
                ++*end;
            }
            return ST_HEADING;
        }
    }
    if (at_start && t[i] == '>') {
        while (*end < n && t[*end] != '\n') {
            ++*end;
        }
        return ST_COMMENT;
    }
    if (at_start && (t[i] == '-' || t[i] == '*' || t[i] == '+') && i + 1 < n && t[i + 1] == ' ') {
        ++*end;
        return ST_OP;
    }
    if (at_start && t[i] == '|') {
        return ST_PUNCT;
    }
    if (t[i] == '`') {
        ++i;
        while (i < n && t[i] != '`' && t[i] != '\n') {
            ++i;
        }
        *end = i < n && t[i] == '`' ? i + 1 : i;
        return ST_CODE;
    }
    if ((t[i] == '*' && i + 1 < n && t[i + 1] == '*') || (t[i] == '_' && i + 1 < n && t[i + 1] == '_')) {
        char mark = t[i];
        u32 p = i + 2;
        while (p + 1 < n && !(t[p] == mark && t[p + 1] == mark) && t[p] != '\n') {
            ++p;
        }
        *end = p + 1 < n && t[p] == mark && t[p + 1] == mark ? p + 2 : i + 2;
        return ST_BOLD;
    }
    if (t[i] == '*' || t[i] == '_') {
        char mark = t[i];
        u32 p = i + 1;
        while (p < n && t[p] != mark && t[p] != '\n') {
            ++p;
        }
        *end = p < n && t[p] == mark ? p + 1 : i + 1;
        return ST_ITALIC;
    }
    if (t[i] == '!' && i + 1 < n && t[i + 1] == '[') {
        u32 p = i + 2;
        while (p < n && t[p] != ']' && t[p] != '\n') {
            ++p;
        }
        if (p + 1 < n && t[p] == ']' && t[p + 1] == '(') {
            ++p;
            while (p < n && t[p] != ')' && t[p] != '\n') {
                ++p;
            }
            *end = p < n && t[p] == ')' ? p + 1 : p;
            return ST_TAG;
        }
    }
    if (t[i] == '[') {
        u32 p = i + 1;
        while (p < n && t[p] != ']' && t[p] != '\n') {
            ++p;
        }
        if (p + 1 < n && t[p] == ']' && t[p + 1] == '(') {
            ++p;
            while (p < n && t[p] != ')' && t[p] != '\n') {
                ++p;
            }
            *end = p < n && t[p] == ')' ? p + 1 : p;
            return ST_LINK;
        }
    }
    if (t[i] == '<') {
        u32 p = i + 1;
        while (p < n && t[p] != '>' && t[p] != '\n') {
            ++p;
        }
        if (p < n && t[p] == '>') {
            *end = p + 1;
            return ST_TAG;
        }
    }
    if (at_start && i + 2 < n && t[i] == '`' && t[i + 1] == '`' && t[i + 2] == '`') {
        return ST_CODE;
    }
    if (syntax_digit(t[i]) && at_start) {
        u32 p = i;
        while (p < n && syntax_digit(t[p])) {
            ++p;
        }
        if (p < n && (t[p] == '.' || t[p] == ')')) {
            *end = p + 1;
            return ST_NUMBER;
        }
    }
    ++*end;
    return ST_TEXT;
}

static unsigned char syntax_token(syntax_state* s, const char* t, u32 n, u32 i) {
    if (i >= n) {
        return ST_TEXT;
    }
    if (i < s->token_end) {
        return s->token;
    }
    u32 end = i + 1;
    unsigned char token = ST_TEXT;
    char c = t[i], next = i + 1 < n ? t[i + 1] : 0;
    if (!s->language) {
        s->token_end = i + 1;
        s->token = ST_TEXT;
        return ST_TEXT;
    }
    if (s->language == SYN_MARKDOWN) {
        if (s->mode == 1) {
            token = syntax_markdown(s, t, n, i, &end);
        } else if (s->mode == 3) { /* block comment */
            if (c == '*' && next == '/') {
                s->mode = 0;
                end = i + 2;
            } else {
                while (end < n && !(t[end] == '*' && end + 1 < n && t[end + 1] == '/')) {
                    ++end;
                }
            }
            token = ST_COMMENT;
        } else if (c == '\n') {
            s->token_end = i + 1;
            s->token = ST_TEXT;
            return ST_TEXT;
        } else {
            token = syntax_markdown(s, t, n, i, &end);
        }
        s->token_end = end;
        s->token = token;
        return token;
    }
    if (c == '\n') {
        s->quote = s->escaped = 0;
        if (s->mode != 3) {
            s->mode = 0;
        }
        s->token_end = i + 1;
        s->token = ST_TEXT;
        return ST_TEXT;
    }
    if (s->mode == 3) { /* C block comment */
        if (c == '*' && next == '/') {
            s->mode = 0;
            end = i + 2;
        } else {
            while (end < n && !(t[end] == '*' && end + 1 < n && t[end + 1] == '/') && t[end] != '\n') {
                ++end;
            }
        }
        s->token_end = end;
        s->token = ST_COMMENT;
        return ST_COMMENT;
    }
    if (s->mode == 2) { /* string continues on the same line only */
        if (c == s->quote && !s->escaped) {
            s->mode = 0;
            end = i + 1;
        } else {
            while (end < n && t[end] != '\n' && !(t[end] == s->quote && t[end - 1] != '\\')) {
                ++end;
            }
            if (end < n && t[end] == s->quote) {
                ++end;
                s->mode = 0;
            }
        }
        s->token_end = end;
        s->token = ST_STRING;
        return ST_STRING;
    }
    if (s->mode == 1) { /* shell-style line comment */
        while (end < n && t[end] != '\n') {
            ++end;
        }
        s->mode = 0;
        s->token_end = end;
        s->token = ST_COMMENT;
        return ST_COMMENT;
    }
    int shell = s->language == SYN_SCRIPT;
    int config = s->language == SYN_CONFIG;
    int asm_lang = s->language == SYN_ASM;
    if (c == '#' && (shell || config) && !asm_lang) {
        while (end < n && t[end] != '\n') {
            ++end;
        }
        s->token_end = end;
        s->token = ST_COMMENT;
        return ST_COMMENT;
    }
    if (asm_lang && (c == ';' || (c == '#' && i == 0))) {
        while (end < n && t[end] != '\n') {
            ++end;
        }
        s->token_end = end;
        s->token = ST_COMMENT;
        return ST_COMMENT;
    }
    if (config && c == ';') {
        while (end < n && t[end] != '\n') {
            ++end;
        }
        s->token_end = end;
        s->token = ST_COMMENT;
        return ST_COMMENT;
    }
    if ((s->language == SYN_C || asm_lang) && c == '/' && next == '/' && !asm_lang) {
        while (end < n && t[end] != '\n') {
            ++end;
        }
        s->token_end = end;
        s->token = ST_COMMENT;
        return ST_COMMENT;
    }
    if (s->language == SYN_C && c == '/' && next == '*') {
        s->mode = 3;
        end = i + 2;
        while (end < n && !(t[end] == '*' && end + 1 < n && t[end + 1] == '/')) {
            ++end;
        }
        if (end + 1 < n) {
            end += 2;
            s->mode = 0;
        }
        s->token_end = end;
        s->token = ST_COMMENT;
        return ST_COMMENT;
    }
    if (c == '"' || c == '\'') {
        s->quote = c;
        s->mode = 2;
        ++end;
        while (end < n && t[end] != '\n' && t[end] != c) {
            if (t[end] == '\\' && end + 1 < n) {
                ++end;
            }
            ++end;
        }
        if (end < n && t[end] == c) {
            ++end;
            s->mode = 0;
        }
        s->token_end = end;
        s->token = ST_STRING;
        return ST_STRING;
    }
    if (s->language == SYN_C && c == '#' && i == 0) {
        while (end < n && t[end] != '\n') {
            ++end;
        }
        s->token_end = end;
        s->token = ST_PREPROC;
        return ST_PREPROC;
    }
    if (s->language == SYN_C && c == '#' && i) {
        u32 p = i;
        while (p && syntax_space(t[p - 1])) {
            --p;
        }
        if (!p || t[p - 1] == '\n') {
            while (end < n && t[end] != '\n') {
                ++end;
            }
            s->token_end = end;
            s->token = ST_PREPROC;
            return ST_PREPROC;
        }
    }
    if (shell && c == '$') {
        ++end;
        if (end < n && (t[end] == '{' || t[end] == '(')) {
            char close = t[end] == '{' ? '}' : ')';
            ++end;
            while (end < n && t[end] != close && t[end] != '\n') {
                ++end;
            }
            if (end < n && t[end] == close) {
                ++end;
            }
        } else {
            while (end < n && syntax_word(t[end])) {
                ++end;
            }
        }
        s->token_end = end;
        s->token = ST_VARIABLE;
        return ST_VARIABLE;
    }
    if (syntax_digit(c) || (c == '0' && (next == 'x' || next == 'b' || next == 'X' || next == 'B'))) {
        end = i;
        if (t[end] == '0' && end + 1 < n && (t[end + 1] == 'x' || t[end + 1] == 'X')) {
            end += 2;
            while (end < n
                   && ((t[end] >= '0' && t[end] <= '9') || (t[end] >= 'a' && t[end] <= 'f')
                       || (t[end] >= 'A' && t[end] <= 'F'))) {
                ++end;
            }
        } else {
            while (end < n
                   && (syntax_digit(t[end]) || t[end] == '.' || t[end] == 'x' || t[end] == 'X'
                       || (t[end] >= 'a' && t[end] <= 'f') || (t[end] >= 'A' && t[end] <= 'F'))) {
                ++end;
            }
            while (end < n
                   && (t[end] == 'u' || t[end] == 'U' || t[end] == 'l' || t[end] == 'L' || t[end] == 'f'
                       || t[end] == 'F')) {
                ++end;
            }
        }
        s->token_end = end;
        s->token = ST_NUMBER;
        return ST_NUMBER;
    }
    if (config && c == '[') {
        while (end < n && t[end] != ']' && t[end] != '\n') {
            ++end;
        }
        if (end < n && t[end] == ']') {
            ++end;
        }
        s->token_end = end;
        s->token = ST_KEYWORD;
        return ST_KEYWORD;
    }
    if (syntax_word(c)) {
        end = syntax_word_end(t, n, i);
        int start_of_line = i == 0 || (i && (t[i - 1] == '\n'));
        unsigned char kind = ST_TEXT;
        if (asm_lang && end < n && t[end] == ':') {
            kind = ST_LABEL;
        } else if (
            asm_lang
            && syntax_in(
                t,
                i,
                end,
                syntax_asm_registers,
                sizeof(syntax_asm_registers) / sizeof(syntax_asm_registers[0]))) {
            kind = ST_REGISTER;
        } else if (
            asm_lang
            && syntax_in(
                t,
                i,
                end,
                syntax_asm_directives,
                sizeof(syntax_asm_directives) / sizeof(syntax_asm_directives[0]))) {
            kind = ST_DIRECTIVE;
        } else if (
            asm_lang
            && syntax_in(
                t, i, end, syntax_asm_words, sizeof(syntax_asm_words) / sizeof(syntax_asm_words[0]))) {
            kind = ST_KEYWORD;
        } else if (
            shell
            && syntax_in(
                t, i, end, syntax_sh_keywords, sizeof(syntax_sh_keywords) / sizeof(syntax_sh_keywords[0]))) {
            kind = ST_KEYWORD;
        } else if (
            shell
            && syntax_in(
                t, i, end, syntax_sh_builtins, sizeof(syntax_sh_builtins) / sizeof(syntax_sh_builtins[0]))) {
            kind = ST_FUNC;
        } else if (
            s->language == SYN_C
            && syntax_in(t, i, end, syntax_c_types, sizeof(syntax_c_types) / sizeof(syntax_c_types[0]))) {
            kind = ST_TYPE;
        } else if (
            s->language == SYN_C
            && syntax_in(t, i, end, syntax_c_words, sizeof(syntax_c_words) / sizeof(syntax_c_words[0]))) {
            kind = ST_KEYWORD;
        } else if (
            s->language == SYN_C
            && syntax_in(
                t, i, end, syntax_c_constants, sizeof(syntax_c_constants) / sizeof(syntax_c_constants[0]))) {
            kind = ST_CONSTANT;
        } else if (config && (!start_of_line || 1)) {
            u32 p = end;
            while (p < n && syntax_space(t[p])) {
                ++p;
            }
            kind = p < n && (t[p] == '=' || t[p] == ':') ? ST_TYPE : ST_TEXT;
        } else if (s->language == SYN_C) {
            u32 p = end;
            while (p < n && syntax_space(t[p])) {
                ++p;
            }
            kind = p < n && t[p] == '(' ? ST_FUNC : ST_TEXT;
        }
        s->token_end = end;
        s->token = kind;
        return kind;
    }
    if (c == '+' || c == '-' || c == '*' || c == '/' || c == '%' || c == '=' || c == '<' || c == '>'
        || c == '!' || c == '&' || c == '|' || c == '^' || c == '~' || c == '?' || c == ':') {
        s->token_end = i + 1;
        s->token = ST_OP;
        return ST_OP;
    }
    if (c == '(' || c == ')' || c == '{' || c == '}' || c == '[' || c == ']' || c == ';' || c == ','
        || c == '.') {
        s->token_end = i + 1;
        s->token = ST_PUNCT;
        return ST_PUNCT;
    }
    s->token_end = i + 1;
    s->token = ST_TEXT;
    return ST_TEXT;
}

/* Legacy mapping used by the unthemed editor and the host tests. */
static __attribute__((unused)) unsigned char syntax_color(
    syntax_state* s, const char* text, u32 n, u32 i, unsigned char normal) {
    switch (syntax_token(s, text, n, i)) {
        case ST_COMMENT:
            return TUI_COMMENT;
        case ST_STRING:
            return TUI_STRING;
        case ST_NUMBER:
            return TUI_NUMBER;
        case ST_KEYWORD:
        case ST_TYPE:
        case ST_DIRECTIVE:
        case ST_LABEL:
        case ST_REGISTER:
        case ST_HEADING:
            return TUI_KEYWORD;
        default:
            return normal;
    }
}
