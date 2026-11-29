/* KCED - Kintsugi Code Editor.
 *
 * A compact source-code editor for the 80x25 TUI. It reuses the shared lexer
 * (syntax.h) and the shared TUI runtime (ktuilib.h). Unlike KUNED this tool is
 * optimised for writing code: permanent line-number gutter, language selector,
 * bracket-aware status, goto-line and incremental search. */
#include "ktuilib.h"
#include "syntax.h"

#define KCED_CAPACITY 131072u
#define KCED_ROWS 22
#define KCED_GUTTER 6
#define KCED_WIDTH (80 - KCED_GUTTER)
#define KCED_UNDO 6

typedef struct {
    char* data;
    u32 length;
    u32 cursor;
    u32 top;
} kced_snapshot;

static kced_snapshot undo_stack[KCED_UNDO];
static u32 undo_count;

static void kced_remember(const char* text, u32 length, u32 cursor) {
    if (undo_count == KCED_UNDO) {
        free(undo_stack[0].data);
        for (u32 i = 1; i < KCED_UNDO; ++i) {
            undo_stack[i - 1] = undo_stack[i];
        }
        --undo_count;
    }
    char* copy = malloc(length + 1);
    if (!copy) {
        return;
    }
    for (u32 i = 0; i < length; ++i) {
        copy[i] = text[i];
    }
    undo_stack[undo_count].data = copy;
    undo_stack[undo_count].length = length;
    undo_stack[undo_count].cursor = cursor;
    ++undo_count;
}

static void kced_undo(char* text, u32* length, u32* cursor) {
    if (!undo_count) {
        return;
    }
    --undo_count;
    kced_snapshot* snap = &undo_stack[undo_count];
    u32 limit = *length < snap->length ? *length : snap->length;
    for (u32 i = 0; i < limit; ++i) {
        text[i] = snap->data[i];
    }
    /* Growing back needs the saved bytes; shrinking needs truncation only. */
    if (snap->length > *length) {
        for (u32 i = *length; i < snap->length; ++i) {
            text[i] = snap->data[i];
        }
    }
    *length = snap->length;
    *cursor = snap->cursor < *length ? snap->cursor : *length;
    free(snap->data);
    snap->data = 0;
}

static u32 kced_line_start(const char* text, u32 cursor) {
    while (cursor && text[cursor - 1] != '\n') {
        --cursor;
    }
    return cursor;
}

static u32 kced_line_end(const char* text, u32 length, u32 cursor) {
    while (cursor < length && text[cursor] != '\n') {
        ++cursor;
    }
    return cursor;
}

static int kced_find(const char* text, u32 length, const char* query, u32 from, u32* found) {
    u32 n = tui_len(query);
    if (!n || n > length) {
        return 0;
    }
    for (u32 step = 0; step <= length; ++step) {
        u32 at = (from + step) % (length + 1);
        if (n > length - at) {
            continue;
        }
        u32 j = 0;
        while (j < n && text[at + j] == query[j]) {
            ++j;
        }
        if (j == n) {
            *found = at;
            return 1;
        }
    }
    return 0;
}

static const char* kced_language_name(int language) {
    switch (language) {
        case SYN_C:
            return "C";
        case SYN_ASM:
            return "ASM";
        case SYN_SCRIPT:
            return "SHELL";
        case SYN_CONFIG:
            return "CONFIG";
        default:
            return "TEXT";
    }
}

int main(int argc, char** argv) {
    char path[256];
    tui_copy(path, argc > 1 ? argv[1] : "", sizeof(path));
    char* text = malloc(KCED_CAPACITY + 2);
    if (!text) {
        tui_message("KCED", "Out of memory");
        return 1;
    }
    u32 length = 0, cursor = 0, top = 0;
    int language_mode = 0; /* 0 auto, 1 C, 2 ASM, 3 shell */
    int dirty = 0;
    char query[96] = "";
    const char* status = "KCED | ^S save ^Q quit ^F find ^G line ^K language ^Z undo";

    if (*path) {
        tui_stat stat;
        int stat_result = tui_stat_path(path, &stat);
        if (!stat_result) {
            if (stat.directory || stat.size > KCED_CAPACITY) {
                free(text);
                tui_message("KCED", "File is too large or is a directory");
                return 1;
            }
            while (length < stat.size) {
                u32 want = stat.size - length;
                if (want > 4096) {
                    want = 4096;
                }
                int got = syscall(2, (u32)path, length, (u32)(text + length), want);
                if (got <= 0) {
                    free(text);
                    tui_message("KCED", "Read failed");
                    return 1;
                }
                length += (u32)got;
            }
        } else if (stat_result != -1) {
            free(text);
            tui_message("KCED", "Cannot open file");
            return 1;
        }
    }

    for (;;) {
        int language = language_mode ? language_mode : syntax_language(path);
        unsigned char color = 0x07;
        u32 row = 0, col = 0, line_no = 1, logical_col = 1;
        text[length] = 0;
        while (cursor && cursor < length && ((unsigned char)text[cursor] & 0xc0) == 0x80) {
            --cursor;
        }
        for (u32 i = 0; i < cursor; i = text_next(text, i)) {
            if (text[i] == '\n') {
                ++line_no;
                logical_col = 1;
            } else {
                ++logical_col;
            }
            if (text[i] == '\n' || ++col == KCED_WIDTH) {
                ++row;
                col = 0;
            }
        }
        if (row < top) {
            top = row;
        }
        if (row >= top + KCED_ROWS) {
            top = row - KCED_ROWS + 1;
        }

        tui_clear(color);
        tui_bar(0, "kced - Kintsugi Code Editor");
        tui_text(38, 0, *path ? path : "[new file]", 0x70);
        if (dirty) {
            tui_text(78, 0, "*", 0x70);
        }

        syntax_state syntax = { .language = language };
        u32 r = 0, c = 0, line = 1;
        int number_drawn = 0;
        if (!top) {
            tui_number(0, 1, 1, 0x08);
            number_drawn = 1;
        }
        for (u32 i = 0; i < length && r < top + KCED_ROWS; i = text_next(text, i)) {
            unsigned char ch = text[i];
            unsigned char ink = syntax_color(&syntax, text, length, i, color);
            if (ch == '\n') {
                ++r;
                ++line;
                c = 0;
                if (r >= top && r < top + KCED_ROWS) {
                    tui_number(0, r - top + 1, line, 0x08);
                    number_drawn = 1;
                }
                continue;
            }
            if (r >= top) {
                if (!number_drawn && c == 0) {
                    tui_number(0, r - top + 1, line, 0x08);
                    number_drawn = 1;
                }
                tui_textn(c + KCED_GUTTER, r - top + 1, text + i, 1, ink);
            }
            if (++c == KCED_WIDTH) {
                ++r;
                c = 0;
                number_drawn = 0;
            }
        }
        tui_bar(23, status);
        tui_text(1, 24, kced_language_name(language), 0x70);
        tui_text(12, 24, "Ln", 0x70);
        tui_number(15, 24, line_no, 0x70);
        tui_text(22, 24, "Col", 0x70);
        tui_number(26, 24, logical_col, 0x70);
        tui_number(34, 24, length, 0x70);
        tui_text(42, 24, "bytes", 0x70);
        tui_bar(24, "");
        tui_text(52, 24, "^S save ^Q quit ^F find ^G line ^K lang ^Z undo ^E help", 0x70);
        tui_present(col + KCED_GUTTER, row - top + 1);

        int key = tui_key(1);
        char encoded[4];
        u32 add = text_key(key, encoded);
        if (key == '\n') {
            encoded[0] = '\n';
            add = 1;
        }
        u32 next;

        if (key == 17 || key == 27) { /* ^Q / Esc */
            if (!dirty || tui_confirm("Discard unsaved changes? y/N")) {
                break;
            }
        } else if (key == 19 || key == 1) { /* ^S / ^A: save / save as */
            char target[256];
            tui_copy(target, path, sizeof(target));
            if ((key == 1 || !*target) && !tui_prompt("Save as:", target, sizeof(target))) {
                continue;
            }
            if (!syscall(10, (u32)target, (u32)text, length, 0)) {
                tui_copy(path, target, sizeof(path));
                dirty = 0;
                status = "Saved";
            } else {
                status = "Save failed";
            }
        } else if (key == 5) { /* ^E: help */
            tui_message("KCED help", "Arrows navigate. ^S save ^Q quit ^F find ^G line ^K lang ^Z undo");
        } else if (key == 6) { /* ^F */
            if (tui_prompt("Find literal text:", query, sizeof(query))) {
                if (kced_find(text, length, query, cursor, &next)) {
                    cursor = next;
                    status = "Found";
                } else {
                    status = "Not found";
                }
            }
        } else if (key == 14) { /* ^N */
            if (kced_find(text, length, query, cursor + (cursor < length), &next)) {
                cursor = next;
                status = "Found (wrapped)";
            } else {
                status = "Not found";
            }
        } else if (key == 7) { /* ^G */
            char value[16] = "";
            if (tui_prompt("Go to line:", value, sizeof(value))) {
                u32 target = 0;
                int valid = *value != 0;
                for (u32 i = 0; value[i]; ++i) {
                    if (value[i] < '0' || value[i] > '9' || target > 1000000) {
                        valid = 0;
                        break;
                    }
                    target = target * 10 + (u32)(value[i] - '0');
                }
                if (valid && target) {
                    cursor = 0;
                    for (u32 ln = 1; cursor < length && ln < target; ++cursor) {
                        if (text[cursor] == '\n') {
                            ++ln;
                        }
                    }
                    status = "Line selected";
                } else {
                    status = "Invalid line";
                }
            }
        } else if (key == 11) { /* ^K: auto -> C -> ASM -> shell */
            language_mode = (language_mode + 1) % 4;
            status = "Language: auto/C/ASM/shell";
        } else if (key == 26) { /* ^Z */
            if (undo_count) {
                kced_undo(text, &length, &cursor);
                dirty = 1;
                status = "Undo";
            } else {
                status = "No undo left";
            }
        } else if (
            key == TUI_PAGE_UP || key == TUI_PAGE_DOWN || key == TUI_SCROLL_UP || key == TUI_SCROLL_DOWN) {
            u32 steps = (key == TUI_PAGE_UP || key == TUI_PAGE_DOWN) ? KCED_ROWS - 1 : 1;
            int down = (key == TUI_PAGE_DOWN || key == TUI_SCROLL_DOWN);
            while (steps--) {
                if (down) {
                    cursor = kced_line_end(text, length, cursor);
                    if (cursor < length) {
                        ++cursor;
                    }
                } else {
                    cursor = kced_line_start(text, cursor);
                    if (cursor) {
                        --cursor;
                        cursor = kced_line_start(text, cursor);
                    }
                }
            }
        } else if (key == TUI_LEFT && cursor) {
            cursor = text_prev(text, cursor);
        } else if (key == TUI_RIGHT && cursor < length) {
            cursor = text_next(text, cursor);
        } else if (key == TUI_HOME) {
            cursor = kced_line_start(text, cursor);
        } else if (key == TUI_END) {
            cursor = kced_line_end(text, length, cursor);
        } else if (key == TUI_UP) {
            u32 column = logical_col - 1;
            cursor = kced_line_start(text, cursor);
            if (cursor) {
                --cursor;
                cursor = kced_line_start(text, cursor);
                while (column-- && cursor < length && text[cursor] != '\n') {
                    cursor = text_next(text, cursor);
                }
            }
        } else if (key == TUI_DOWN) {
            u32 column = logical_col - 1;
            cursor = kced_line_end(text, length, cursor);
            if (cursor < length) {
                ++cursor;
            }
            while (column-- && cursor < length && text[cursor] != '\n') {
                cursor = text_next(text, cursor);
            }
        } else if (key == 8 && cursor) { /* backspace */
            kced_remember(text, length, cursor);
            u32 start = text_prev(text, cursor);
            u32 count = cursor - start;
            for (u32 i = start; i + count < length; ++i) {
                text[i] = text[i + count];
            }
            length -= count;
            cursor = start;
            dirty = 1;
        } else if (key == TUI_DELETE && cursor < length) {
            kced_remember(text, length, cursor);
            u32 end = text_next(text, cursor);
            u32 count = end - cursor;
            for (u32 i = end; i < length; ++i) {
                text[i - count] = text[i];
            }
            length -= count;
            dirty = 1;
        } else if (key == '\t' && length + 4 <= KCED_CAPACITY) {
            kced_remember(text, length, cursor);
            for (u32 i = length; i > cursor; --i) {
                text[i + 3] = text[i - 1];
            }
            for (u32 i = 0; i < 4; ++i) {
                text[cursor++] = ' ';
            }
            length += 4;
            dirty = 1;
        } else if (add && length + add <= KCED_CAPACITY) {
            kced_remember(text, length, cursor);
            for (u32 i = length; i > cursor; --i) {
                text[i + add - 1] = text[i - 1];
            }
            for (u32 i = 0; i < add; ++i) {
                text[cursor++] = encoded[i];
            }
            length += add;
            dirty = 1;
        }
    }

    free(text);
    while (undo_count) {
        --undo_count;
        free(undo_stack[undo_count].data);
    }
    return 0;
}
