#include "ktuilib.h"

#include "tuidoc.c"
static ktui_cell screen[25][80];
#define MODALS 4
static ktui_cell backgrounds[MODALS][25][80];
static int modal_depth;
static unsigned char palette[256];
static int theme_ready;
static ktui_cell themed[25][80];
static unsigned char raw_cells[25][80];
static ktui_cell last_presented[25][80];
static int last_presented_x = -1, last_presented_y = -1;
static unsigned char raw_backgrounds[MODALS][25][80];
static unsigned mouse_buttons;
static const char* toast_message;
static unsigned toast_until;

void tui_toast(const char* message, unsigned ticks) {
    toast_message = message;
    toast_until = ticks ? ticks : 1;
}

void tui_sound(int kind) {
    static const unsigned freq[4] = { 660, 880, 220, 330 };
    static const unsigned dur[4] = { 40, 60, 120, 60 };
    if (kind >= 0 && kind < 4) {
        syscall(KOS_SYS_SOUND_TONE, freq[kind], dur[kind], 0, 0);
    }
}

int tui_shortcut(int key, const char* label) {
    (void)label;
    return key;
}

int tui_hit(int x, int y, int width, int height, const tui_event* e) {
    return e && e->mouse_x >= x && e->mouse_x < x + width && e->mouse_y >= y && e->mouse_y < y + height;
}

int tui_event_read(tui_event* e, int wait) {
    if (!e) {
        return 0;
    }
    e->key = tui_key(wait ? 2 : 0);
    e->wheel = 0;
    kos_mouse mouse = { 0 };
    syscall(KOS_SYS_MOUSE, (u32)&mouse, 0, 0, 0);
    /* Ask the kernel for the real cell geometry: it depends on resolution
     * AND the user-selected cell scale, so recomputing it here drifts. */
    u32 fb[9] = { 0 };
    int cw = 12, ch = 26, ox = 32, oy = 44;
    if (syscall(KOS_SYS_FRAMEBUFFER_INFO, (u32)fb, 0, 0, 0) == 0 && fb[5] && fb[6]) {
        cw = (int)fb[5];
        ch = (int)fb[6];
        ox = (int)fb[7];
        oy = (int)fb[8];
    }
    e->mouse_x = mouse.x < ox ? -1 : (mouse.x - ox) / cw;
    e->mouse_y = mouse.y < oy ? -1 : (mouse.y - oy) / ch;
    e->buttons = mouse.buttons;
    e->pressed = mouse.buttons & ~mouse_buttons;
    e->released = mouse_buttons & ~mouse.buttons;
    mouse_buttons = mouse.buttons;
    e->wheel = mouse.wheel;
    /* Existing list/document widgets already understand TUI_SCROLL_*. */
    if (mouse.wheel && !e->key) {
        e->key = mouse.wheel > 0 ? TUI_SCROLL_UP : TUI_SCROLL_DOWN;
    }
    return e->key || e->pressed || e->released || e->buttons;
}

void tui_status(int y) {
    kos_desktop_info info = { 0 };
    syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0);
    /* Fixed columns keep growing counters from colliding with the next label.
     * Uptime and the wall clock answer the two questions a terminal user asks
     * most often without leaving the application. */
    tui_bar(y, "KintsugiOS | RAM");
    tui_number(17, y, info.free_kib, TUI_HEADER);
    tui_text(24, y, "KiB | Tasks", TUI_HEADER);
    tui_number(36, y, info.processes, TUI_HEADER);
    tui_text(39, y, "| Up", TUI_HEADER);
    tui_number(44, y, info.uptime, TUI_HEADER);
    tui_text(51, y, "s", TUI_HEADER);
    u32 now = syscall(KOS_SYS_RTC, 0, 0, 0, 0);
    u32 hour = (now >> 16) & 255, minute = (now >> 8) & 255;
    char clock[6];
    clock[0] = '0' + (char)((hour / 10) % 10);
    clock[1] = '0' + (char)(hour % 10);
    clock[2] = ':';
    clock[3] = '0' + (char)((minute / 10) % 10);
    clock[4] = '0' + (char)(minute % 10);
    clock[5] = 0;
    tui_text(61, y, clock, TUI_HEADER);
    tui_text(70, y, info.russian ? "RU | ring3" : "EN | ring3", TUI_HEADER);
}

int tui_launch(const char* path, const char* argument) {
    char* argv[] = { (char*)path, (char*)argument, 0 };
    int pid = spawn(path, argument ? 2 : 1, argv);
    if (pid < 0) {
        return pid;
    }
    return wait(pid);
}

void tui_tabs(int y, const char* const* labels, unsigned count, unsigned selected) {
    if (!count || count > 10) {
        return;
    }
    int width = 80 / count;
    for (unsigned i = 0; i < count; ++i) {
        tui_button(i * width, y, width, labels[i], i == selected, 1);
    }
}

void tui_progress(int x, int y, int width, unsigned value, unsigned total, const char* label) {
    tui_gauge(x, y, width, value, total);
    if (label) {
        tui_textn(x, y, label, width, TUI_STATUS);
    }
}

int tui_theme_export(const char* path) {
    static const char hex[] = "0123456789ABCDEF";
    char text[1536];
    for (unsigned i = 0; i < 256; ++i) {
        text[i * 6] = hex[i >> 4];
        text[i * 6 + 1] = hex[i & 15];
        text[i * 6 + 2] = '=';
        text[i * 6 + 3] = hex[palette[i] >> 4];
        text[i * 6 + 4] = hex[palette[i] & 15];
        text[i * 6 + 5] = '\n';
    }
    return syscall(10, (u32)path, (u32)text, sizeof(text), 0) == 0;
}

void tui_theme_get(unsigned char out[256]) {
    for (int i = 0; i < 256; ++i) {
        out[i] = palette[i];
    }
}

void tui_sample(int x, int y, const char* text, unsigned char color) {
    if (y < 0 || y >= 25) {
        return;
    }
    while (*text && x < 80) {
        if (x >= 0) {
            screen[y][x] = (ktui_cell){ *text, color };
            raw_cells[y][x] = 1;
        }
        ++x;
        ++text;
    }
}

static int hex(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

int tui_theme_parse(const char* text, u32 length) {
    unsigned char next[256];
    int popup = 0, desktop = 0;
    unsigned char specified[256] = { 0 };
    for (int i = 0; i < 256; ++i) {
        next[i] = i;
    }
    for (u32 i = 0; i < length;) {
        u32 start = i;
        while (i < length && text[i] != '\n') {
            ++i;
        }
        u32 end = i;
        if (i < length) {
            ++i;
        }
        if (end > start && text[end - 1] == '\r') {
            --end;
        }
        if (end == start || text[start] == '#') {
            continue;
        }
        if (end - start != 5 || text[start + 2] != '=') {
            return 0;
        }
        int a = hex(text[start]), b = hex(text[start + 1]);
        int c = hex(text[start + 3]), d = hex(text[start + 4]);
        if (a < 0 || b < 0 || c < 0 || d < 0) {
            return 0;
        }
        next[a * 16 + b] = c * 16 + d;
        specified[a * 16 + b] = 1;
        if (a * 16 + b == TUI_POPUP) {
            popup = 1;
        }
        if (a * 16 + b == TUI_DESKTOP) {
            desktop = 1;
        }
    }
    if (!popup) {
        next[TUI_POPUP] = next[0x70];
    }
    if (!desktop) {
        next[TUI_DESKTOP] = next[0x17];
    }
    static const unsigned char fallback[] = { 0x07, 0x70, 0x70, 0x08, 0x4f, 0x1e, 0x2f, 0x1e,
                                              0x1f, 0x1f, 0x08, 0x0a, 0x0e, 0x0b, 0x70, 0x70 };
    for (u32 i = 0; i < sizeof(fallback); ++i) {
        if (!specified[TUI_INPUT + i]) {
            next[TUI_INPUT + i] = next[fallback[i]];
        }
    }
    for (int i = 0; i < 256; ++i) {
        palette[i] = next[i];
    }
    theme_ready = 1;
    return 1;
}

int tui_theme_load(const char* path) {
    char text[2048];
    tui_stat stat;
    if (tui_stat_path(path, &stat) || stat.directory || stat.size > sizeof(text)) {
        return 0;
    }
    if (syscall(2, (u32)path, 0, (u32)text, stat.size) != (int)stat.size) {
        return 0;
    }
    return tui_theme_parse(text, stat.size);
}

int tui_theme_choose(void) {
    tui_long_entry entry;
    u32 cursor = 0;
    int count = 0;
    static char names[64][KOS_LONG_NAME_MAX];
    const char* items[64];
    while (count < 64 && tui_readdir_long("/etc/THEMES", &cursor, &entry) > 0) {
        u32 n = tui_len(entry.name);
        if (entry.stat.directory || n < 4 || entry.name[n - 4] != '.' || entry.name[n - 3] != 'T'
            || entry.name[n - 2] != 'H' || entry.name[n - 1] != 'M') {
            continue;
        }
        tui_copy(names[count], entry.name, sizeof(names[count]));
        items[count] = names[count];
        ++count;
    }
    if (!count) {
        tui_message("Themes", "No themes in /etc/THEMES");
        return 0;
    }
    int choice = tui_menu("Choose shared TUI theme", items, count, 0);
    if (choice < 0) {
        return 0;
    }
    char path[256], text[2048];
    tui_stat st;
    tui_path(path, "/etc/THEMES", names[choice]);
    if (tui_stat_path(path, &st) || st.size > sizeof(text)
        || syscall(2, (u32)path, 0, (u32)text, st.size) != (int)st.size) {
        return 0;
    }
    unsigned char old[256];
    for (int i = 0; i < 256; ++i) {
        old[i] = palette[i];
    }
    if (!tui_theme_parse(text, st.size)) {
        tui_message("Themes", "Invalid theme file");
        return 0;
    }
    if (syscall(10, (u32) "/etc/TUI.THM", (u32)text, st.size, 0)) {
        for (int i = 0; i < 256; ++i) {
            palette[i] = old[i];
        }
        tui_message("Themes", "Cannot save active theme");
        return 0;
    }
    return 1;
}

int tui_theme_path(char out[256], const char* name) {
    const char* base = name;
    for (const char* p = name; *p; ++p) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    char file[232];
    u32 n = 0;
    while (base[n] && base[n] != '.' && n + 5 < sizeof(file)) {
        char c = base[n];
        if (c <= 32 || c >= 127 || c == '/' || c == '\\' || c == '*' || c == '?' || c == ':') {
            return 0;
        }
        file[n++] = c;
    }
    if (!n) {
        return 0;
    }
    if (base[n]) {
        const char* ext = base + n;
        if (tui_len(ext) != 4 || ext[0] != '.' || (ext[1] != 't' && ext[1] != 'T')
            || (ext[2] != 'h' && ext[2] != 'H') || (ext[3] != 'm' && ext[3] != 'M')) {
            return 0;
        }
    }
    tui_copy(file + n, ".THM", sizeof(file) - n);
    tui_path(out, "/etc/THEMES", file);
    return 1;
}

int tui_command(const char* prefix, char* buffer, u32 capacity) {
    if (capacity < 2) {
        return 0;
    }
    tui_input input = { buffer, capacity, 0 };
    buffer[0] = 0;
    for (;;) {
        tui_bar(24, prefix);
        tui_input_draw(&input, 2, 24, 76, 1);
        u32 columns = text_columns(buffer, input.cursor);
        tui_present(columns < 76 ? columns + 2 : 78, 24);
        int key = tui_key(1);
        if (key == 27) {
            return 0;
        }
        if (key == '\n') {
            return buffer[0] != 0;
        }
        tui_input_key(&input, key);
    }
}

void tui_window_draw(const tui_window* w) {
    tui_fill(w->x + 1, w->y + 1, w->width, w->height, 0x08);
    tui_box(w->x, w->y, w->width, w->height, w->title, w->focused ? TUI_BORDER : 0x17);
}

void tui_window_text(const tui_window* w, int x, int y, const char* text, unsigned char color) {
    if (y < 0 || y >= w->height - 2) {
        return;
    }
    while (x < 0 && *text) {
        ++x;
        ++text;
    }
    if (x < w->width - 2) {
        tui_textn(w->x + 1 + x, w->y + 1 + y, text, w->width - 2 - x, color);
    }
}

int tui_modal_begin(const char* title, int width, int height) {
    if (modal_depth == MODALS || width < 4 || width > 78 || height < 4 || height > 23) {
        return 0;
    }
    for (int y = 0; y < 25; ++y) {
        for (int x = 0; x < 80; ++x) {
            backgrounds[modal_depth][y][x] = screen[y][x];
            raw_backgrounds[modal_depth][y][x] = raw_cells[y][x];
        }
    }
    ++modal_depth;
    tui_window w = { (80 - width) / 2, (25 - height) / 2, width, height, 1, title };
    tui_fill(w.x + 1, w.y + 1, w.width, w.height, 0x08);
    tui_box(w.x, w.y, w.width, w.height, w.title, TUI_POPUP);
    return 1;
}

void tui_modal_end(void) {
    if (!modal_depth) {
        return;
    }
    --modal_depth;
    for (int y = 0; y < 25; ++y) {
        for (int x = 0; x < 80; ++x) {
            screen[y][x] = backgrounds[modal_depth][y][x];
            raw_cells[y][x] = raw_backgrounds[modal_depth][y][x];
        }
    }
}

int tui_list_key(int key, u32* selected, u32* top, u32 count, u32 visible) {
    if (!visible) {
        return 0;
    }
    if (!count) {
        *selected = *top = 0;
        return 0;
    }
    if (*selected >= count) {
        *selected = count - 1;
    }
    u32 old = *selected;
    if ((key == TUI_UP || key == TUI_SCROLL_UP) && *selected) {
        --*selected;
    } else if ((key == TUI_DOWN || key == TUI_SCROLL_DOWN) && *selected + 1 < count) {
        ++*selected;
    } else if (key == TUI_HOME) {
        *selected = 0;
    } else if (key == TUI_END) {
        *selected = count - 1;
    } else if (key == TUI_PAGE_UP) {
        *selected = *selected > visible ? *selected - visible : 0;
    } else if (key == TUI_PAGE_DOWN) {
        *selected += count - 1 - *selected < visible ? count - 1 - *selected : visible;
    }
    if (*selected < *top) {
        *top = *selected;
    }
    if (*selected >= *top + visible) {
        *top = *selected - visible + 1;
    }
    return old != *selected;
}

void tui_scrollbar(int x, int y, int height, u32 top, u32 visible, u32 total) {
    if (height < 1 || height > 25) {
        return;
    }
    tui_fill(x, y, 1, height, 0x08);
    if (total <= visible) {
        return;
    }
    if (top > total - visible) {
        top = total - visible;
    }
    u32 range = total - visible;
    while (range > 0x07ffffffu) {
        range >>= 1;
        top >>= 1;
    }
    u32 position = top * (height - 1) / range;
    tui_text(x, y + position, "#", 0x70);
}

void tui_choice_row(int x, int y, int width, const char* label, int selected, unsigned char normal) {
    unsigned char base = palette[normal];
    unsigned char color = selected ? palette[0x70] : base;
    /* A theme may make selection identical to the popup or hide its text. */
    if (selected && (color == base || (color & 15) == ((color >> 4) & 7))) {
        color = (base & 0x70) == 0x70 ? 0x0f : 0x70;
    }
    if ((color & 15) == ((color >> 4) & 7)) {
        color = (color & 0x70) | (((color >> 4) & 7) < 4 ? 15 : 0);
    }
    tui_fill(x, y, width, 1, normal);
    tui_textn(x + 2, y, label, width > 2 ? width - 2 : 0, normal);
    tui_text(x, y, selected ? ">" : " ", normal);
    if (y < 0 || y >= 25) {
        return;
    }
    for (int col = x; col < x + width && col < 80; ++col) {
        if (col >= 0) {
            screen[y][col].color = color;
            raw_cells[y][col] = 1;
        }
    }
}

int tui_menu(const char* title, const char* const* items, int count, int initial) {
    int visible = count < 16 ? count : 16;
    if (count < 1 || count > 64 || !tui_modal_begin(title, 64, visible + 4)) {
        return -1;
    }
    u32 selected = initial >= 0 && initial < count ? initial : 0, top = 0;
    int y = (25 - visible - 4) / 2;
    for (;;) {
        tui_list_key(0, &selected, &top, count, visible);
        tui_list_draw(10, y + 1, 61, visible, items, count, selected, top, 1);
        tui_text(11, y + visible + 2, "Arrows/PgDn select | Enter accept | Esc cancel", TUI_POPUP);
        tui_scrollbar(70, y + 1, visible, top, visible, count);
        tui_present(79, 24);
        tui_event event;
        do {
            tui_event_read(&event, 1);
        } while (!event.key && !event.pressed);
        int key = event.key;
        if ((event.pressed & 1) && tui_hit(10, y + 1, 61, visible, &event)) {
            u32 at = top + event.mouse_y - y - 1;
            if (at < (u32)count) {
                selected = at;
                key = '\n';
            }
        }
        if (key == 27 || key == 3) {
            tui_sound(3);
            tui_modal_end();
            return -1;
        }
        if (key == '\n') {
            tui_sound(0);
            tui_modal_end();
            return selected;
        }
        tui_list_key(key, &selected, &top, count, visible);
    }
}

void tui_parent(char path[256]) {
    u32 n = tui_len(path);
    while (n > 1 && path[n - 1] != '/') {
        --n;
    }
    if (n > 1) {
        --n;
    }
    path[n] = 0;
}

void tui_fill(int x, int y, int width, int height, unsigned char color) {
    for (int row = 0; row < height && row < 25; ++row) {
        for (int col = 0; col < width && col < 80; ++col) {
            if (x + col >= 0 && x + col < 80 && y + row >= 0 && y + row < 25) {
                screen[y + row][x + col] = (ktui_cell){ ' ', color };
                raw_cells[y + row][x + col] = 0;
            }
        }
    }
}

void tui_textn(int x, int y, const char* text, u32 width, unsigned char color) {
    for (u32 i = 0; i < width && i < 80 && *text; ++i) {
        unsigned glyph = text_decode(&text);
        if (y >= 0 && y < 25 && x + (int)i >= 0 && x + (int)i < 80) {
            screen[y][x + i] = (ktui_cell){ glyph, color };
            raw_cells[y][x + i] = 0;
        }
    }
}

void tui_box(int x, int y, int width, int height, const char* title, unsigned char color) {
    if (width < 2 || height < 2 || width > 80 || height > 25) {
        return;
    }
    tui_fill(x, y, width, height, color);
    const char* h = "\xC4";
    const char *tl = "\xDA", *tr = "\xBF", *bl = "\xC0", *br = "\xD9";
    const char* v = "\xB3";
    for (int i = 0; i < width; ++i) {
        tui_text(x + i, y, i == 0 ? tl : i == width - 1 ? tr : h, color);
        tui_text(x + i, y + height - 1, i == 0 ? bl : i == width - 1 ? br : h, color);
    }
    for (int i = 1; i < height - 1; ++i) {
        tui_text(x, y + i, v, color);
        tui_text(x + width - 1, y + i, v, color);
    }
    if (width > 4 && title) {
        tui_textn(x + 2, y, title, width - 4, color);
    }
}

void tui_message(const char* title, const char* message) {
    tui_sound(2);
    if (!tui_modal_begin(title, 70, 7)) {
        return;
    }
    tui_textn(7, 11, message, 66, TUI_POPUP);
    tui_button(7, 13, 22, "OK - press any key", 1, 1);
    tui_present(79, 24);
    tui_key(1);
    tui_modal_end();
}

void tui_gauge(int x, int y, int width, u32 used, u32 total) {
    if (width < 1 || width > 80) {
        return;
    }
    if (used > total) {
        used = total;
    }
    while (total > 0x01ffffffu) {
        total >>= 1;
        used >>= 1;
    }
    u32 filled = total ? used * (u32)width / total : 0;
    tui_fill(x, y, width, 1, 0x08);
    tui_fill(x, y, filled, 1, 0x2f);
}

int tui_load_settings(const char* path, void* data, u32 size) {
    tui_stat stat;
    if (size > 4096 || tui_stat_path(path, &stat) || stat.size != size) {
        return 0;
    }
    return syscall(2, (u32)path, 0, (u32)data, size) == (int)size;
}

int tui_save_settings(const char* path, const void* data, u32 size) {
    return syscall(10, (u32)path, (u32)data, size, 0) == 0;
}

u32 tui_len(const char* s) {
    u32 n = 0;
    while (s[n]) {
        ++n;
    }
    return n;
}

void tui_copy(char* out, const char* s, u32 capacity) {
    if (!capacity) {
        return;
    }
    u32 i = 0;
    while (i + 1 < capacity && s[i]) {
        out[i] = s[i];
        ++i;
    }
    out[i] = 0;
}

void tui_clear(unsigned char color) {
    if (color == 0x17) {
        color = TUI_DESKTOP;
    }
    if (!theme_ready) {
        tui_theme_parse("", 0);
        tui_theme_load("/etc/TUI.THM");
    }
    for (u32 y = 0; y < 25; ++y) {
        for (u32 x = 0; x < 80; ++x) {
            screen[y][x] = (ktui_cell){ ' ', color };
            raw_cells[y][x] = 0;
        }
    }
}

void tui_text(int x, int y, const char* s, unsigned char color) {
    if (y < 0 || y >= 25) {
        return;
    }
    while (*s && x < 80) {
        unsigned glyph = text_decode(&s);
        if (x >= 0) {
            screen[y][x] = (ktui_cell){ glyph, color };
            raw_cells[y][x] = 0;
        }
        ++x;
    }
}

void tui_number(int x, int y, u32 n, unsigned char color) {
    char text[11];
    u32 i = 10;
    text[i] = 0;
    do {
        text[--i] = '0' + n % 10;
        n /= 10;
    } while (n);
    tui_text(x, y, text + i, color);
}

void tui_bar(int y, const char* text) {
    if (y < 0 || y >= 25) {
        return;
    }
    for (u32 x = 0; x < 80; ++x) {
        screen[y][x] = (ktui_cell){ ' ', 0x70 };
        raw_cells[y][x] = 0;
    }
    tui_text(1, y, text, 0x70);
}

void tui_present(int x, int y) {
    if (toast_message && toast_until) {
        tui_fill(2, 21, 76, 2, TUI_POPUP);
        tui_box(2, 21, 76, 2, "Notification", TUI_BORDER);
        tui_textn(5, 21, toast_message, 70, TUI_POPUP);
        --toast_until;
        if (!toast_until) {
            toast_message = 0;
        }
    }
    for (int row = 0; row < 25; ++row) {
        for (int col = 0; col < 80; ++col) {
            themed[row][col] = screen[row][col];
            if (!raw_cells[row][col]) {
                themed[row][col].color = palette[screen[row][col].color];
            }
        }
    }
    /* Skip a full 2000-cell upload when neither pixels nor cursor changed. */
    int changed = x != last_presented_x || y != last_presented_y;
    for (int row = 0; row < 25 && !changed; ++row) {
        for (int col = 0; col < 80; ++col) {
            if (themed[row][col].character != last_presented[row][col].character
                || themed[row][col].color != last_presented[row][col].color) {
                changed = 1;
                break;
            }
        }
    }
    if (!changed) {
        return;
    }
    for (int row = 0; row < 25; ++row) {
        for (int col = 0; col < 80; ++col) {
            last_presented[row][col] = themed[row][col];
        }
    }
    last_presented_x = x;
    last_presented_y = y;
    syscall(7, (u32)themed, x, y, 0);
}

int tui_key(int wait) {
    int key = syscall(8, wait, 0, 0, 0);
    if (key == 20) {
        tui_theme_choose();
        tui_present(79, 24);
        return 0;
    }
    return key;
}

int tui_prompt(const char* label, char* buffer, u32 capacity) {
    if (!capacity) {
        return 0;
    }
    tui_input input = { buffer, capacity, 0 };
    buffer[0] = 0;
    if (!tui_modal_begin("Input - Enter accept / Esc cancel", 74, 7)) {
        return 0;
    }
    for (;;) {
        tui_fill(4, 10, 72, 4, TUI_POPUP);
        tui_textn(5, 10, label, 70, TUI_POPUP);
        tui_input_draw(&input, 5, 12, 69, 1);
        tui_present(5 + (input.cursor < 69 ? input.cursor : 68), 12);
        int key = tui_key(1);
        if (key == 27 || key == 3) {
            tui_modal_end();
            return 0;
        }
        if (key == '\n') {
            tui_modal_end();
            return buffer[0] != 0;
        }
        tui_input_key(&input, key);
    }
}

int tui_confirm(const char* label) {
    if (!tui_modal_begin("Confirm", 74, 7)) {
        return 0;
    }
    tui_fill(4, 10, 72, 4, TUI_POPUP);
    tui_textn(5, 10, label, 70, TUI_POPUP);
    tui_text(5, 12, "Y yes / any other key cancels", TUI_POPUP);
    tui_button(51, 12, 10, "Yes [Y]", 0, 1);
    tui_button(62, 12, 12, "Cancel", 1, 1);
    tui_present(79, 24);
    int key = tui_key(1);
    tui_modal_end();
    int yes = key == 'y' || key == 'Y';
    tui_sound(yes ? 1 : 3);
    return yes;
}

void tui_path(char out[256], const char* directory, const char* name) {
    tui_copy(out, directory, 256);
    u32 n = tui_len(out);
    if (n > 1 && n < 255) {
        out[n++] = '/';
    }
    tui_copy(out + n, name, 256 - n);
}

int tui_stat_path(const char* path, tui_stat* stat) {
    return syscall(11, (u32)path, 4, (u32)stat, 0);
}

int tui_readdir(const char* path, u32* cursor, tui_entry* entry) {
    return syscall(3, (u32)path, (u32)cursor, (u32)entry, 0);
}

int tui_readdir_long(const char* path, u32* cursor, tui_long_entry* entry) {
    return syscall(KOS_SYS_READDIR_LONG, (u32)path, (u32)cursor, (u32)entry, 0);
}

int tui_input_key(tui_input* input, int key) {
    if (!input || !input->text || !input->capacity) {
        return 0;
    }
    u32 n = 0;
    while (n + 1 < input->capacity && input->text[n]) {
        ++n;
    }
    input->text[n] = 0;
    if (input->cursor > n) {
        input->cursor = n;
    }
    u32* cursor = &input->cursor;
    char encoded[4];
    u32 add = text_key(key, encoded);
    if (key == TUI_LEFT && *cursor) {
        *cursor = text_prev(input->text, *cursor);
    } else if (key == TUI_RIGHT && *cursor < n) {
        *cursor = text_next(input->text, *cursor);
    } else if (key == TUI_HOME) {
        *cursor = 0;
    } else if (key == TUI_END) {
        *cursor = n;
    } else if ((key == 8 && *cursor) || (key == TUI_DELETE && *cursor < n)) {
        u32 end = key == 8 ? *cursor : text_next(input->text, *cursor);
        if (key == 8) {
            *cursor = text_prev(input->text, *cursor);
        }
        for (u32 i = *cursor; i <= n - (end - *cursor); ++i) {
            input->text[i] = input->text[i + end - *cursor];
        }
        return 1;
    } else if (add && n + add < input->capacity) {
        for (u32 i = n + 1; i > *cursor; --i) {
            input->text[i + add - 1] = input->text[i - 1];
        }
        for (u32 i = 0; i < add; ++i) {
            input->text[(*cursor)++] = encoded[i];
        }
        return 1;
    }
    return 0;
}

void tui_input_draw(tui_input* input, int x, int y, int width, int focused) {
    if (!input || !input->text || width < 1 || width > 80) {
        return;
    }
    u32 n = tui_len(input->text);
    if (input->cursor > n) {
        input->cursor = n;
    }
    u32 start = 0;
    while (text_columns(input->text + start, input->cursor - start) >= (u32)width) {
        start = text_next(input->text, start);
    }
    tui_fill(x, y, width, 1, TUI_INPUT);
    tui_textn(x, y, input->text + start, width, TUI_INPUT);
    if (focused) {
        if (input->cursor < n) {
            tui_textn(
                x + text_columns(input->text + start, input->cursor - start),
                y,
                input->text + input->cursor,
                1,
                TUI_FOCUS);
        } else {
            tui_text(x + text_columns(input->text + start, input->cursor - start), y, " ", TUI_FOCUS);
        }
    }
}

void tui_button(int x, int y, int width, const char* label, int focused, int enabled) {
    if (width < 2 || width > 80) {
        return;
    }
    unsigned char color = !enabled ? TUI_DISABLED : focused ? TUI_FOCUS : TUI_BUTTON;
    tui_fill(x, y, width, 1, color);
    tui_text(x, y, "[", color);
    tui_textn(x + 1, y, label, width - 2, color);
    tui_text(x + width - 1, y, "]", color);
}

void tui_checkbox(int x, int y, const char* label, int checked, int focused) {
    unsigned char color = focused ? TUI_FOCUS : TUI_POPUP;
    tui_text(x, y, checked ? "[x] " : "[ ] ", color);
    tui_textn(x + 4, y, label, 76, color);
}

void tui_radio(int x, int y, const char* label, int checked, int focused) {
    unsigned char color = focused ? TUI_FOCUS : TUI_POPUP;
    tui_text(x, y, checked ? "(*) " : "( ) ", color);
    tui_textn(x + 4, y, label, 76, color);
}

int tui_toggle_key(int key, int* checked) {
    if (key != ' ' || !checked) {
        return 0;
    }
    *checked = !*checked;
    return 1;
}

int tui_focus_key(int key, u32* focus, u32 count) {
    if (!focus || !count) {
        return 0;
    }
    if (*focus >= count) {
        *focus = 0;
    }
    if (key != '\t') {
        return 0;
    }
    *focus = (*focus + 1) % count;
    return 1;
}

void tui_list_draw(
    int x,
    int y,
    int width,
    int height,
    const char* const* items,
    u32 count,
    u32 selected,
    u32 top,
    int focused) {
    if (width < 3 || width > 80 || height < 1 || height > 25) {
        return;
    }
    for (int row = 0; row < height; ++row) {
        u32 i = top + row;
        tui_choice_row(
            x,
            y + row,
            width - 1,
            i < count ? items[i] : "",
            focused && i < count && i == selected,
            TUI_POPUP);
    }
    tui_scrollbar(x + width - 1, y, height, top, height, count);
}
