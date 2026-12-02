/* Editor colour themes and the /etc/VIK.CFG reader.
 *
 * Every slot is a VGA text attribute (background << 4 | foreground), so a
 * theme can be applied per character without touching the TUI palette.
 *
 * Config format (VIK.CFG, ~/.vikrc):
 *     theme = gruvbox
 *     numbers = on
 *     syntax = on
 *     cursorline = on
 *     tabstop = 4
 *     color.keyword = lightcyan
 *     color.comment = 0x08
 */
typedef struct {
    const char* name;
    unsigned char text, comment, string, number, keyword, type, preproc, func, constant;
    unsigned char op, punct, heading, bold, italic, code, link, tag, label;
    unsigned char reg, directive, variable, gutter, status, visual, search, cursorline;
} vik_theme;

#define VIK_A(bg, fg) ((unsigned char)(((bg) << 4) | (fg)))

/* Order matters: the first entry is the default. */
static const vik_theme vik_themes[] = {
    { "kintsugi",        VIK_A(0, 7),  VIK_A(0, 8), VIK_A(0, 10), VIK_A(0, 14), VIK_A(0, 11), VIK_A(0, 9),
     VIK_A(0, 13), VIK_A(0, 15), VIK_A(0, 12), VIK_A(0, 7),  VIK_A(0, 7), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 10), VIK_A(0, 9),  VIK_A(0, 13), VIK_A(0, 14), VIK_A(0, 12), VIK_A(0, 11),
     VIK_A(0, 12), VIK_A(0, 8), VIK_A(7, 0), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "gruvbox",         VIK_A(0, 6),  VIK_A(0, 8), VIK_A(0, 2),  VIK_A(0, 6),  VIK_A(0, 12), VIK_A(0, 14),
     VIK_A(0, 13), VIK_A(0, 10), VIK_A(0, 11), VIK_A(0, 6),  VIK_A(0, 6), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 10), VIK_A(0, 3),  VIK_A(0, 11), VIK_A(0, 9),  VIK_A(0, 13), VIK_A(0, 9),  VIK_A(0, 12),
     VIK_A(0, 12), VIK_A(0, 8), VIK_A(7, 0), VIK_A(4, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "nord",            VIK_A(0, 11), VIK_A(0, 8), VIK_A(0, 10), VIK_A(0, 11), VIK_A(0, 9),  VIK_A(0, 14),
     VIK_A(0, 13), VIK_A(0, 15), VIK_A(0, 12), VIK_A(0, 7),  VIK_A(0, 8), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 10), VIK_A(0, 11), VIK_A(0, 13), VIK_A(0, 14), VIK_A(0, 12), VIK_A(0, 9),
     VIK_A(0, 12), VIK_A(0, 8), VIK_A(7, 0), VIK_A(1, 15), VIK_A(4, 15), VIK_A(0, 8)  },
    { "solarized",       VIK_A(0, 3),  VIK_A(0, 8), VIK_A(0, 2),  VIK_A(0, 6),  VIK_A(0, 11), VIK_A(0, 3),
     VIK_A(0, 5),  VIK_A(0, 10), VIK_A(0, 12), VIK_A(0, 7),  VIK_A(0, 8), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 10), VIK_A(0, 9),  VIK_A(0, 13), VIK_A(0, 14), VIK_A(0, 12), VIK_A(0, 11),
     VIK_A(0, 12), VIK_A(0, 8), VIK_A(7, 0), VIK_A(4, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "paper",           VIK_A(7, 0),  VIK_A(7, 8), VIK_A(7, 2),  VIK_A(7, 4),  VIK_A(7, 1),  VIK_A(7, 5),
     VIK_A(7, 5),  VIK_A(7, 1),  VIK_A(7, 4),  VIK_A(7, 0),  VIK_A(7, 8), VIK_A(7, 0),  VIK_A(7, 0),
     VIK_A(7, 1),  VIK_A(7, 2),  VIK_A(7, 1),  VIK_A(7, 5),  VIK_A(7, 4),  VIK_A(7, 5),  VIK_A(7, 1),
     VIK_A(7, 5),  VIK_A(7, 8), VIK_A(0, 7), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(7, 8)  },
    { "onedark",         VIK_A(0, 15), VIK_A(0, 8), VIK_A(0, 2),  VIK_A(0, 6),  VIK_A(0, 13), VIK_A(0, 11),
     VIK_A(0, 13), VIK_A(0, 9),  VIK_A(0, 14), VIK_A(0, 7),  VIK_A(0, 7), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 10), VIK_A(0, 9),  VIK_A(0, 13), VIK_A(0, 14), VIK_A(0, 12), VIK_A(0, 11),
     VIK_A(0, 12), VIK_A(0, 8), VIK_A(7, 0), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "monokai",         VIK_A(0, 14), VIK_A(0, 8), VIK_A(0, 14), VIK_A(0, 13), VIK_A(0, 12), VIK_A(0, 11),
     VIK_A(0, 12), VIK_A(0, 10), VIK_A(0, 13), VIK_A(0, 12), VIK_A(0, 7), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 10), VIK_A(0, 11), VIK_A(0, 12), VIK_A(0, 14), VIK_A(0, 13), VIK_A(0, 12),
     VIK_A(0, 11), VIK_A(0, 8), VIK_A(7, 0), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "catppuccin",      VIK_A(0, 13), VIK_A(0, 8), VIK_A(0, 10), VIK_A(0, 14), VIK_A(0, 13), VIK_A(0, 11),
     VIK_A(0, 13), VIK_A(0, 9),  VIK_A(0, 12), VIK_A(0, 7),  VIK_A(0, 7), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 10), VIK_A(0, 9),  VIK_A(0, 13), VIK_A(0, 14), VIK_A(0, 12), VIK_A(0, 11),
     VIK_A(0, 12), VIK_A(0, 8), VIK_A(7, 0), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "rosepine",        VIK_A(0, 12), VIK_A(0, 8), VIK_A(0, 10), VIK_A(0, 14), VIK_A(0, 5),  VIK_A(0, 3),
     VIK_A(0, 5),  VIK_A(0, 9),  VIK_A(0, 12), VIK_A(0, 7),  VIK_A(0, 8), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 2),  VIK_A(0, 9),  VIK_A(0, 13), VIK_A(0, 14), VIK_A(0, 4),  VIK_A(0, 3),
     VIK_A(0, 4),  VIK_A(0, 8), VIK_A(7, 0), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "kanagawa",        VIK_A(0, 9),  VIK_A(0, 8), VIK_A(0, 10), VIK_A(0, 6),  VIK_A(0, 13), VIK_A(0, 11),
     VIK_A(0, 13), VIK_A(0, 9),  VIK_A(0, 12), VIK_A(0, 7),  VIK_A(0, 8), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 11), VIK_A(0, 10), VIK_A(0, 9),  VIK_A(0, 12), VIK_A(0, 14), VIK_A(0, 4),  VIK_A(0, 3),
     VIK_A(0, 4),  VIK_A(0, 8), VIK_A(7, 0), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(0, 8)  },
    { "solarized-light", VIK_A(7, 1),  VIK_A(7, 8), VIK_A(7, 2),  VIK_A(7, 6),  VIK_A(7, 5),  VIK_A(7, 1),
     VIK_A(7, 5),  VIK_A(7, 1),  VIK_A(7, 4),  VIK_A(7, 0),  VIK_A(7, 0), VIK_A(7, 0),  VIK_A(7, 0),
     VIK_A(7, 1),  VIK_A(7, 2),  VIK_A(7, 1),  VIK_A(7, 4),  VIK_A(7, 6),  VIK_A(7, 4),  VIK_A(7, 1),
     VIK_A(7, 4),  VIK_A(7, 8), VIK_A(0, 7), VIK_A(1, 15), VIK_A(6, 0),  VIK_A(7, 8)  },
    { "mono",            VIK_A(0, 7),  VIK_A(0, 8), VIK_A(0, 15), VIK_A(0, 7),  VIK_A(0, 15), VIK_A(0, 7),
     VIK_A(0, 8),  VIK_A(0, 15), VIK_A(0, 7),  VIK_A(0, 7),  VIK_A(0, 7), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 15), VIK_A(0, 15), VIK_A(0, 15), VIK_A(0, 15), VIK_A(0, 15), VIK_A(0, 15), VIK_A(0, 15),
     VIK_A(0, 15), VIK_A(0, 8), VIK_A(7, 0), VIK_A(7, 0),  VIK_A(6, 0),  VIK_A(0, 15) }
};

#define VIK_THEME_COUNT ((int)(sizeof(vik_themes) / sizeof(vik_themes[0])))

typedef struct {
    int theme;
    int numbers, syntax, cursorline, wrap, tabstop;
    vik_theme colors;
} vik_settings;

/* Compares exactly n characters of the slice `a` with the literal `b`.
 * Config keys and values are slices of the file, not NUL-terminated. */
static int vik_text_equal(const char* a, const char* b, u32 n) {
    for (u32 i = 0; i < n; ++i) {
        char c = a[i], d = b[i];
        if (!d) {
            return 0;
        }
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
    return 1;
}

/* Full case-insensitive equality of two NUL-terminated names. */ static void vik_settings_default(
    vik_settings* settings) {
    settings->theme = 0;
    settings->numbers = 1;
    settings->syntax = 1;
    settings->cursorline = 0;
    settings->wrap = 1;
    settings->tabstop = 4;
    settings->colors = vik_themes[0];
}

static int vik_theme_name_equal(const char* a, const char* b) {
    for (;;) {
        while (*a == '-' || *a == '_' || *a == ' ') {
            ++a;
        }
        while (*b == '-' || *b == '_' || *b == ' ') {
            ++b;
        }
        if (!*a || !*b) {
            return !*a && !*b;
        }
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
}

static int vik_theme_index(const char* name) {
    for (int i = 0; i < VIK_THEME_COUNT; ++i) {
        if (vik_theme_name_equal(name, vik_themes[i].name)) {
            return i;
        }
    }

    /* Familiar spellings used by other editors. */
    static const struct {
        const char* alias;
        const char* name;
    } aliases[] = {
        { "solarized-dark",        "solarized"       },
        { "solarized-light-theme", "solarized-light" },
        { "catppuccin-mocha",      "catppuccin"      },
        { "catppuccin-macchiato",  "catppuccin"      },
        { "kanagawa-wave",         "kanagawa"        },
        { "gruvbox-dark",          "gruvbox"         },
        { "default",               "kintsugi"        },
    };

    for (u32 i = 0; i < sizeof(aliases) / sizeof(aliases[0]); ++i) {
        if (vik_theme_name_equal(name, aliases[i].alias)) {
            return vik_theme_index(aliases[i].name);
        }
    }
    return -1;
}

static int vik_parse_on(const char* value, u32 length) {
    if (vik_text_equal(value, "on", length) || vik_text_equal(value, "true", length)
        || vik_text_equal(value, "yes", length) || vik_text_equal(value, "1", length)) {
        return 1;
    }
    return 0;
}

static int vik_parse_number(const char* value, u32 length, int fallback) {
    u32 n = 0, i = 0;
    if (length > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
        i = 2;
        while (i < length) {
            char c = value[i];
            int digit = c >= '0' && c <= '9' ? c - '0'
                : c >= 'a' && c <= 'f'       ? c - 'a' + 10
                : c >= 'A' && c <= 'F'       ? c - 'A' + 10
                                             : -1;
            if (digit < 0) {
                return fallback;
            }
            n = n * 16 + (u32)digit;
            ++i;
        }
        return (int)n;
    }
    while (i < length && value[i] >= '0' && value[i] <= '9') {
        n = n * 10 + (u32)(value[i] - '0');
        ++i;
    }
    return i && i == length ? (int)n : fallback;
}

static int vik_color_name(const char* value, u32 length, unsigned char* fg) {
    static const char* const names[] = { "black",    "blue",         "green",      "cyan",
                                         "red",      "magenta",      "brown",      "gray",
                                         "darkgray", "lightblue",    "lightgreen", "lightcyan",
                                         "lightred", "lightmagenta", "yellow",     "white" };
    for (int i = 0; i < 16; ++i) {
        if (vik_text_equal(value, names[i], length)) {
            *fg = (unsigned char)i;
            return 1;
        }
    }
    return 0;
}

/* Slots addressable from the config; `background` changes the whole theme. */
static const struct {
    const char* name;
    u32 offset;
} vik_slots[] = {
    { "text",      __builtin_offsetof(vik_theme, text)      },
    { "comment",   __builtin_offsetof(vik_theme, comment)   },
    { "string",    __builtin_offsetof(vik_theme, string)    },
    { "number",    __builtin_offsetof(vik_theme, number)    },
    { "keyword",   __builtin_offsetof(vik_theme, keyword)   },
    { "type",      __builtin_offsetof(vik_theme, type)      },
    { "preproc",   __builtin_offsetof(vik_theme, preproc)   },
    { "func",      __builtin_offsetof(vik_theme, func)      },
    { "constant",  __builtin_offsetof(vik_theme, constant)  },
    { "operator",  __builtin_offsetof(vik_theme, op)        },
    { "punct",     __builtin_offsetof(vik_theme, punct)     },
    { "heading",   __builtin_offsetof(vik_theme, heading)   },
    { "bold",      __builtin_offsetof(vik_theme, bold)      },
    { "italic",    __builtin_offsetof(vik_theme, italic)    },
    { "code",      __builtin_offsetof(vik_theme, code)      },
    { "link",      __builtin_offsetof(vik_theme, link)      },
    { "tag",       __builtin_offsetof(vik_theme, tag)       },
    { "label",     __builtin_offsetof(vik_theme, label)     },
    { "register",  __builtin_offsetof(vik_theme, reg)       },
    { "directive", __builtin_offsetof(vik_theme, directive) },
    { "variable",  __builtin_offsetof(vik_theme, variable)  },
    { "gutter",    __builtin_offsetof(vik_theme, gutter)    },
    { "status",    __builtin_offsetof(vik_theme, status)    },
    { "visual",    __builtin_offsetof(vik_theme, visual)    },
    { "search",    __builtin_offsetof(vik_theme, search)    }
};

static void vik_apply_slot(vik_theme* theme, const char* name, u32 length, const char* value, u32 size) {
    unsigned char color = 0;
    for (u32 i = 0; i < sizeof(vik_slots) / sizeof(vik_slots[0]); ++i) {
        if (!vik_text_equal(name, vik_slots[i].name, length)) {
            continue;
        }
        int parsed = vik_parse_number(value, size, -1);
        if (size > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X') && parsed >= 0) {
            color = (unsigned char)parsed;
        } else if (vik_color_name(value, size, &color)) {
            color = (unsigned char)((theme->text & 0xf0) | color);
        } else {
            return;
        }
        *(unsigned char*)((char*)theme + vik_slots[i].offset) = color;
        if (vik_text_equal(name, "text", length)) {
            /* Text defines the background for every other slot. */
            unsigned char bg = (unsigned char)(color & 0xf0);
            for (u32 s = 1; s < sizeof(vik_slots) / sizeof(vik_slots[0]); ++s) {
                unsigned char* slot = (unsigned char*)((char*)theme + vik_slots[s].offset);
                *slot = (unsigned char)(bg | (*slot & 0x0f));
            }
        }
        return;
    }
}

static void vik_trim(const char** text, u32* length) {
    while (*length && ((*text)[0] == ' ' || (*text)[0] == '\t')) {
        ++*text;
        --*length;
    }
    while (*length
           && ((*text)[*length - 1] == ' ' || (*text)[*length - 1] == '\t' || (*text)[*length - 1] == '\r')) {
        --*length;
    }
}

static void vik_apply_config(vik_settings* settings, const char* data, u32 size) {
    u32 i = 0;
    while (i < size) {
        u32 start = i;
        while (i < size && data[i] != '\n') {
            ++i;
        }
        const char* line = data + start;
        u32 length = i - start;
        ++i;
        vik_trim(&line, &length);
        if (!length || line[0] == '#' || line[0] == ';') {
            continue;
        }
        u32 split = 0;
        while (split < length && line[split] != '=') {
            ++split;
        }
        if (split == length) {
            continue;
        }
        const char* key = line;
        u32 key_length = split;
        const char* value = line + split + 1;
        u32 value_length = length - split - 1;
        vik_trim(&key, &key_length);
        vik_trim(&value, &value_length);
        if (!key_length || !value_length) {
            continue;
        }
        if (vik_text_equal(key, "theme", key_length) || vik_text_equal(key, "colorscheme", key_length)) {
            char name[24];
            u32 n = value_length < sizeof(name) - 1 ? value_length : sizeof(name) - 1;
            for (u32 c = 0; c < n; ++c) {
                name[c] = value[c];
            }
            name[n] = 0;
            int index = vik_theme_index(name);
            if (index >= 0) {
                settings->theme = index;
                settings->colors = vik_themes[index];
            }
        } else if (vik_text_equal(key, "numbers", key_length) || vik_text_equal(key, "number", key_length)) {
            settings->numbers = vik_parse_on(value, value_length);
        } else if (
            vik_text_equal(key, "syntax", key_length) || vik_text_equal(key, "highlight", key_length)) {
            settings->syntax = vik_parse_on(value, value_length);
        } else if (
            vik_text_equal(key, "cursorline", key_length) || vik_text_equal(key, "cursor", key_length)) {
            settings->cursorline = vik_parse_on(value, value_length);
        } else if (vik_text_equal(key, "wrap", key_length)) {
            settings->wrap = vik_parse_on(value, value_length);
        } else if (vik_text_equal(key, "tabstop", key_length) || vik_text_equal(key, "ts", key_length)) {
            int ts = vik_parse_number(value, value_length, settings->tabstop);
            settings->tabstop = ts < 1 ? 1 : ts > 8 ? 8 : ts;
        } else if (key_length > 6 && vik_text_equal(key, "color.", 6)) {
            vik_apply_slot(&settings->colors, key + 6, key_length - 6, value, value_length);
        }
    }
}

/* Maps a lexer class onto the active theme. */
static unsigned char vik_ink(const vik_settings* settings, int token) {
    const vik_theme* t = &settings->colors;
    if (!settings->syntax) {
        return t->text;
    }
    switch (token) {
        case ST_COMMENT:
            return t->comment;
        case ST_STRING:
            return t->string;
        case ST_NUMBER:
            return t->number;
        case ST_KEYWORD:
            return t->keyword;
        case ST_TYPE:
            return t->type;
        case ST_PREPROC:
            return t->preproc;
        case ST_FUNC:
            return t->func;
        case ST_CONSTANT:
            return t->constant;
        case ST_OP:
            return t->op;
        case ST_PUNCT:
            return t->punct;
        case ST_HEADING:
            return t->heading;
        case ST_BOLD:
            return t->bold;
        case ST_ITALIC:
            return t->italic;
        case ST_CODE:
            return t->code;
        case ST_LINK:
            return t->link;
        case ST_TAG:
            return t->tag;
        case ST_LABEL:
            return t->label;
        case ST_REGISTER:
            return t->reg;
        case ST_DIRECTIVE:
            return t->directive;
        case ST_VARIABLE:
            return t->variable;
        default:
            return t->text;
    }
}
