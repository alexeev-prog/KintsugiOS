/* Bounded Vim-style motions/operators, shared with host tests. No terminal I/O.
 *
 * Supported normal-mode vocabulary: hjkl wbeWBE 0^$ gg G f/F/t/T % { } ,
 * operators d/c/y with motions and counts, >>/<<, x/X/s/S/D/C/Y/r/~ /J,
 * visual v/V with y/d/c/x/>/<</~/o, registers "a-"z and 1-9 p/P, undo through
 * the editor's journal. Everything is clamped to CAPACITY by the caller. */
typedef struct {
    u32 count, operator_count, anchor;
    int op, visual, linewise, reg, choose_reg, awaiting;
    char* registers[27];
    u32 sizes[27];
    unsigned char lines[27];
} vik_state;

static u32 vik_start(const char* t, u32 p) {
    while (p && t[p - 1] != '\n') {
        --p;
    }
    return p;
}

static u32 vik_end(const char* t, u32 n, u32 p) {
    while (p < n && t[p] != '\n') {
        ++p;
    }
    return p;
}

static int vik_class(unsigned char c) {
    if (c <= ' ') {
        return 0;
    }
    return (c >= 128 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || c == '_')
        ? 1
        : 2;
}

static int vik_word_class(unsigned char c) {
    return c <= ' ' ? 0 : 1;
}

static u32 vik_paragraph(const char* t, u32 n, u32 p, int forward) {
    if (forward) {
        while (p < n) {
            u32 end = vik_end(t, n, p);
            if (end >= n) {
                return n;
            }
            u32 next = end + 1;
            if (next >= n || t[next] == '\n') {
                return next < n ? next : n;
            }
            p = next;
        }
        return n;
    }
    if (!p) {
        return 0;
    }
    u32 line = vik_start(t, p);
    while (line) {
        u32 previous = vik_start(t, line - 1);
        if (vik_end(t, n, previous) == line - 1) {
            return previous;
        }
        line = previous;
    }
    return 0;
}

/* Bracket match for ()[]{} starting at or after p; returns the partner. */
static int vik_match(const char* t, u32 n, u32 p, u32* out) {
    while (p < n && t[p] != '(' && t[p] != ')' && t[p] != '[' && t[p] != ']' && t[p] != '{' && t[p] != '}'
           && t[p] != '\n') {
        ++p;
    }
    if (p >= n || t[p] == '\n') {
        return 0;
    }
    char open = t[p], close = open == '(' ? ')' : open == '[' ? ']' : open == '{' ? '}' : 0;
    int forward = close != 0;
    if (!close) {
        close = open;
        open = close == ')' ? '(' : close == ']' ? '[' : '{';
        forward = 0;
    }
    int depth = 0;
    if (forward) {
        for (u32 i = p; i < n; ++i) {
            if (t[i] == open) {
                ++depth;
            } else if (t[i] == close && --depth == 0) {
                *out = i;
                return 1;
            }
        }
    } else {
        for (u32 i = p + 1; i-- > 0;) {
            if (t[i] == close) {
                ++depth;
            } else if (t[i] == open && --depth == 0) {
                *out = i;
                return 1;
            }
        }
    }
    return 0;
}

static u32 vik_motion(const char* t, u32 n, u32 p, int key, u32 count) {
    while (count--) {
        u32 start = vik_start(t, p), end = vik_end(t, n, p);
        u32 col = text_columns(t + start, p - start);
        if (key == 'h' || key == TUI_LEFT) {
            if (p > start) {
                p = text_prev(t, p);
            }
        } else if (key == 'l' || key == TUI_RIGHT) {
            if (p < end) {
                p = text_next(t, p);
            }
        } else if (key == '0' || key == TUI_HOME) {
            p = start;
        } else if (key == '$' || key == TUI_END) {
            p = end > start ? text_prev(t, end) : end;
        } else if (key == '^') {
            p = start;
            while (p < end && (t[p] == ' ' || t[p] == '\t')) {
                ++p;
            }
        } else if (key == 'j' || key == TUI_DOWN) {
            if (end < n) {
                p = end + 1;
                end = vik_end(t, n, p);
                for (u32 c = 0; c < col && p < end; ++c) {
                    p = text_next(t, p);
                }
            }
        } else if (key == 'k' || key == TUI_UP) {
            if (start) {
                end = start - 1;
                p = vik_start(t, end);
                for (u32 c = 0; c < col && p < end; ++c) {
                    p = text_next(t, p);
                }
            }
        } else if (key == 'w' || key == 'W') {
            int (*kind)(unsigned char) = key == 'w' ? vik_class : vik_word_class;
            int current = p < n ? kind(t[p]) : 0;
            while (p < n && kind(t[p]) == current) {
                ++p;
            }
            while (p < n && !kind(t[p])) {
                ++p;
            }
        } else if (key == 'b' || key == 'B') {
            int (*kind)(unsigned char) = key == 'b' ? vik_class : vik_word_class;
            while (p && !kind(t[p - 1])) {
                --p;
            }
            int current = p ? kind(t[p - 1]) : 0;
            while (p && kind(t[p - 1]) == current) {
                --p;
            }
        } else if (key == 'e' || key == 'E') {
            int (*kind)(unsigned char) = key == 'e' ? vik_class : vik_word_class;
            if (p < n) {
                ++p;
            }
            while (p < n && !kind(t[p])) {
                ++p;
            }
            int current = p < n ? kind(t[p]) : 0;
            while (p + 1 < n && kind(t[p + 1]) == current) {
                ++p;
            }
        } else if (key == '{') {
            p = vik_paragraph(t, n, p, 0);
        } else if (key == '}') {
            p = vik_paragraph(t, n, p, 1);
        }
    }
    return p;
}

static void vik_yank(vik_state* v, const char* t, u32 begin, u32 end, int lines) {
    char* copy = malloc(end - begin + 1);
    if (!copy) {
        return;
    }
    for (u32 i = begin; i < end; ++i) {
        copy[i - begin] = t[i];
    }
    copy[end - begin] = 0;
    free(v->registers[v->reg]);
    v->registers[v->reg] = copy;
    v->sizes[v->reg] = end - begin;
    v->lines[v->reg] = (unsigned char)lines;
}

/* Indents or outdents every line of [begin, end) by `width` spaces. */
static void vik_shift(char* t, u32* n, u32 begin, u32 end, int width, int unindent) {
    u32 line = begin;
    while (line < end && line < *n) {
        u32 stop = vik_end(t, *n, line);
        if (unindent) {
            u32 remove = 0;
            while (remove < (u32)width && line + remove < stop && t[line + remove] == ' ') {
                ++remove;
            }
            if (remove) {
                for (u32 i = line + remove; i < *n; ++i) {
                    t[i - remove] = t[i];
                }
                *n -= remove;
                stop -= remove;
                end -= remove;
            }
        } else if (width > 0 && *n + (u32)width < CAPACITY) {
            for (u32 i = *n; i > line; --i) {
                t[i + (u32)width - 1] = t[i - 1];
            }
            for (int i = 0; i < width; ++i) {
                t[line + (u32)i] = ' ';
            }
            *n += (u32)width;
            stop += (u32)width;
            end += (u32)width;
        }
        if (stop >= *n) {
            break;
        }
        line = stop + 1;
    }
}

/* Returns 1 when consumed; ordinary insert/Ex/search remain in the editor. */
static int vik_key(vik_state* v, char* t, u32* n, u32* p, int key, int readonly, int* insert, int* dirty) {
    if (key == 27) {
        v->count = v->operator_count = 0;
        v->op = v->visual = v->choose_reg = v->awaiting = 0;
        return 1;
    }
    if (v->choose_reg) {
        if (key >= 'a' && key <= 'z') {
            v->reg = key - 'a' + 1;
        } else if (key >= 'A' && key <= 'Z') {
            v->reg = key - 'A' + 1;
        } else if (key >= '1' && key <= '9') {
            v->reg = key - '0';
        } else {
            v->reg = 0;
        }
        v->choose_reg = 0;
        return 1;
    }
    if (key == '"') {
        v->choose_reg = 1;
        return 1;
    }
    if (key >= '0' && key <= '9' && (key != '0' || v->count)) {
        if (v->count < 1000) {
            v->count = v->count * 10 + (u32)(key - '0');
        }
        return 1;
    }
    u32 count = v->count ? v->count : 1;
    int explicit_count = v->count != 0;
    v->count = 0;
    int op = v->op;
    u32 begin = *p, end = *p;
    int lines = 0;

    if (key == 'v' || key == 'V') {
        v->visual = !v->visual;
        v->linewise = key == 'V';
        v->anchor = *p;
        return 1;
    }
    if (v->visual && key == 'o') {
        u32 swap = v->anchor;
        v->anchor = *p;
        *p = swap;
        return 1;
    }
    if ((key == 'd' || key == 'c' || key == 'y' || key == '>' || key == '<') && !v->op && !v->visual) {
        v->op = key;
        v->operator_count = count;
        return 1;
    }
    if (key == 'r') {
        v->awaiting = 'r';
        return 1;
    }
    if (key == 'f' || key == 'F' || key == 't' || key == 'T') {
        v->awaiting = key;
        return 1;
    }
    if (v->awaiting == 'r') {
        v->awaiting = 0;
        if (readonly || *p >= *n || t[*p] == '\n') {
            return 1;
        }
        remember(t, *n, *p);
        t[*p] = (char)key;
        *dirty = 1;
        return 1;
    }
    if (v->awaiting) {
        int kind = v->awaiting;
        v->awaiting = 0;
        u32 start = vik_start(t, *p), stop = vik_end(t, *n, *p);
        u32 target = *p;
        int found = 0;
        if (kind == 'f' || kind == 't') {
            for (u32 i = text_next(t, *p); i < stop; i = text_next(t, i)) {
                if (t[i] == (char)key) {
                    target = kind == 't' ? text_prev(t, i) : i;
                    found = 1;
                    break;
                }
            }
        } else {
            u32 i = *p;
            while (i > start) {
                i = text_prev(t, i);
                if (t[i] == (char)key) {
                    target = kind == 'T' ? text_next(t, i) : i;
                    found = 1;
                    break;
                }
            }
        }
        if (!found) {
            return 1;
        }
        if (!op && !v->visual) {
            *p = target;
            return 1;
        }
        begin = *p < target ? *p : target;
        end = target;
        if (end < *n) {
            end = text_next(t, end);
        }
        count = 1;
        goto apply;
    }

    if (v->visual && (key == 'd' || key == 'c' || key == 'y' || key == 'x')) {
        begin = *p < v->anchor ? *p : v->anchor;
        end = *p > v->anchor ? *p : v->anchor;
        if (end < *n) {
            end = text_next(t, end);
        }
        lines = v->linewise;
        op = key == 'x' ? 'd' : key;
        if (lines) {
            begin = vik_start(t, begin);
            end = vik_end(t, *n, end ? end - 1 : 0);
            if (end < *n) {
                ++end;
            }
        }
    } else if (v->visual && (key == '>' || key == '<')) {
        begin = *p < v->anchor ? *p : v->anchor;
        end = *p > v->anchor ? *p : v->anchor;
        begin = vik_start(t, begin);
        end = vik_end(t, *n, end);
        if (end < *n) {
            ++end;
        }
        if (!readonly) {
            remember(t, *n, *p);
            vik_shift(t, n, begin, end, 4, key == '<');
            *p = begin;
            while (*p < *n && (t[*p] == ' ' || t[*p] == '\t')) {
                ++*p;
            }
            *dirty = 1;
        }
        v->visual = 0;
        return 1;
    } else if (v->visual && key == '~') {
        begin = *p < v->anchor ? *p : v->anchor;
        end = *p > v->anchor ? *p : v->anchor;
        if (end < *n) {
            end = text_next(t, end);
        }
        if (!readonly) {
            remember(t, *n, *p);
            for (u32 i = begin; i < end && i < *n; ++i) {
                if (t[i] >= 'a' && t[i] <= 'z') {
                    t[i] = (char)(t[i] - 32);
                } else if (t[i] >= 'A' && t[i] <= 'Z') {
                    t[i] = (char)(t[i] + 32);
                }
            }
            *dirty = 1;
        }
        v->visual = 0;
        return 1;
    } else if (op && key == op) {
        lines = 1;
        begin = vik_start(t, *p);
        end = begin;
        count *= v->operator_count;
        while (count--) {
            end = vik_end(t, *n, end);
            if (end < *n) {
                ++end;
            }
        }
    } else if (key == 'p' || key == 'P') {
        u32 size = v->sizes[v->reg];
        if (!readonly && size && count <= (CAPACITY - *n) / size) {
            remember(t, *n, *p);
            u32 at = *p;
            if (v->lines[v->reg]) {
                at = key == 'P' ? vik_start(t, at) : vik_end(t, *n, at);
                if (key == 'p' && at < *n) {
                    ++at;
                }
            } else if (key == 'p' && at < *n && t[at] != '\n') {
                ++at;
            }
            u32 separator = v->lines[v->reg] && key == 'p' && at == *n && at && t[at - 1] != '\n';
            u32 total = size * count + separator;
            if (total > CAPACITY - *n) {
                return 1;
            }
            for (u32 i = *n; i > at; --i) {
                t[i + total - 1] = t[i - 1];
            }
            if (separator) {
                t[at] = '\n';
            }
            for (u32 i = separator; i < total; ++i) {
                t[at + i] = v->registers[v->reg][(i - separator) % size];
            }
            *n += total;
            *p = at;
            *dirty = 1;
        }
        v->reg = 0;
        return 1;
    } else if (
        key == 'x' || key == 'X' || key == 'D' || key == 'C' || key == 's' || key == 'S' || key == 'Y') {
        op = key == 'C' || key == 's' || key == 'S' ? 'c' : 'd';
        if (key == 'x' || key == 's') {
            end = *p;
            while (count-- && end < *n) {
                end = text_next(t, end);
            }
        } else if (key == 'X') {
            begin = *p;
            while (count-- && begin) {
                begin = text_prev(t, begin);
            }
            end = *p;
            *p = begin;
            count = 1;
        } else if (key == 'S') {
            begin = vik_start(t, *p);
            end = vik_end(t, *n, *p);
            *p = begin;
            count = 1;
        } else if (key == 'Y') {
            op = 'y';
            lines = 1;
            begin = vik_start(t, *p);
            end = begin;
            while (count--) {
                end = vik_end(t, *n, end);
                if (end < *n) {
                    ++end;
                }
            }
            count = 1;
        } else {
            end = vik_end(t, *n, *p);
            count = 1;
        }
    } else if (key == '~') {
        if (!readonly) {
            remember(t, *n, *p);
            for (u32 i = 0; i < count && *p < *n && t[*p] != '\n'; ++i) {
                if (t[*p] >= 'a' && t[*p] <= 'z') {
                    t[*p] = (char)(t[*p] - 32);
                } else if (t[*p] >= 'A' && t[*p] <= 'Z') {
                    t[*p] = (char)(t[*p] + 32);
                }
                *p = text_next(t, *p);
            }
            *dirty = 1;
        }
        return 1;
    } else if (key == 'J') {
        if (!readonly) {
            remember(t, *n, *p);
            for (u32 joined = 0; joined < count; ++joined) {
                u32 stop = vik_end(t, *n, *p);
                if (stop >= *n) {
                    break;
                }
                u32 start = stop + 1;
                while (start < *n && (t[start] == ' ' || t[start] == '\t')) {
                    ++start;
                }
                int space = stop > vik_start(t, *p) && t[stop - 1] != ' ' && t[stop - 1] != '\t';
                u32 dest = space ? stop + 1 : stop;
                if (space) {
                    t[stop] = ' ';
                }
                for (u32 i = start; i < *n; ++i) {
                    t[dest + i - start] = t[i];
                }
                *n -= start - dest;
            }
            *dirty = 1;
        }
        return 1;
    } else if (key == '%') {
        u32 partner = 0;
        if (vik_match(t, *n, *p, &partner)) {
            if (op) {
                begin = *p < partner ? *p : partner;
                end = *p > partner ? *p : partner;
                end = end < *n ? text_next(t, end) : end;
                count = 1;
            } else {
                *p = partner;
                return 1;
            }
        } else {
            return 1;
        }
    } else if (key == 'G') {
        end = explicit_count ? 0 : vik_start(t, *n);
        if (explicit_count) {
            while (--count && end < *n) {
                end = vik_end(t, *n, end);
                if (end < *n) {
                    ++end;
                }
            }
        }
        if (!op) {
            *p = end;
            return 1;
        }
    } else if (
        key == 'h' || key == 'j' || key == 'k' || key == 'l' || key == 'w' || key == 'b' || key == 'e'
        || key == 'W' || key == 'B' || key == 'E' || key == '{' || key == '}' || key == '0' || key == '$'
        || key == '^' || (key >= TUI_UP && key <= TUI_END)) {
        end = vik_motion(t, *n, *p, key, count * (op ? v->operator_count : 1));
        if (!op) {
            *p = end;
            return 1;
        }
        if ((key == '$' || key == 'e' || key == 'E') && end < *n) {
            end = text_next(t, end);
        }
        if (end < begin) {
            u32 swap = begin;
            begin = end;
            end = swap;
        }
        if (key == 'j' || key == 'k' || key == TUI_UP || key == TUI_DOWN) {
            lines = 1;
            begin = vik_start(t, begin);
            end = vik_end(t, *n, end);
            if (end < *n) {
                ++end;
            }
        }
    } else {
        v->op = 0;
        return 0;
    }
apply:
    if (op == '>' || op == '<') {
        if (!readonly) {
            remember(t, *n, *p);
            if (!lines) {
                begin = vik_start(t, begin);
                end = vik_end(t, *n, end);
                if (end < *n) {
                    ++end;
                }
            }
            vik_shift(t, n, begin, end, 4, op == '<');
            *p = begin;
            while (*p < *n && (t[*p] == ' ' || t[*p] == '\t')) {
                ++*p;
            }
            *dirty = 1;
        }
        v->op = v->visual = v->reg = 0;
        return 1;
    }
    if (op) {
        if (!readonly || op == 'y') {
            vik_yank(v, t, begin, end, lines);
            if (op != 'y' && end > begin) {
                remember(t, *n, *p);
                for (u32 i = end; i < *n; ++i) {
                    t[begin + i - end] = t[i];
                }
                *n -= end - begin;
                *p = begin;
                *dirty = 1;
            }
            if (op == 'c') {
                *insert = 1;
            }
        }
        v->op = v->visual = v->reg = 0;
        return 1;
    }
    return 0;
}
