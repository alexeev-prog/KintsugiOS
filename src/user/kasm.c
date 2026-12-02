/* KASM — small two-pass x86-32 assembler for KintsugiOS.
 *
 * Syntax: Intel order (`mov eax, 1`), `;` comments, `label:`, `section .text`
 * and `section .data`, directives `db/dw/dd`. Labels in jumps and dd are
 * resolved after both sections are laid out, so forward references work.
 *
 * Output is the same ELF32 ET_EXEC shape the kernel already loads: one R+X
 * PT_LOAD at 0x40000000, entry = `_start` (or the first emitted byte).
 */

#include "runtime.h"

typedef unsigned char u8;

#define SRC_MAX 16384u
#define CODE_MAX 8192u
#define DATA_MAX 4096u
#define SYMBOLS_MAX 128
#define FIXUPS_MAX 128
#define NAME_MAX 32

enum {
    SEC_TEXT = 1,
    SEC_DATA = 2
};

typedef struct {
    char name[NAME_MAX];
    u32 offset;
    int section;
} symbol_t;

typedef struct {
    u32 field; /* offset in the output image */
    u32 section; /* where the field lives */
    u32 line; /* source line, for "undefined label" diagnostics */
    char name[NAME_MAX];
    int relative; /* rel32 vs absolute imm32 */
} fixup_t;

static char source[SRC_MAX];
static u32 source_length;
static u8 text[CODE_MAX], data[DATA_MAX];
static u32 text_length, data_length;
static symbol_t symbols[SYMBOLS_MAX];
static u32 symbol_count;
static fixup_t fixups[FIXUPS_MAX];
static u32 fixup_count;
static int current_section = SEC_TEXT;
static int assemble_error;
/* Source line for diagnostics: "kasm: line 12: unknown mnemonic 'movl'". */
static u32 current_line = 1;

static void kasm_error(const char* message) {
    if (assemble_error) {
        return;
    }
    assemble_error = 1;
    char buffer[160];
    int n = snprintf(buffer, sizeof(buffer), "kasm: line %u: %s\n", current_line, message);
    if (n > 0) {
        write(1, buffer, (u32)n);
    }
}

static void kasm_error_name(const char* prefix, const char* name) {
    if (assemble_error) {
        return;
    }
    assemble_error = 1;
    char buffer[160];
    int n = snprintf(buffer, sizeof(buffer), "kasm: line %u: %s '%s'\n", current_line, prefix, name);
    if (n > 0) {
        write(1, buffer, (u32)n);
    }
}

/* ------------------------------------------------------------------ helpers */

static int lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int same(const char* a, const char* b) {
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return lower((unsigned char)*a) == lower((unsigned char)*b);
}

static int reg32(const char* name) {
    static const char* const regs[] = { "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi" };
    for (int i = 0; i < 8; ++i) {
        if (same(name, regs[i])) {
            return i;
        }
    }
    return -1;
}

static int is_identifier(const char* token) {
    char c = token[0];
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.';
}

static int parse_number(const char* token) {
    if (token[0] == '\'' && token[1]) {
        char c = token[1];
        if (c == '\\' && token[2]) {
            char e = token[2];
            c = e == 'n' ? '\n' : e == 't' ? '\t' : e == '0' ? 0 : e;
        }
        return c;
    }
    int base = 10, sign = 1;
    if (*token == '-') {
        sign = -1;
        ++token;
    }
    if (token[0] == '0' && (token[1] == 'x' || token[1] == 'X')) {
        base = 16;
        token += 2;
    }
    int value = 0;
    while (*token) {
        int digit = *token >= '0' && *token <= '9' ? *token - '0'
            : lower((unsigned char)*token) >= 'a' && lower((unsigned char)*token) <= 'f'
            ? lower((unsigned char)*token) - 'a' + 10
            : -1;
        if (digit < 0 || digit >= base) {
            return sign * value;
        }
        value = value * base + digit;
        ++token;
    }
    return sign * value;
}

static void emit(u8 byte) {
    u8* target = current_section == SEC_DATA ? data : text;
    u32* length = current_section == SEC_DATA ? &data_length : &text_length;
    u32 capacity = current_section == SEC_DATA ? DATA_MAX : CODE_MAX;
    if (*length < capacity) {
        target[(*length)++] = byte;
    } else {
        kasm_error("output section overflow");
    }
}

static void emit32(u32 value) {
    emit((u8)value);
    emit((u8)(value >> 8));
    emit((u8)(value >> 16));
    emit((u8)(value >> 24));
}

static u32 here(void) {
    return current_section == SEC_DATA ? data_length : text_length;
}

/* Symbols keep their section-relative offset; the fixup pass adds the final
 * .text size for data labels (which may be declared before .text is parsed). */
static u32 symbol_offset(void) {
    return here();
}

static void add_symbol(const char* name) {
    for (u32 i = 0; i < symbol_count; ++i) {
        if (same(symbols[i].name, name)) {
            symbols[i].offset = symbol_offset();
            symbols[i].section = current_section;
            return;
        }
    }
    if (symbol_count >= SYMBOLS_MAX) {
        kasm_error("too many symbols");
        return;
    }
    symbol_t* s = &symbols[symbol_count++];
    u32 n = 0;
    while (name[n] && n + 1 < NAME_MAX) {
        s->name[n] = name[n];
        ++n;
    }
    s->name[n] = 0;
    s->offset = symbol_offset();
    s->section = current_section;
}

static int find_symbol(const char* name) {
    for (u32 i = 0; i < symbol_count; ++i) {
        if (same(symbols[i].name, name)) {
            return (int)i;
        }
    }
    return -1;
}

/* Emit a 32-bit field, remembering a label reference for the fixup pass. */
static void emit_reference(const char* name, int relative) {
    u32 field = here();
    emit32(0);
    if (fixup_count >= FIXUPS_MAX) {
        kasm_error("too many label references");
        return;
    }
    fixup_t* f = &fixups[fixup_count++];
    f->field = field;
    f->section = current_section;
    f->line = current_line;
    f->relative = relative;
    u32 n = 0;
    while (name[n] && n + 1 < NAME_MAX) {
        f->name[n] = name[n];
        ++n;
    }
    f->name[n] = 0;
}

/* --------------------------------------------------------------- instruction */

static void emit_modrm_reg(int src, int dst, u8 opcode) {
    emit(opcode);
    emit((u8)(0xc0 | (src << 3) | dst));
}

/* Parse one instruction. Tokens are separated by spaces/commas. */
static void assemble_line(char* line) {
    while (*line == ' ' || *line == '\t') {
        ++line;
    }
    char* colon = line;
    while (*colon && *colon != ':' && *colon != ';' && *colon != ' ') {
        ++colon;
    }
    if (*colon == ':') {
        *colon = 0;
        add_symbol(line);
        char* rest = colon + 1;
        while (*rest == ' ') {
            ++rest;
        }
        if (!*rest || *rest == ';') {
            return;
        }
        line = rest;
    }
    char* semi = line;
    while (*semi && *semi != ';') {
        ++semi;
    }
    *semi = 0;
    char* tokens[8];
    int count = 0;
    char* p = line;
    while (*p && count < 8) {
        while (*p == ' ' || *p == '\t' || *p == ',') {
            ++p;
        }
        if (!*p) {
            break;
        }
        tokens[count++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ',') {
            if (*p == '\'') {
                ++p;
                while (*p && *p != '\'') {
                    ++p;
                }
                if (*p) {
                    ++p;
                }
                continue;
            }
            ++p;
        }
        if (*p) {
            *p++ = 0;
        }
    }
    if (!count) {
        return;
    }
    char* mnemonic = tokens[0];
    if (same(mnemonic, "section") && count > 1) {
        current_section = same(tokens[1], ".data") ? SEC_DATA : SEC_TEXT;
        return;
    }
    if (same(mnemonic, ".text")) {
        current_section = SEC_TEXT;
        return;
    }
    if (same(mnemonic, ".data")) {
        current_section = SEC_DATA;
        return;
    }
    /* .align N pads the current section to an N-byte boundary (NOP in code). */
    if ((same(mnemonic, "align") || same(mnemonic, ".align")) && count > 1) {
        int boundary = parse_number(tokens[1]);
        if (boundary < 1) {
            boundary = 1;
        }
        if (boundary > 256) {
            boundary = 256;
        }
        while (here() % (u32)boundary) {
            emit(current_section == SEC_DATA ? 0 : 0x90);
        }
        return;
    }
    /* GNU-style size aliases for db/dw/dd. */
    if (same(mnemonic, ".byte")) {
        mnemonic = "db";
    } else if (same(mnemonic, ".word")) {
        mnemonic = "dw";
    } else if (same(mnemonic, ".long")) {
        mnemonic = "dd";
    }
    if (same(mnemonic, "global") || same(mnemonic, "extern") || same(mnemonic, "bits")) {
        return; /* declarative; labels resolve without these */
    }
    if (same(mnemonic, "db") && count > 1) {
        for (int i = 1; i < count; ++i) {
            if (tokens[i][0] == '\'') {
                /* Character run: 'ASM OK' -> A S M space O K */
                const char* p = tokens[i] + 1;
                while (*p && *p != '\'') {
                    emit((u8)*p++);
                }
            } else {
                emit((u8)parse_number(tokens[i]));
            }
        }
        return;
    }
    if (same(mnemonic, "dw") && count > 1) {
        for (int i = 1; i < count; ++i) {
            u32 value = (u32)parse_number(tokens[i]);
            emit((u8)value);
            emit((u8)(value >> 8));
        }
        return;
    }
    if (same(mnemonic, "dd") && count > 1) {
        for (int i = 1; i < count; ++i) {
            if (is_identifier(tokens[i])) {
                emit_reference(tokens[i], 0);
            } else {
                emit32((u32)parse_number(tokens[i]));
            }
        }
        return;
    }
    if (same(mnemonic, "nop")) {
        emit(0x90);
        return;
    }
    if (same(mnemonic, "ret")) {
        emit(0xc3);
        return;
    }
    if (same(mnemonic, "hlt")) {
        emit(0xf4);
        return;
    }
    if (same(mnemonic, "int") && count > 1) {
        emit(0xcd);
        emit((u8)parse_number(tokens[1]));
        return;
    }
    if (same(mnemonic, "push") && count > 1) {
        int r = reg32(tokens[1]);
        if (r < 0) {
            assemble_error = 1;
            return;
        }
        emit((u8)(0x50 + r));
        return;
    }
    if (same(mnemonic, "pop") && count > 1) {
        int r = reg32(tokens[1]);
        if (r < 0) {
            assemble_error = 1;
            return;
        }
        emit((u8)(0x58 + r));
        return;
    }
    if (same(mnemonic, "inc") && count > 1) {
        int r = reg32(tokens[1]);
        if (r < 0) {
            assemble_error = 1;
            return;
        }
        emit((u8)(0x40 + r));
        return;
    }
    if (same(mnemonic, "dec") && count > 1) {
        int r = reg32(tokens[1]);
        if (r < 0) {
            assemble_error = 1;
            return;
        }
        emit((u8)(0x48 + r));
        return;
    }
    if (same(mnemonic, "jmp") && count > 1) {
        emit(0xe9);
        emit_reference(tokens[1], 1);
        return;
    }
    if (same(mnemonic, "call") && count > 1) {
        emit(0xe8);
        emit_reference(tokens[1], 1);
        return;
    }
    static const char* const jumps[] = { "je", "jne", "jl", "jg", "jle", "jge", "ja", "jb" };
    static const u8 jcc[8][2] = {
        { 0x0f, 0x84 },
        { 0x0f, 0x85 },
        { 0x0f, 0x8c },
        { 0x0f, 0x8f },
        { 0x0f, 0x8e },
        { 0x0f, 0x8d },
        { 0x0f, 0x87 },
        { 0x0f, 0x82 }
    };
    for (int i = 0; i < 8; ++i) {
        if (same(mnemonic, jumps[i]) && count > 1) {
            emit(jcc[i][0]);
            emit(jcc[i][1]);
            emit_reference(tokens[1], 1);
            return;
        }
    }
    if (same(mnemonic, "xor") && count > 2) {
        int dst = reg32(tokens[1]), src = reg32(tokens[2]);
        if (dst < 0 || src < 0) {
            assemble_error = 1;
            return;
        }
        emit_modrm_reg(src, dst, 0x31);
        return;
    }
    if ((same(mnemonic, "mov") || same(mnemonic, "add") || same(mnemonic, "sub") || same(mnemonic, "cmp")
         || same(mnemonic, "and") || same(mnemonic, "or"))
        && count > 2) {
        int dst = reg32(tokens[1]);
        if (dst < 0) {
            assemble_error = 1;
            return;
        }
        int src = reg32(tokens[2]);
        u8 regop = same(mnemonic, "add") ? 0x01
            : same(mnemonic, "sub")      ? 0x29
            : same(mnemonic, "cmp")      ? 0x39
            : same(mnemonic, "and")      ? 0x21
            : same(mnemonic, "or")       ? 0x09
                                         : 0x89;
        u8 immop = same(mnemonic, "add") ? 0x81
            : same(mnemonic, "sub")      ? 0x81
            : same(mnemonic, "cmp")      ? 0x81
            : same(mnemonic, "and")      ? 0x81
            : same(mnemonic, "or")       ? 0x81
                                         : 0xb8;
        if (src >= 0) {
            if (same(mnemonic, "mov")) {
                emit_modrm_reg(src, dst, 0x89); /* mov dst, src */
            } else if (same(mnemonic, "cmp")) {
                emit_modrm_reg(src, dst, 0x39);
            } else {
                emit_modrm_reg(src, dst, regop);
            }
            return;
        }
        if (same(mnemonic, "mov")) {
            emit((u8)(0xb8 + dst));
        } else {
            emit(immop);
            emit((u8)(0xc0 | dst));
        }
        if (is_identifier(tokens[2])) {
            emit_reference(tokens[2], 0);
        } else {
            emit32((u32)parse_number(tokens[2]));
        }
        return;
    }
    kasm_error_name("unknown mnemonic", mnemonic);
}

/* ------------------------------------------------------------------ output */

static void put32(u8* p, u32 value) {
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
    p[2] = (u8)(value >> 16);
    p[3] = (u8)(value >> 24);
}

static int write_elf(const char* path, u32 entry) {
    int fd = open(path, KOS_O_CREATE | KOS_O_WRITE | KOS_O_TRUNC);
    if (fd < 0) {
        return 0;
    }
    u32 total = text_length + data_length;
    u8 head[84];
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
    put32(head + 24, entry);
    put32(head + 28, 52);
    head[40] = 52;
    head[42] = 32;
    head[44] = 1;
    u8* ph = head + 52;
    put32(ph, 1);
    put32(ph + 4, 84);
    put32(ph + 8, 0x40000000u);
    put32(ph + 12, 0x40000000u);
    put32(ph + 16, total);
    put32(ph + 20, total);
    put32(ph + 24, 5);
    put32(ph + 28, 1);
    int h = write(fd, head, sizeof(head));
    int t = h == (int)sizeof(head) ? (text_length ? write(fd, text, text_length) : 0) : -1;
    int d = t == (int)text_length && data_length ? write(fd, data, data_length) : 0;
    int ok = h == (int)sizeof(head) && t == (int)text_length && (!data_length || d == (int)data_length);
    if (!ok) {
        char line[128];
        int n = snprintf(line, sizeof(line), "kasm: write failed (%d/%d/%d)\n", h, t, d);
        write(1, line, (u32)n);
    }
    close(fd);
    return ok;
}

int main(int argc, char** argv) {
    const char* banner = "KASM 0.1 - Kintsugi assembler (x86-32 ELF32)\n";
    write(1, banner, strlen(banner));
    const char *input = 0, *output = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) {
            output = argv[++i];
        } else {
            input = argv[i];
        }
    }
    if (!input) {
        const char* usage = "usage: kasm [-o out.elf] source.asm\n";
        write(1, usage, strlen(usage));
        return 2;
    }
    int fd = open(input, KOS_O_READ);
    if (fd < 0) {
        const char* message = "kasm: cannot open input\n";
        write(1, message, strlen(message));
        return 1;
    }
    for (;;) {
        u32 remaining = SRC_MAX - 1 - source_length;
        if (!remaining) {
            break;
        }
        int n = read(fd, source + source_length, remaining > 2048 ? 2048 : remaining);
        if (n <= 0) {
            break;
        }
        source_length += (u32)n;
    }
    close(fd);
    source[source_length] = 0;

    /* Pass 1: record labels and emit all instructions with fixups. */
    char* line = source;
    while (line && *line && !assemble_error) {
        char* end = line;
        while (*end && *end != '\n') {
            ++end;
        }
        int newline = *end != 0;
        if (newline) {
            *end = 0;
        }
        assemble_line(line);
        ++current_line;
        line = newline ? end + 1 : end;
    }
    /* Pass 2: resolve label references. */
    for (u32 i = 0; i < fixup_count && !assemble_error; ++i) {
        fixup_t* f = &fixups[i];
        int symbol = find_symbol(f->name);
        if (symbol < 0) {
            current_line = f->line ? f->line : current_line;
            kasm_error_name("undefined label", f->name);
            break;
        }
        u32 target =
            0x40000000u + symbols[symbol].offset + (symbols[symbol].section == SEC_DATA ? text_length : 0);
        u32 field = f->field;
        u32 value = f->relative ? target - (0x40000000u + field + 4) : target;
        u8* image = f->section == SEC_DATA ? data : text;
        image[field] = (u8)value;
        image[field + 1] = (u8)(value >> 8);
        image[field + 2] = (u8)(value >> 16);
        image[field + 3] = (u8)(value >> 24);
    }
    if (assemble_error) {
        const char* message = "kasm: assembly error\n";
        write(1, message, strlen(message));
        return 2;
    }
    int start = find_symbol("_start");
    u32 entry = start >= 0 ? 0x40000000u + symbols[start].offset : 0x40000000u;
    if (!output) {
        output = "/tmp/KASM.OUT.ELF";
    }
    if (!write_elf(output, entry)) {
        const char* message = "kasm: cannot write ELF output\n";
        write(1, message, strlen(message));
        return 1;
    }
    char line_buffer[128];
    int n = snprintf(
        line_buffer, sizeof(line_buffer), "wrote %s (%u+%u bytes)\n", output, text_length, data_length);
    write(1, line_buffer, (u32)n);
    return 0;
}
