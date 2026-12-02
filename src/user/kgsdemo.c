#include "kgs.h"

#include "posix.h"
#include "runtime.h"
#include "sysabi.h"
#include "tuiabi.h"

/* KGS — Kintsugi Graphic System.
 *
 * A self-contained desktop built on the raw framebuffer. The visual language
 * is warm lacquer and washi paper rather than KGUI's NeXTSTEP chrome: dark
 * panels, gold seams, paper content surfaces and dropdown menus that live in
 * each window's own header. The compositor keeps one full frame, caches the
 * dock and redraws only damaged rectangles, so dragging and typing stay
 * responsive. */

#define MAX_WINDOWS 8
#define TITLE_H 38
#define MENU_H 27
#define DOCK_H 56
#define DOCK_MARGIN 14
#define DOCK_BOTTOM 12
#define SHADOW 7
#define CURSOR_W 12
#define CURSOR_H 18
#define CURSOR_PAD 2
#define LAUNCH_W 384
#define LAUNCH_H 424
#define SET_W 720
#define SET_H 500
#define SET_PAD 8
#define CTX_W 226
#define CTX_ITEM_H 26
#define CTX_PAD 6
#define CTX_SEP_H 8
#define MAX_DAMAGE 18
#define MAX_MENU_ITEMS 12
#define TUI_ROWS 25
#define TUI_COLS 80
#define TUI_CELL_W 7
#define TUI_CELL_H 12
#define MSG_LEN 96

#define C_INK GFX_RGB(17, 15, 14)
#define C_INK_2 GFX_RGB(25, 22, 20)
#define C_LACQUER GFX_RGB(36, 31, 28)
#define C_LACQUER_2 GFX_RGB(47, 41, 36)
#define C_LACQUER_3 GFX_RGB(61, 53, 46)
#define C_GOLD GFX_RGB(198, 158, 76)
#define C_GOLD_HI GFX_RGB(232, 198, 112)
#define C_GOLD_DIM GFX_RGB(124, 98, 52)
#define C_WASHI GFX_RGB(242, 236, 224)
#define C_WASHI_2 GFX_RGB(230, 221, 205)
#define C_WASHI_3 GFX_RGB(212, 200, 182)
#define C_TEXT GFX_RGB(38, 34, 29)
#define C_MUTED GFX_RGB(116, 106, 94)
#define C_FAINT GFX_RGB(158, 148, 133)
#define C_VERMILION GFX_RGB(188, 72, 48)
#define C_JADE GFX_RGB(72, 126, 102)
#define C_INDIGO GFX_RGB(44, 62, 96)
#define C_WHITE GFX_RGB(255, 255, 255)

typedef enum {
    APP_NOTEPAD,
    APP_EXPLORER,
    APP_TASKMGR,
    APP_CMD,
    APP_TUI,
    APP_CALC,
    APP_ACCOUNTS,
    APP_INFO
} app_kind;

typedef enum {
    ACT_NONE = 0,
    ACT_FILE_NEW,
    ACT_FILE_OPEN,
    ACT_FILE_SAVE,
    ACT_FILE_CLOSE,
    ACT_EDIT_FIND,
    ACT_EDIT_FIND_NEXT,
    ACT_EDIT_CLEAR,
    ACT_EDIT_DELETE,
    ACT_FILE_NEWFILE,
    ACT_FILE_NEWDIR,
    ACT_VIEW_UP,
    ACT_VIEW_REFRESH,
    ACT_VIEW_SORT,
    ACT_VIEW_PROCESSES,
    ACT_VIEW_SERVICES,
    ACT_HELP_ABOUT
} menu_action;

typedef struct {
    const char* label;
    const char* shortcut;
    unsigned char action;
    unsigned char separator;
} menu_item;

typedef struct {
    const char* label;
    const menu_item* items;
    int count;
} menu_spec;

typedef struct {
    int x, y, w, h;
} kgs_rect;

typedef struct {
    int used, minimized, maximized, closing, minimizing;
    int x, y, width, height;
    int restore_x, restore_y, restore_w, restore_h;
    int anim, anim_kind, anim_off;
    int z;
    app_kind app;
    char title[64];
    gfx_surface* surface;
    int surface_dirty;
    int hover_control;

    char text[2048];
    int text_len, text_cursor, modified;
    char status[MSG_LEN];
    char path[96];
    char command[192];
    char output[8192];
    int output_len;
    char cwd[96];
    int cmd_pid, cmd_read_len;

    int explorer_count, explorer_selected;
    kos_dirent_t explorer[32];
    int sort_mode, delete_armed;

    int tm_tab, tm_selected, tm_hover;

    int scroll, text_scroll, out_scroll;

    int find_open, find_len, find_result;
    char find_text[64];

    int calc_accum, calc_value, calc_op, calc_fresh, calc_hover;
    char calc_display[24];

    int history_count, history_pos;
    char history[8][192];

    int acc_selected, admin_mode, admin_ready, admin_len;
    char admin_password[64];
    char admin_message[64];

    int tui_pid, tui_alive;
    ktui_cell tui[TUI_ROWS][TUI_COLS];
} desktop_window;

typedef struct {
    char name[32];
    unsigned uid;
    char home[64];
} desktop_account;

#define WALL_COUNT 6
#define WALL_IMAGES 5

static desktop_window windows[MAX_WINDOWS];
static int z_counter;
static int focus = -1;
static int drag_window = -1, drag_x, drag_y;
static int last_click_frame, last_click_window;
static int start_open, settings_open, settings_tab;
static int start_selected, launcher_hover, launcher_anim;
static int screen_w = 1280, screen_h = 800;
static char clock_text[12] = "--:--";
static kos_process_info processes[16];
static int process_count;
static unsigned frame_no;
static gfx_surface* background;
static gfx_surface* frame;
static gfx_surface* dock_surface;
static int dock_dirty = 1;
static gfx_surface* wall_thumbs[WALL_IMAGES];
#define WALL_CACHE_W 640
#define WALL_CACHE_H 400
static u32 wall_cache_pixels[WALL_IMAGES][WALL_CACHE_W * WALL_CACHE_H];
static unsigned char wall_cache_ready[WALL_IMAGES];
static int wallpaper_mode = 0;
static int background_dirty;
static int theme_mode = 0;
static int running = 1;
static int cursor_x = 640, cursor_y = 400;
static int cursor_shown;
static kgs_rect cursor_saved;
static u32 cursor_backup[(CURSOR_W + CURSOR_PAD * 2) * (CURSOR_H + CURSOR_PAD * 2)];
static int hover_window = -1, hover_control = -1;
static int hover_menu_window = -1, hover_menu_top = -1;
static int dock_hover = -1;
static int hover_icon = -1;
static int hover_settings = -1;
static int menu_window = -1, menu_top = -1, menu_hover = -1;
static kgs_rect menu_panel;
static kgs_rect menu_items[MAX_MENU_ITEMS];
static int menu_item_count;
static int ctx_open, ctx_x, ctx_y, ctx_target, ctx_hover;
static int logout_confirm, logout_hover;
static desktop_account accounts[8];
static int account_count, accounts_loaded;
static u32 accent = C_GOLD;
static u32 accent_hi = C_GOLD_HI;
static u32 accent_dim = C_GOLD_DIM;
static kgs_rect damage[MAX_DAMAGE];
static int damage_count;
static int force_full;

static const char* wall_names[WALL_COUNT] = { "Sumi", "Koyo", "Sakura", "Umi", "Yuyake", "Ink" };
static const char* wall_notes[WALL_COUNT] = { "Gold seams on ink",       "Moon over night hills",
                                              "Blush paper and petals",  "Calm teal horizon",
                                              "Dusk over the mountains", "Solid lacquer" };
static const char* wall_files[WALL_IMAGES] = { "SUMI", "KOYO", "SAKURA", "UMI", "YUYAKE" };

static const char* calc_labels[5][4] = {
    { "C", "+/-", "%", "/" },
    { "7", "8",   "9", "*" },
    { "4", "5",   "6", "-" },
    { "1", "2",   "3", "+" },
    { "0", "00",  ".", "=" }
};

static void save_desktop_settings(void);
static void rebuild_background(void);
static void damage_add(int x, int y, int w, int h);
static void damage_full(void);
static void window_invalidate_all(desktop_window* w);
static void window_invalidate_title(desktop_window* w);
static void window_invalidate_menu(desktop_window* w);
static void window_invalidate_content(desktop_window* w);
static void dock_invalidate(void);
static void open_app(app_kind app);
static void close_window(int index);
static void raise_window(int index);
static void window_begin_close(int index);
static void window_minimize(int index);
static void window_toggle_maximize(int index);
static void poll_tui_window(desktop_window* w);
static void notepad_save(desktop_window* w);
static void notepad_open(desktop_window* w, const char* path);
static void set_window_title(desktop_window* w, const char* suffix);
static void menu_close(void);
static void context_close(void);
static void append_prompt(desktop_window* w, const char* line);
static void draw_desktop_icons(gfx_surface* s, kgs_rect clip);
static int desktop_icon_at(int mx, int my);
static void draw_clock(gfx_surface* s);
static void poll_tui_window(desktop_window* w);

static int win_vx(desktop_window* w) {
    return w->x;
}

static int win_vy(desktop_window* w) {
    return w->y + w->anim_off;
}

static int header_h(desktop_window* w) {
    return TITLE_H
        + (w->app == APP_NOTEPAD || w->app == APP_EXPLORER || w->app == APP_CMD || w->app == APP_TASKMGR
               ? MENU_H
               : 0);
}

static void copy_text(char* out, int capacity, const char* in) {
    int i = 0;
    while (in && in[i] && i + 1 < capacity) {
        out[i] = in[i];
        ++i;
    }
    out[i] = 0;
}

static void append_text(char* out, int* length, int capacity, const char* in) {
    int i = 0;
    while (in && in[i] && *length + 1 < capacity) {
        out[(*length)++] = in[i++];
    }
    out[*length] = 0;
}

static void append_plain(char* out, int* length, int capacity, const char* in) {
    int escape = 0;
    for (int i = 0; in && in[i]; ++i) {
        char c = in[i];
        if (!escape && c == 27 && in[i + 1] == '[') {
            escape = 1;
            ++i;
            continue;
        }
        if (escape) {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
                escape = 0;
            }
            continue;
        }
        if (*length + 1 >= capacity) {
            break;
        }
        out[(*length)++] = c;
    }
    out[*length] = 0;
}

static int clamp_int(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

static kgs_rect rect_make(int x, int y, int w, int h) {
    kgs_rect r = { x, y, w, h };
    return r;
}

static int rect_valid(kgs_rect r) {
    return r.w > 0 && r.h > 0;
}

static int rect_contains(kgs_rect outer, kgs_rect inner) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w
        && inner.y + inner.h <= outer.y + outer.h;
}

static int rect_intersect(kgs_rect a, kgs_rect b, kgs_rect* out) {
    int left = a.x > b.x ? a.x : b.x;
    int top = a.y > b.y ? a.y : b.y;
    int right = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    if (right <= left || bottom <= top) {
        return 0;
    }
    *out = rect_make(left, top, right - left, bottom - top);
    return 1;
}

static kgs_rect rect_union(kgs_rect a, kgs_rect b) {
    int left = a.x < b.x ? a.x : b.x;
    int top = a.y < b.y ? a.y : b.y;
    int right = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
    return rect_make(left, top, right - left, bottom - top);
}

static int rects_touch(kgs_rect a, kgs_rect b) {
    return !(a.x > b.x + b.w + 2 || b.x > a.x + a.w + 2 || a.y > b.y + b.h + 2 || b.y > a.y + a.h + 2);
}

static void damage_add(int x, int y, int w, int h) {
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > screen_w) {
        w = screen_w - x;
    }
    if (y + h > screen_h) {
        h = screen_h - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    kgs_rect r = rect_make(x, y, w, h);
    int merged = 1;
    while (merged) {
        merged = 0;
        for (int i = 0; i < damage_count; ++i) {
            if (rects_touch(r, damage[i])) {
                r = rect_union(r, damage[i]);
                damage[i] = damage[--damage_count];
                merged = 1;
                break;
            }
        }
    }
    if (damage_count >= MAX_DAMAGE) {
        damage[0] = rect_make(0, 0, screen_w, screen_h);
        damage_count = 1;
        return;
    }
    damage[damage_count++] = r;
}

static void damage_full(void) {
    damage[0] = rect_make(0, 0, screen_w, screen_h);
    damage_count = 1;
}

static int read_text_file(const char* path, char* out, int capacity) {
    int fd = open(path, KOS_O_READ);
    if (fd < 0) {
        return -1;
    }
    int total = 0;
    int n;
    while (total + 1 < capacity && (n = read(fd, out + total, capacity - total - 1)) > 0) {
        total += n;
    }
    close(fd);
    out[total] = 0;
    return total;
}

static int write_text_file(const char* path, const char* text, int length) {
    int fd = open(path, KOS_O_WRITE | KOS_O_CREATE | KOS_O_TRUNC);
    if (fd < 0) {
        return -1;
    }
    int result = write_all(fd, text, (u32)length);
    close(fd);
    return result;
}

static const char* base_name(const char* path) {
    const char* name = path;
    for (const char* p = path; *p; ++p) {
        if (*p == '/') {
            name = p + 1;
        }
    }
    return name;
}

static void join_path(char* out, int capacity, const char* directory, const char* name) {
    if (!directory[0] || !strcmp(directory, "/")) {
        snprintf(out, capacity, "/%s", name);
    } else {
        snprintf(out, capacity, "%s/%s", directory, name);
    }
}

static void current_account_name(char* out, int capacity) {
    out[0] = 0;
    syscall(KOS_SYS_GETUSER, (u32)out, (u32)capacity, 0, 0);
    if (!out[0] && getenv("USER")) {
        copy_text(out, capacity, getenv("USER"));
    }
    if (!out[0]) {
        copy_text(out, capacity, "user");
    }
}

static int account_find(const char* name) {
    for (int i = 0; i < account_count; ++i) {
        if (!strcmp(accounts[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static void account_add(const char* name, unsigned uid, const char* home) {
    if (!name || !name[0] || account_count >= 8 || account_find(name) >= 0) {
        return;
    }
    desktop_account* a = &accounts[account_count++];
    copy_text(a->name, sizeof(a->name), name);
    a->uid = uid;
    copy_text(a->home, sizeof(a->home), home && home[0] ? home : "/");
}

static void load_accounts(void) {
    if (accounts_loaded) {
        return;
    }
    accounts_loaded = 1;
    account_count = 0;
    char data[1024];
    int n = read_text_file("/etc/passwd", data, sizeof(data));
    if (n <= 0) {
        n = read_text_file("/ETC/PASSWD", data, sizeof(data));
    }
    if (n > 0) {
        char* line = data;
        while (*line && account_count < 8) {
            char* end = line;
            while (*end && *end != '\n' && *end != '\r') {
                ++end;
            }
            char saved = *end;
            *end = 0;
            if (*line && *line != '#') {
                char* fields[6];
                int count = 0;
                char* p = line;
                while (count < 6) {
                    fields[count++] = p;
                    while (*p && *p != ':') {
                        ++p;
                    }
                    if (!*p) {
                        break;
                    }
                    *p++ = 0;
                }
                if (count >= 2 && fields[0][0]) {
                    unsigned uid = (unsigned)atoi(fields[1]);
                    const char* home = count >= 4 ? fields[3] : "/";
                    account_add(fields[0], uid, home);
                }
            }
            if (!saved) {
                break;
            }
            line = end + 1;
        }
    }
    char current[32];
    current_account_name(current, sizeof(current));
    if (account_count == 0) {
        account_add(current, getuid(), getenv("HOME") ? getenv("HOME") : "/");
        account_add("root", 0, "/root");
        account_add("user", 1000, "/home/user");
    } else if (account_find(current) < 0) {
        account_add(current, getuid(), getenv("HOME") ? getenv("HOME") : "/");
    }
}

static void account_switch(desktop_window* w) {
    if (w->acc_selected < 0 || w->acc_selected >= account_count) {
        return;
    }
    const char* name = accounts[w->acc_selected].name;
    if (getuid() != 0) {
        w->admin_password[w->admin_len] = 0;
        if (syscall(KOS_SYS_ELEVATE, (u32) "root", (u32)w->admin_password, 0, 0)) {
            copy_text(w->admin_message, sizeof(w->admin_message), "Wrong root password");
            w->admin_len = 0;
            w->admin_password[0] = 0;
            window_invalidate_content(w);
            return;
        }
    }
    char* args[2];
    args[0] = (char*)"userchange";
    args[1] = (char*)name;
    int pid = spawn("/bin/USERCHANGE.ELF", 2, args);
    memset(w->admin_password, 0, sizeof(w->admin_password));
    w->admin_len = 0;
    w->admin_mode = 0;
    if (pid < 0) {
        syscall(KOS_SYS_CANCEL_ELEVATE, 0, 0, 0, 0);
        copy_text(w->admin_message, sizeof(w->admin_message), "Cannot start userchange");
    } else {
        snprintf(w->admin_message, sizeof(w->admin_message), "Switching to %s...", name);
    }
    window_invalidate_content(w);
}

static void calc_show(desktop_window* w) {
    snprintf(w->calc_display, sizeof(w->calc_display), "%d", w->calc_value);
}

static void calc_reset(desktop_window* w) {
    w->calc_accum = 0;
    w->calc_value = 0;
    w->calc_op = 0;
    w->calc_fresh = 1;
    copy_text(w->calc_display, sizeof(w->calc_display), "0");
}

static void calc_apply(desktop_window* w) {
    if (!w->calc_op) {
        return;
    }
    int value = w->calc_value;
    if (w->calc_op == '+') {
        w->calc_accum += value;
    } else if (w->calc_op == '-') {
        w->calc_accum -= value;
    } else if (w->calc_op == '*') {
        w->calc_accum *= value;
    } else if (w->calc_op == '/') {
        if (!value) {
            copy_text(w->calc_display, sizeof(w->calc_display), "Error");
            w->calc_value = 0;
            w->calc_accum = 0;
            w->calc_op = 0;
            w->calc_fresh = 1;
            return;
        }
        w->calc_accum /= value;
    } else if (w->calc_op == '%') {
        if (!value) {
            copy_text(w->calc_display, sizeof(w->calc_display), "Error");
            w->calc_value = 0;
            w->calc_accum = 0;
            w->calc_op = 0;
            w->calc_fresh = 1;
            return;
        }
        w->calc_accum %= value;
    }
    w->calc_value = w->calc_accum;
    w->calc_op = 0;
    w->calc_fresh = 1;
    calc_show(w);
}

static void calc_press(desktop_window* w, const char* key) {
    if (!key || !key[0]) {
        return;
    }
    char c = key[0];
    if (key[1] == 0 && c >= '0' && c <= '9') {
        if (w->calc_fresh) {
            w->calc_value = 0;
            w->calc_fresh = 0;
        }
        if (w->calc_value < 100000000) {
            w->calc_value = w->calc_value * 10 + (c - '0');
        }
        calc_show(w);
        return;
    }
    if (!strcmp(key, "00")) {
        if (w->calc_fresh) {
            w->calc_value = 0;
            w->calc_fresh = 0;
        }
        if (w->calc_value < 1000000) {
            w->calc_value *= 100;
        }
        calc_show(w);
    } else if (!strcmp(key, "C")) {
        calc_reset(w);
    } else if (!strcmp(key, "+/-")) {
        w->calc_value = -w->calc_value;
        calc_show(w);
    } else if (!strcmp(key, "%")) {
        w->calc_value %= 100;
        calc_show(w);
    } else if (!strcmp(key, ".")) {
        /* Integer calculator: the decimal point is intentionally inert. */
    } else if (!strcmp(key, "/") || !strcmp(key, "*") || !strcmp(key, "-") || !strcmp(key, "+")) {
        if (w->calc_op && !w->calc_fresh) {
            calc_apply(w);
        } else {
            w->calc_accum = w->calc_value;
        }
        w->calc_op = c;
        w->calc_fresh = 1;
    } else if (!strcmp(key, "=")) {
        calc_apply(w);
    }
}

static void notepad_status(desktop_window* w, const char* message) {
    copy_text(w->status, sizeof(w->status), message);
    window_invalidate_content(w);
}

static void notepad_clamp(desktop_window* w) {
    if (w->text_len < 0) {
        w->text_len = 0;
    }
    if (w->text_cursor < 0) {
        w->text_cursor = 0;
    }
    if (w->text_cursor > w->text_len) {
        w->text_cursor = w->text_len;
    }
    w->text[w->text_len] = 0;
}

static void notepad_cursor_line(desktop_window* w, int* line, int* column) {
    int l = 1, c = 1;
    for (int i = 0; i < w->text_cursor && i < w->text_len; ++i) {
        if (w->text[i] == '\n') {
            ++l;
            c = 1;
        } else if (w->text[i] != '\r') {
            ++c;
        }
    }
    if (line) {
        *line = l;
    }
    if (column) {
        *column = c;
    }
}

static void notepad_insert(desktop_window* w, const char* text, int length) {
    if (!text || length <= 0) {
        return;
    }
    if (w->text_len + length >= (int)sizeof(w->text)) {
        notepad_status(w, "Document is full");
        return;
    }
    notepad_clamp(w);
    memmove(
        w->text + w->text_cursor + length, w->text + w->text_cursor, (u32)(w->text_len - w->text_cursor + 1));
    memcpy(w->text + w->text_cursor, text, (u32)length);
    w->text_len += length;
    w->text_cursor += length;
    w->modified = 1;
    w->text[w->text_len] = 0;
    window_invalidate_content(w);
}

static void notepad_backspace(desktop_window* w) {
    notepad_clamp(w);
    if (!w->text_cursor) {
        return;
    }
    memmove(w->text + w->text_cursor - 1, w->text + w->text_cursor, (u32)(w->text_len - w->text_cursor + 1));
    --w->text_len;
    --w->text_cursor;
    w->modified = 1;
    window_invalidate_content(w);
}

static void notepad_delete(desktop_window* w) {
    notepad_clamp(w);
    if (w->text_cursor >= w->text_len) {
        return;
    }
    memmove(w->text + w->text_cursor, w->text + w->text_cursor + 1, (u32)(w->text_len - w->text_cursor));
    --w->text_len;
    w->modified = 1;
    window_invalidate_content(w);
}

static void notepad_find_next(desktop_window* w) {
    if (!w->find_text[0]) {
        notepad_status(w, "Find: empty query");
        return;
    }
    int length = (int)strlen(w->find_text);
    if (length <= 0 || length > w->text_len) {
        notepad_status(w, "No match");
        return;
    }
    for (int offset = 0; offset < w->text_len; ++offset) {
        int pos = (w->text_cursor + 1 + offset) % w->text_len;
        if (pos + length > w->text_len) {
            continue;
        }
        int match = 1;
        for (int i = 0; i < length; ++i) {
            if (w->text[pos + i] != w->find_text[i]) {
                match = 0;
                break;
            }
        }
        if (match) {
            w->text_cursor = pos;
            w->find_result = 1;
            int line = 1, column = 1;
            notepad_cursor_line(w, &line, &column);
            w->text_scroll = line > 3 ? line - 3 : 0;
            char status[64];
            snprintf(status, sizeof(status), "Found at line %d, column %d", line, column);
            notepad_status(w, status);
            return;
        }
    }
    w->find_result = 0;
    notepad_status(w, "No match");
}

static void notepad_move_vertical(desktop_window* w, int direction) {
    notepad_clamp(w);
    int line_start = 0;
    for (int i = 0; i < w->text_cursor; ++i) {
        if (w->text[i] == '\n') {
            line_start = i + 1;
        }
    }
    int column = w->text_cursor - line_start;
    if (direction < 0) {
        if (!line_start) {
            return;
        }
        int previous = line_start - 1;
        while (previous > 0 && w->text[previous - 1] != '\n') {
            --previous;
        }
        int length = line_start - 1 - previous;
        w->text_cursor = previous + (column < length ? column : length);
    } else {
        int end = line_start;
        while (end < w->text_len && w->text[end] != '\n') {
            ++end;
        }
        if (end >= w->text_len) {
            return;
        }
        int next = end + 1;
        int next_end = next;
        while (next_end < w->text_len && w->text[next_end] != '\n') {
            ++next_end;
        }
        int length = next_end - next;
        w->text_cursor = next + (column < length ? column : length);
    }
    window_invalidate_content(w);
}

static void set_window_title(desktop_window* w, const char* suffix) {
    if (suffix && suffix[0]) {
        snprintf(w->title, sizeof(w->title), "%s - %s", suffix, "Notepad");
    } else {
        copy_text(w->title, sizeof(w->title), "Notepad");
    }
    window_invalidate_title(w);
    dock_invalidate();
}

static void notepad_save(desktop_window* w) {
    if (write_text_file(w->path, w->text, w->text_len) < 0) {
        notepad_status(w, "Cannot save document");
        return;
    }
    w->modified = 0;
    notepad_status(w, "Document saved");
    set_window_title(w, base_name(w->path));
}

static void notepad_open(desktop_window* w, const char* path) {
    char data[2048];
    int n = read_text_file(path, data, sizeof(data));
    if (n < 0) {
        notepad_status(w, "Cannot open document");
        return;
    }
    copy_text(w->text, sizeof(w->text), data);
    w->text_len = (int)strlen(w->text);
    copy_text(w->path, sizeof(w->path), path);
    w->text_cursor = w->text_len;
    w->modified = 0;
    w->find_open = 0;
    notepad_status(w, "Document opened");
    set_window_title(w, base_name(path));
    window_invalidate_content(w);
}

static void refresh_explorer(desktop_window* w) {
    w->explorer_count = 0;
    w->explorer_selected = -1;
    DIR* dir = opendir(w->path[0] ? w->path : "/");
    if (!dir) {
        return;
    }
    kos_dirent_t* entry;
    while ((entry = readdir(dir)) && w->explorer_count < 32) {
        if (entry->d_name[0] == '.') {
            continue;
        }
        w->explorer[w->explorer_count++] = *entry;
    }
    closedir(dir);
    if (w->sort_mode) {
        for (int i = 1; i < w->explorer_count; ++i) {
            kos_dirent_t value = w->explorer[i];
            int j = i - 1;
            while (j >= 0) {
                kos_dirent_t* prev = &w->explorer[j];
                int before = prev->d_type == 4 && value.d_type != 4;
                int after = prev->d_type != 4 && value.d_type == 4;
                int order = strcmp(prev->d_name, value.d_name) > 0;
                if (!(before || (!after && order))) {
                    break;
                }
                w->explorer[j + 1] = *prev;
                --j;
            }
            w->explorer[j + 1] = value;
        }
    }
}

static void explorer_up(desktop_window* w) {
    char path[96];
    copy_text(path, sizeof(path), w->path);
    int n = (int)strlen(path);
    while (n > 1 && path[n - 1] != '/') {
        --n;
    }
    if (n > 1) {
        --n;
    }
    if (n <= 1) {
        copy_text(path, sizeof(path), "/");
    } else {
        path[n] = 0;
    }
    copy_text(w->path, sizeof(w->path), path);
    refresh_explorer(w);
    window_invalidate_content(w);
}

static void explorer_enter(desktop_window* w, int index) {
    if (index < 0 || index >= w->explorer_count) {
        return;
    }
    if (w->explorer[index].d_type != 4) {
        return;
    }
    char path[96];
    join_path(path, sizeof(path), w->path, w->explorer[index].d_name);
    copy_text(w->path, sizeof(w->path), path);
    refresh_explorer(w);
    window_invalidate_content(w);
}

static void explorer_new(desktop_window* w, int directory) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        char name[20];
        if (directory) {
            if (attempt == 0) {
                copy_text(name, sizeof(name), "NEWDIR");
            } else {
                snprintf(name, sizeof(name), "NEWDIR%d", attempt + 1);
            }
        } else {
            if (attempt == 0) {
                copy_text(name, sizeof(name), "NEW.TXT");
            } else {
                snprintf(name, sizeof(name), "NEW%d.TXT", attempt + 1);
            }
        }
        char full[128];
        join_path(full, sizeof(full), w->path, name);
        int result;
        if (directory) {
            result = syscall(11, (u32)full, 0, 0, 0);
        } else {
            int fd = open(full, KOS_O_WRITE | KOS_O_CREATE | KOS_O_EXCL);
            result = fd < 0 ? fd : 0;
            if (fd >= 0) {
                close(fd);
            }
        }
        if (result == 0) {
            refresh_explorer(w);
            window_invalidate_content(w);
            return;
        }
    }
}

static void explorer_delete(desktop_window* w) {
    if (w->explorer_selected < 0 || w->explorer_selected >= w->explorer_count) {
        return;
    }
    kos_dirent_t* entry = &w->explorer[w->explorer_selected];
    char full[160];
    join_path(full, sizeof(full), w->path, entry->d_name);
    int type = entry->d_type == 4 ? 2 : 1;
    if (syscall(11, (u32)full, (u32)type, 0, 0)) {
        copy_text(w->status, sizeof(w->status), "Delete failed");
    } else {
        copy_text(w->status, sizeof(w->status), "Deleted");
    }
    w->delete_armed = 0;
    refresh_explorer(w);
    window_invalidate_content(w);
}

static int service_seen(const char* name) {
    for (int i = 0; i < process_count; ++i) {
        const char* p = processes[i].name;
        int j = 0;
        while (p[j] && name[j]) {
            char a = p[j], b = name[j];
            if (a >= 'a' && a <= 'z') {
                a -= 32;
            }
            if (b >= 'a' && b <= 'z') {
                b -= 32;
            }
            if (a != b) {
                break;
            }
            ++j;
        }
        if (!name[j]) {
            return 1;
        }
    }
    return 0;
}

static const char* service_names[] = { "login", "diskman", "sysmon",   "shell",
                                       "mixer", "kmusa",   "terminal", "workspace" };
static const char* service_paths[] = { "/bin/INIT.ELF",  "/bin/KDISKMAN.ELF", "/bin/KINFO.ELF",
                                       "/bin/SHELL.ELF", "/bin/SOUNDCTL.ELF", "/bin/KMUSA.ELF",
                                       "/bin/KTERM.ELF", "/bin/KIWI.ELF" };
#define SERVICES 8

static void refresh_processes(void) {
    process_count = syscall(16, (u32)processes, 16, 0, 0);
    if (process_count < 0) {
        process_count = 0;
    }
    if (process_count > 16) {
        process_count = 16;
    }
}

static void request_tui_app(const char* name) {
    char clean[32];
    int n = 0;
    for (const char* p = name; *p && n + 1 < (int)sizeof(clean); ++p) {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            break;
        }
        clean[n++] = *p;
    }
    clean[n] = 0;
    if (clean[0]) {
        write_text_file("/tmp/TUI2KGS.REQ", clean, n);
    }
}

static int start_tui_window(desktop_window* w, const char* app) {
    char upper[24];
    int n = 0;
    for (const char* p = app; *p && n + 1 < (int)sizeof(upper); ++p) {
        if (*p == '.' || *p == '/') {
            break;
        }
        char c = *p;
        if (c >= 'a' && c <= 'z') {
            c -= 32;
        }
        upper[n++] = c;
    }
    upper[n] = 0;
    if (!upper[0]) {
        return -1;
    }
    char path[48];
    snprintf(path, sizeof(path), "/bin/%s.ELF", upper);
    char* args[2];
    args[0] = (char*)app;
    args[1] = 0;
    int pid = spawn(path, 1, args);
    if (pid < 0) {
        return pid;
    }
    w->tui_pid = pid;
    w->tui_alive = 1;
    memset(w->tui, 0, sizeof(w->tui));
    syscall(KOS_SYS_TUI_ATTACH, (u32)pid, 0, 0, 0);
    return pid;
}

static void start_cmd(desktop_window* w, const char* line) {
    if (!line[0]) {
        return;
    }
    if (!strcmp(line, "clear")) {
        w->output_len = 0;
        w->output[0] = 0;
        window_invalidate_content(w);
        return;
    }
    if (!strcmp(line, "exit")) {
        window_begin_close((int)(w - windows));
        return;
    }
    if (w->history_count < 8) {
        copy_text(w->history[w->history_count++], sizeof(w->history[0]), line);
    } else {
        for (int i = 1; i < 8; ++i) {
            copy_text(w->history[i - 1], sizeof(w->history[0]), w->history[i]);
        }
        copy_text(w->history[7], sizeof(w->history[0]), line);
    }
    w->history_pos = w->history_count;
    w->cmd_read_len = 0;
    w->out_scroll = 0;
    append_prompt(w, line);
    window_invalidate_content(w);
    if (!strncmp(line, "tui2kgs ", 8)) {
        request_tui_app(line + 8);
        append_text(
            w->output, &w->output_len, sizeof(w->output), "Opening TUI application in a KGS window...\r\n");
        window_invalidate_content(w);
        return;
    }
    char script[640];
    snprintf(
        script,
        sizeof(script),
        "cd \"%s\"\n%s > /tmp/KGS_CMD.OUT\npwd > /tmp/KGS_CWD.TXT\n",
        w->cwd[0] ? w->cwd : "/",
        line);
    if (write_text_file("/tmp/KGS_CMD.SH", script, (int)strlen(script)) < 0) {
        append_text(w->output, &w->output_len, sizeof(w->output), "cannot create command script\r\n");
        window_invalidate_content(w);
        return;
    }
    char* args[2];
    args[0] = "shell";
    args[1] = "/tmp/KGS_CMD.SH";
    int pid = spawn("/bin/SHELL.ELF", 2, args);
    if (pid < 0) {
        append_text(w->output, &w->output_len, sizeof(w->output), "cannot start shell\r\n");
        window_invalidate_content(w);
        return;
    }
    w->cmd_pid = pid;
}

static void append_prompt(desktop_window* w, const char* line) {
    append_text(w->output, &w->output_len, sizeof(w->output), "KGS> ");
    append_text(w->output, &w->output_len, sizeof(w->output), line);
    append_text(w->output, &w->output_len, sizeof(w->output), "\r\n");
}

static void poll_cmd_window(desktop_window* w) {
    if (!w->cmd_pid) {
        return;
    }
    char data[4096];
    int n = read_text_file("/tmp/KGS_CMD.OUT", data, sizeof(data));
    int changed = 0;
    if (n > w->cmd_read_len) {
        append_plain(w->output, &w->output_len, sizeof(w->output), data + w->cmd_read_len);
        w->cmd_read_len = n;
        w->out_scroll = 0;
        changed = 1;
    }
    int status = 0;
    int result = waitpid(w->cmd_pid, &status, WNOHANG);
    if (result == 0) {
        if (changed) {
            window_invalidate_content(w);
        }
        return;
    }
    w->cmd_pid = 0;
    n = read_text_file("/tmp/KGS_CMD.OUT", data, sizeof(data));
    if (n > w->cmd_read_len) {
        append_plain(w->output, &w->output_len, sizeof(w->output), data + w->cmd_read_len);
        w->cmd_read_len = n;
        changed = 1;
    }
    char cwd[96];
    if (read_text_file("/tmp/KGS_CWD.TXT", cwd, sizeof(cwd)) > 0) {
        for (int i = 0; cwd[i]; ++i) {
            if (cwd[i] == '\r' || cwd[i] == '\n') {
                cwd[i] = 0;
                break;
            }
        }
        if (cwd[0] == '/') {
            copy_text(w->cwd, sizeof(w->cwd), cwd);
        }
    }
    if (w->output_len && w->output[w->output_len - 1] != '\n') {
        append_text(w->output, &w->output_len, sizeof(w->output), "\r\n");
        changed = 1;
    }
    if (changed) {
        window_invalidate_content(w);
    }
}

static void load_desktop_settings(void) {
    char text[128];
    if (read_text_file("/etc/KGS.CFG", text, sizeof(text)) <= 0
        && read_text_file("/KGS.CFG", text, sizeof(text)) <= 0) {
        return;
    }
    for (int i = 0; text[i]; ++i) {
        if (!strncmp(text + i, "wallpaper=", 10)) {
            wallpaper_mode = text[i + 10] - '0';
        } else if (!strncmp(text + i, "theme=", 6)) {
            theme_mode = text[i + 6] - '0';
        }
    }
    if (wallpaper_mode < 0 || wallpaper_mode >= WALL_COUNT) {
        wallpaper_mode = 0;
    }
    if (theme_mode < 0 || theme_mode > 2) {
        theme_mode = 0;
    }
}

static void save_desktop_settings(void) {
    char text[64];
    snprintf(text, sizeof(text), "wallpaper=%d\ntheme=%d\n", wallpaper_mode, theme_mode);
    if (write_text_file("/etc/KGS.CFG", text, (int)strlen(text)) < 0) {
        write_text_file("/KGS.CFG", text, (int)strlen(text));
    }
}

static void apply_palette(void) {
    if (theme_mode == 1) {
        accent = GFX_RGB(178, 184, 192);
        accent_hi = GFX_RGB(226, 230, 236);
        accent_dim = GFX_RGB(102, 108, 116);
    } else if (theme_mode == 2) {
        accent = GFX_RGB(196, 84, 58);
        accent_hi = GFX_RGB(236, 142, 112);
        accent_dim = GFX_RGB(128, 52, 36);
    } else {
        accent = C_GOLD;
        accent_hi = C_GOLD_HI;
        accent_dim = C_GOLD_DIM;
    }
}

static void small_text_clipped(
    gfx_surface* s, int x, int y, int max_width, const char* text, u32 foreground, u32 background) {
    if (!s || !text || max_width < 6) {
        return;
    }
    int limit = max_width / 6;
    char line[96];
    int n = 0;
    while (text[n] && n < limit && n + 1 < (int)sizeof(line)) {
        line[n] = text[n];
        ++n;
    }
    line[n] = 0;
    gfx_text_small(s, x, y, line, foreground, background);
}

static kgs_rect dock_rect(void) {
    return rect_make(DOCK_MARGIN, screen_h - DOCK_H - DOCK_BOTTOM, screen_w - DOCK_MARGIN * 2, DOCK_H);
}

static void dock_invalidate(void) {
    dock_dirty = 1;
    kgs_rect d = dock_rect();
    damage_add(d.x - SHADOW, d.y - SHADOW, d.w + SHADOW * 2, d.h + SHADOW * 2);
}

static void window_invalidate_all(desktop_window* w) {
    if (!w || !w->used) {
        return;
    }
    w->surface_dirty = 1;
    damage_add(win_vx(w) - SHADOW, win_vy(w) - SHADOW, w->width + SHADOW * 2, w->height + SHADOW * 2);
}

static void window_invalidate_title(desktop_window* w) {
    if (!w || !w->used) {
        return;
    }
    w->surface_dirty = 1;
    damage_add(win_vx(w), win_vy(w), w->width, TITLE_H + 1);
}

static void window_invalidate_menu(desktop_window* w) {
    if (!w || !w->used) {
        return;
    }
    w->surface_dirty = 1;
    if (w->app == APP_NOTEPAD || w->app == APP_EXPLORER || w->app == APP_CMD || w->app == APP_TASKMGR) {
        damage_add(win_vx(w), win_vy(w) + TITLE_H, w->width, MENU_H);
    }
}

static void window_invalidate_content(desktop_window* w) {
    if (!w || !w->used) {
        return;
    }
    w->surface_dirty = 1;
    int h = w->height - header_h(w) - 1;
    if (h > 0) {
        damage_add(win_vx(w) + 1, win_vy(w) + header_h(w), w->width - 2, h);
    }
}

static const menu_item notepad_file[] = {
    { "New",         "Ctrl+N", ACT_FILE_NEW,   0 },
    { "Open README", "Ctrl+O", ACT_FILE_OPEN,  0 },
    { "Save",        "Ctrl+S", ACT_FILE_SAVE,  0 },
    { 0,             0,        ACT_NONE,       1 },
    { "Close",       "Ctrl+W", ACT_FILE_CLOSE, 0 }
};
static const menu_item notepad_edit[] = {
    { "Find...",   "Ctrl+F", ACT_EDIT_FIND,      0 },
    { "Find next", "Enter",  ACT_EDIT_FIND_NEXT, 0 }
};
static const menu_item notepad_help[] = {
    { "About Notepad", 0, ACT_HELP_ABOUT, 0 }
};
static const menu_spec notepad_menus[] = {
    { "File", notepad_file, 5 },
    { "Edit", notepad_edit, 2 },
    { "Help", notepad_help, 1 }
};

static const menu_item explorer_file[] = {
    { "New file",   0,        ACT_FILE_NEWFILE, 0 },
    { "New folder", 0,        ACT_FILE_NEWDIR,  0 },
    { "Delete",     "Del",    ACT_EDIT_DELETE,  0 },
    { 0,            0,        ACT_NONE,         1 },
    { "Close",      "Ctrl+W", ACT_FILE_CLOSE,   0 }
};
static const menu_item explorer_view[] = {
    { "Up",           0,   ACT_VIEW_UP,      0 },
    { "Refresh",      0,   ACT_VIEW_REFRESH, 0 },
    { 0,              0,   ACT_NONE,         1 },
    { "Sort by name", "S", ACT_VIEW_SORT,    0 }
};
static const menu_item explorer_help[] = {
    { "About Explorer", 0, ACT_HELP_ABOUT, 0 }
};
static const menu_spec explorer_menus[] = {
    { "File", explorer_file, 5 },
    { "View", explorer_view, 4 },
    { "Help", explorer_help, 1 }
};

static const menu_item cmd_file[] = {
    { "Close", "Ctrl+W", ACT_FILE_CLOSE, 0 }
};
static const menu_item cmd_edit[] = {
    { "Clear screen", "Ctrl+L", ACT_EDIT_CLEAR, 0 }
};
static const menu_item cmd_help[] = {
    { "About Command Prompt", 0, ACT_HELP_ABOUT, 0 }
};
static const menu_spec cmd_menus[] = {
    { "File", cmd_file, 1 },
    { "Edit", cmd_edit, 1 },
    { "Help", cmd_help, 1 }
};

static const menu_item tm_file[] = {
    { "Close", "Ctrl+W", ACT_FILE_CLOSE, 0 }
};
static const menu_item tm_view[] = {
    { "Processes", 0, ACT_VIEW_PROCESSES, 0 },
    { "Services",  0, ACT_VIEW_SERVICES,  0 }
};
static const menu_item tm_help[] = {
    { "About Task Manager", 0, ACT_HELP_ABOUT, 0 }
};
static const menu_spec tm_menus[] = {
    { "File", tm_file, 1 },
    { "View", tm_view, 2 },
    { "Help", tm_help, 1 }
};

static const menu_spec* menus_for_app(app_kind app, int* count) {
    if (app == APP_NOTEPAD) {
        *count = 3;
        return notepad_menus;
    }
    if (app == APP_EXPLORER) {
        *count = 3;
        return explorer_menus;
    }
    if (app == APP_CMD) {
        *count = 3;
        return cmd_menus;
    }
    if (app == APP_TASKMGR) {
        *count = 3;
        return tm_menus;
    }
    *count = 0;
    return 0;
}

static int menu_item_checked(desktop_window* w, int action) {
    if (action == ACT_VIEW_SORT) {
        return w->app == APP_EXPLORER && w->sort_mode;
    }
    if (action == ACT_VIEW_PROCESSES) {
        return w->app == APP_TASKMGR && w->tm_tab == 0;
    }
    if (action == ACT_VIEW_SERVICES) {
        return w->app == APP_TASKMGR && w->tm_tab == 1;
    }
    return 0;
}

static int menu_label_x(desktop_window* w, int top) {
    int count = 0;
    const menu_spec* specs = menus_for_app(w->app, &count);
    int x = 12;
    for (int i = 0; i < top && i < count; ++i) {
        x += gfx_text_small_width(specs[i].label) + 18;
    }
    return x;
}

static int menu_top_at(desktop_window* w, int lx, int ly, int* top) {
    int count = 0;
    const menu_spec* specs = menus_for_app(w->app, &count);
    if (!specs || ly < TITLE_H || ly >= TITLE_H + MENU_H) {
        return 0;
    }
    int x = 12;
    for (int i = 0; i < count; ++i) {
        int width = gfx_text_small_width(specs[i].label) + 18;
        if (lx >= x && lx < x + width) {
            *top = i;
            return 1;
        }
        x += width;
    }
    return 0;
}

static void menu_compute_geometry(desktop_window* w) {
    int count = 0;
    const menu_spec* specs = menus_for_app(w->app, &count);
    menu_item_count = 0;
    menu_panel = rect_make(0, 0, 0, 0);
    if (!specs || menu_top < 0 || menu_top >= count) {
        return;
    }
    const menu_spec* menu = &specs[menu_top];
    int width = 176;
    for (int i = 0; i < menu->count; ++i) {
        const menu_item* item = &menu->items[i];
        if (item->separator) {
            continue;
        }
        int need = gfx_text_small_width(item->label) + 42;
        if (item->shortcut) {
            need += gfx_text_small_width(item->shortcut) + 26;
        }
        if (need > width) {
            width = need;
        }
    }
    if (width > 320) {
        width = 320;
    }
    int height = CTX_PAD * 2;
    for (int i = 0; i < menu->count; ++i) {
        height += menu->items[i].separator ? CTX_SEP_H : 26;
    }
    int x = win_vx(w) + menu_label_x(w, menu_top);
    int y = win_vy(w) + header_h(w);
    if (x + width > screen_w - 6) {
        x = screen_w - width - 6;
    }
    if (x < 6) {
        x = 6;
    }
    if (y + height > screen_h - 6) {
        y = screen_h - height - 6;
    }
    if (y < 6) {
        y = 6;
    }
    menu_panel = rect_make(x, y, width, height);
    int iy = y + CTX_PAD;
    for (int i = 0; i < menu->count && menu_item_count < MAX_MENU_ITEMS; ++i) {
        int ih = menu->items[i].separator ? CTX_SEP_H : 26;
        menu_items[menu_item_count++] = rect_make(x + 4, iy, width - 8, ih);
        iy += ih;
    }
}

static void menu_close(void) {
    int old = menu_window;
    kgs_rect old_panel = menu_panel;
    menu_window = -1;
    menu_top = -1;
    menu_hover = -1;
    menu_panel = rect_make(0, 0, 0, 0);
    if (old >= 0 && old < MAX_WINDOWS && windows[old].used) {
        window_invalidate_menu(&windows[old]);
    }
    if (rect_valid(old_panel)) {
        damage_add(
            old_panel.x - SHADOW, old_panel.y - SHADOW, old_panel.w + SHADOW * 2, old_panel.h + SHADOW * 2);
    }
}

static void menu_open_at(int window_index, int top) {
    if (window_index < 0 || window_index >= MAX_WINDOWS || !windows[window_index].used) {
        return;
    }
    if (menu_window == window_index && menu_top == top) {
        menu_close();
        return;
    }
    int old = menu_window;
    menu_window = window_index;
    menu_top = top;
    menu_hover = -1;
    if (old >= 0 && old != window_index && windows[old].used) {
        window_invalidate_menu(&windows[old]);
    }
    window_invalidate_menu(&windows[window_index]);
    menu_compute_geometry(&windows[window_index]);
    if (rect_valid(menu_panel)) {
        damage_add(
            menu_panel.x - SHADOW,
            menu_panel.y - SHADOW,
            menu_panel.w + SHADOW * 2,
            menu_panel.h + SHADOW * 2);
    }
}

static void draw_glyph(gfx_surface* s, int kind, int x, int y, u32 color) {
    if (kind == 0) {
        gfx_round_rect(s, x + 4, y + 2, 12, 16, 2, color);
        gfx_fill(s, x + 10, y + 2, 4, 4, C_LACQUER);
        gfx_hline(s, x + 7, y + 8, 7, C_LACQUER);
        gfx_hline(s, x + 7, y + 11, 7, C_LACQUER);
        gfx_hline(s, x + 7, y + 14, 5, C_LACQUER);
    } else if (kind == 1) {
        gfx_round_rect(s, x + 2, y + 6, 16, 11, 2, color);
        gfx_fill(s, x + 2, y + 4, 8, 4, color);
        gfx_hline(s, x + 4, y + 9, 12, C_LACQUER);
    } else if (kind == 2) {
        gfx_fill(s, x + 3, y + 12, 3, 6, color);
        gfx_fill(s, x + 9, y + 7, 3, 11, color);
        gfx_fill(s, x + 15, y + 3, 3, 15, color);
    } else if (kind == 3) {
        gfx_round_rect(s, x + 2, y + 3, 16, 13, 2, color);
        gfx_fill(s, x + 4, y + 5, 12, 9, C_LACQUER);
        gfx_text_small(s, x + 5, y + 6, ">_", color, C_LACQUER);
    } else if (kind == 4) {
        gfx_round_rect(s, x + 3, y + 3, 14, 14, 3, color);
        gfx_text_small(s, x + 8, y + 6, "T", C_LACQUER, color);
    } else if (kind == 5) {
        gfx_round_rect(s, x + 3, y + 2, 14, 16, 2, color);
        gfx_fill(s, x + 5, y + 5, 10, 3, C_LACQUER);
        for (int r = 0; r < 2; ++r) {
            for (int c = 0; c < 3; ++c) {
                gfx_fill(s, x + 5 + c * 4, y + 10 + r * 4, 3, 2, C_LACQUER);
            }
        }
    } else if (kind == 6) {
        gfx_disc(s, x + 10, y + 7, 4, color);
        gfx_round_rect(s, x + 3, y + 12, 14, 6, 3, color);
    } else if (kind == 7) {
        gfx_ring(s, x + 10, y + 10, 8, 2, color);
        gfx_fill(s, x + 9, y + 5, 2, 2, color);
        gfx_fill(s, x + 9, y + 9, 2, 6, color);
    } else if (kind == 8) {
        gfx_hline(s, x + 3, y + 5, 14, color);
        gfx_hline(s, x + 3, y + 10, 14, color);
        gfx_hline(s, x + 3, y + 15, 14, color);
        gfx_disc(s, x + 7, y + 5, 2, C_LACQUER);
        gfx_disc(s, x + 13, y + 10, 2, C_LACQUER);
        gfx_disc(s, x + 8, y + 15, 2, C_LACQUER);
    } else {
        gfx_round_rect(s, x + 2, y + 3, 16, 11, 2, color);
        gfx_fill(s, x + 4, y + 5, 12, 7, C_LACQUER);
        gfx_fill(s, x + 8, y + 14, 4, 3, color);
        gfx_fill(s, x + 5, y + 17, 10, 2, color);
    }
}

static int app_glyph_kind(app_kind app) {
    switch (app) {
        case APP_NOTEPAD:
            return 0;
        case APP_EXPLORER:
            return 1;
        case APP_TASKMGR:
            return 2;
        case APP_CMD:
            return 3;
        case APP_TUI:
            return 4;
        case APP_CALC:
            return 5;
        case APP_ACCOUNTS:
            return 6;
        case APP_INFO:
            return 7;
    }
    return 7;
}

static kgs_rect window_control_rect(desktop_window* w, int control) {
    int x = w->width - 32 - (2 - control) * 26;
    return rect_make(win_vx(w) + x, win_vy(w) + 8, 22, 22);
}

static void draw_control(gfx_surface* s, int x, int y, int kind, int hot) {
    u32 fill = hot ? (kind == 2 ? C_VERMILION : C_LACQUER_3) : C_LACQUER_2;
    u32 glyph = hot ? C_WASHI : (kind == 2 ? GFX_RGB(214, 156, 138) : C_WASHI);
    gfx_round_rect(s, x, y, 22, 22, 5, fill);
    gfx_round_frame(s, x, y, 22, 22, 5, hot ? accent : C_LACQUER_3);
    if (kind == 0) {
        gfx_fill(s, x + 7, y + 15, 8, 2, glyph);
    } else if (kind == 1) {
        gfx_round_frame(s, x + 7, y + 7, 8, 8, 1, glyph);
    } else {
        for (int i = 0; i < 7; ++i) {
            gfx_fill(s, x + 7 + i, y + 7 + i, 2, 2, glyph);
            gfx_fill(s, x + 13 - i, y + 7 + i, 2, 2, glyph);
        }
    }
}

static void window_alloc_surface(desktop_window* w) {
    if (w->surface && w->surface->width == w->width && w->surface->height == w->height) {
        return;
    }
    if (w->surface) {
        gfx_surface_destroy(w->surface);
        w->surface = 0;
    }
    w->surface = gfx_surface_create(w->width, w->height);
    w->surface_dirty = 1;
}

static void draw_window_chrome(desktop_window* w, gfx_surface* s) {
    int index = (int)(w - windows);
    int active = index == focus && !w->closing && !w->minimizing;
    gfx_fill(s, 0, 0, w->width, w->height, C_LACQUER);
    gfx_round_rect(s, 0, 0, w->width, w->height, 10, active ? accent_dim : C_LACQUER_3);
    gfx_round_rect(s, 1, 1, w->width - 2, w->height - 2, 9, C_LACQUER);
    gfx_round_top_gradient(s, 1, 1, w->width - 2, TITLE_H, 9, active ? C_LACQUER_3 : C_LACQUER_2, C_LACQUER);
    gfx_hline(s, 1, TITLE_H - 1, w->width - 2, active ? accent : accent_dim);
    gfx_round_rect(s, 10, 8, 22, 22, 5, C_INK_2);
    gfx_round_frame(s, 10, 8, 22, 22, 5, active ? accent_dim : C_LACQUER_3);
    draw_glyph(s, app_glyph_kind(w->app), 11, 9, active ? accent_hi : accent_dim);
    int title_w = w->width - 42 - 92;
    if (title_w > 0) {
        gfx_text_clipped(s, 42, 11, title_w, w->title, active ? C_WASHI : C_FAINT, 0);
    }
    for (int c = 0; c < 3; ++c) {
        int hot = hover_window == index && hover_control == c;
        kgs_rect r = window_control_rect(w, c);
        draw_control(s, r.x - win_vx(w), r.y - win_vy(w), c, hot);
    }
    if (w->app == APP_NOTEPAD || w->app == APP_EXPLORER || w->app == APP_CMD || w->app == APP_TASKMGR) {
        gfx_fill(s, 1, TITLE_H, w->width - 2, MENU_H - 1, C_LACQUER_2);
        gfx_hline(s, 1, TITLE_H + MENU_H - 1, w->width - 2, accent_dim);
        int count = 0;
        const menu_spec* specs = menus_for_app(w->app, &count);
        int x = 12;
        for (int i = 0; i < count; ++i) {
            int width = gfx_text_small_width(specs[i].label) + 18;
            int open = menu_window == index && menu_top == i;
            int hover = hover_menu_window == index && hover_menu_top == i;
            if (open) {
                gfx_round_rect(s, x + 1, TITLE_H + 3, width - 2, MENU_H - 7, 4, C_LACQUER_3);
                gfx_fill(s, x + 4, TITLE_H + MENU_H - 2, width - 8, 2, accent);
            } else if (hover) {
                gfx_round_rect(s, x + 1, TITLE_H + 3, width - 2, MENU_H - 7, 4, C_LACQUER_3);
            }
            gfx_text_small(
                s,
                x + 9,
                TITLE_H + 10,
                specs[i].label,
                open || hover ? accent_hi : C_WASHI,
                open ? C_LACQUER_3 : 0);
            x += width;
        }
    }
}

static kgs_rect content_rect(desktop_window* w) {
    int y = header_h(w);
    return rect_make(1, y, w->width - 2, w->height - y - 1);
}

static void draw_close_x(gfx_surface* s, int x, int y, u32 color) {
    for (int i = 0; i < 6; ++i) {
        gfx_fill(s, x + i, y + i, 1, 1, color);
        gfx_fill(s, x + 5 - i, y + i, 1, 1, color);
    }
}

static void draw_scrollbar_v(gfx_surface* s, int x, int y, int height, int total, int visible, int start) {
    if (total <= visible || height < 12) {
        return;
    }
    gfx_round_rect(s, x, y, 4, height, 2, C_WASHI_3);
    int thumb = height * visible / total;
    if (thumb < 14) {
        thumb = 14;
    }
    int max_start = total - visible;
    int offset = max_start > 0 ? (height - thumb) * start / max_start : 0;
    gfx_round_rect(s, x, y + offset, 4, thumb, 2, C_FAINT);
}

static int notepad_find_height(desktop_window* w) {
    return w->find_open ? 32 : 0;
}

static void draw_notepad(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_WASHI);
    int find_h = notepad_find_height(w);
    int status_h = 27;
    if (w->find_open) {
        gfx_fill(s, ox, oy, cw, find_h, C_WASHI_2);
        gfx_hline(s, ox, oy + find_h - 1, cw, C_WASHI_3);
        gfx_text_small(s, ox + 14, oy + 12, "Find", C_MUTED, 0);
        int fx = ox + 52;
        int fw = cw - 52 - 48;
        gfx_round_rect(s, fx, oy + 5, fw, 22, 5, C_WASHI);
        gfx_round_frame(s, fx, oy + 5, fw, 22, 5, C_WASHI_3);
        if (w->find_len) {
            small_text_clipped(s, fx + 7, oy + 12, fw - 14, w->find_text, C_TEXT, 0);
        } else {
            gfx_text_small(s, fx + 7, oy + 12, "type and press Enter", C_FAINT, 0);
        }
        draw_close_x(s, ox + cw - 30, oy + 12, C_MUTED);
    }
    int tx = ox + 48, ty = oy + find_h + 12;
    int cols = (cw - 48 - 16) / 6;
    if (cols < 8) {
        cols = 8;
    }
    int rows = (ch - find_h - 12 - status_h - 8) / 12;
    if (rows < 2) {
        rows = 2;
    }
    gfx_vline(s, ox + 40, oy + find_h + 6, ch - find_h - status_h - 10, C_WASHI_3);
    int caret_line = 1, caret_col = 1;
    notepad_cursor_line(w, &caret_line, &caret_col);
    int caret_index = caret_line - 1 - w->text_scroll;
    int shift = 0;
    if (caret_index >= 0 && caret_index < rows && caret_col - 1 >= cols) {
        shift = caret_col - 1 - cols + 2;
    }
    int line = 0, start = 0;
    for (int i = 0; i <= w->text_len; ++i) {
        if (i == w->text_len || w->text[i] == '\n') {
            int index = line - w->text_scroll;
            if (index >= 0 && index < rows) {
                int y = ty + index * 12;
                char number[8];
                snprintf(number, sizeof(number), "%d", line + 1);
                gfx_text_small(s, ox + 23 - (int)strlen(number) * 6, y, number, C_FAINT, 0);
                int length = i - start;
                while (length > 0 && w->text[start + length - 1] == '\r') {
                    --length;
                }
                int from = shift;
                if (from > length) {
                    from = length;
                }
                if (length - from > 0) {
                    char temp[256];
                    int n = length - from;
                    if (n > (int)sizeof(temp) - 1) {
                        n = (int)sizeof(temp) - 1;
                    }
                    memcpy(temp, w->text + start + from, (u32)n);
                    temp[n] = 0;
                    gfx_text_clipped(s, tx, y, cols * 6, temp, C_TEXT, 0);
                }
                if (index == caret_index) {
                    int column = caret_col - 1 - from;
                    if (column >= 0 && column <= cols) {
                        int active = focus == (int)(w - windows);
                        int show = active && ((frame_no / 25) & 1) == 0;
                        if (show || !active) {
                            gfx_fill(s, tx + column * 6, y - 1, 1, 11, active ? accent : C_FAINT);
                        }
                    }
                }
            }
            start = i + 1;
            ++line;
        }
    }
    int sy = oy + ch - status_h;
    gfx_fill(s, ox, sy, cw, status_h, C_WASHI_2);
    gfx_hline(s, ox, sy, cw, C_WASHI_3);
    gfx_text_small(s, ox + 12, sy + 10, w->modified ? "*" : " ", C_GOLD_DIM, 0);
    small_text_clipped(s, ox + 24, sy + 10, cw - 170, w->path, C_MUTED, 0);
    char position[48];
    snprintf(position, sizeof(position), "Ln %d, Col %d", caret_line, caret_col);
    gfx_text_small(s, ox + cw - 12 - gfx_text_small_width(position), sy + 10, position, C_MUTED, 0);
}

static void notepad_text_layout(desktop_window* w, int* x, int* y, int* cols, int* rows) {
    int ox = 1, oy = header_h(w);
    int find_h = notepad_find_height(w);
    int status_h = 27;
    *x = ox + 48;
    *y = oy + find_h + 12;
    *cols = (w->width - 2 - 48 - 16) / 6;
    if (*cols < 8) {
        *cols = 8;
    }
    *rows = (w->height - oy - 1 - find_h - 12 - status_h - 8) / 12;
    if (*rows < 2) {
        *rows = 2;
    }
}

static int notepad_line_bounds(desktop_window* w, int line, int* start, int* length) {
    int current = 0, from = 0;
    for (int i = 0; i <= w->text_len; ++i) {
        if (i == w->text_len || w->text[i] == '\n') {
            if (current == line) {
                *start = from;
                int n = i - from;
                while (n > 0 && w->text[from + n - 1] == '\r') {
                    --n;
                }
                *length = n;
                return 1;
            }
            from = i + 1;
            ++current;
        }
    }
    return 0;
}

static int notepad_index_at(desktop_window* w, int lx, int ly) {
    int x = 0, y = 0, cols = 0, rows = 0;
    notepad_text_layout(w, &x, &y, &cols, &rows);
    if (ly < y) {
        return w->text_cursor;
    }
    int row = (ly - y) / 12;
    if (row < 0) {
        row = 0;
    }
    if (row >= rows) {
        row = rows - 1;
    }
    int line = w->text_scroll + row;
    int start = 0, length = 0;
    if (!notepad_line_bounds(w, line, &start, &length)) {
        return w->text_len;
    }
    int column = (lx - x) / 6;
    if (column < 0) {
        column = 0;
    }
    if (column > length) {
        column = length;
    }
    return start + column;
}

static const char* entry_type_text(const kos_dirent_t* entry, char* buffer, int capacity) {
    if (entry->d_type == 4) {
        return "Folder";
    }
    const char* name = entry->d_name;
    const char* dot = 0;
    for (const char* p = name; *p; ++p) {
        if (*p == '.') {
            dot = p;
        }
    }
    if (dot && dot[1]) {
        snprintf(buffer, capacity, "%.6s file", dot + 1);
        for (int i = 0; buffer[i]; ++i) {
            if (buffer[i] >= 'a' && buffer[i] <= 'z') {
                buffer[i] -= 32;
            }
        }
        return buffer;
    }
    return "File";
}

static void format_size(char* out, int capacity, unsigned size) {
    if (size >= 1024u * 1024u) {
        snprintf(out, capacity, "%u.%uM", size / (1024u * 1024u), (size / 1024u) % 1024u / 103u);
    } else if (size >= 1024u) {
        snprintf(out, capacity, "%uK", size / 1024u);
    } else {
        snprintf(out, capacity, "%uB", size);
    }
}

static void draw_mini_glyph(gfx_surface* s, int x, int y, int directory, u32 color) {
    if (directory) {
        gfx_round_rect(s, x, y + 3, 15, 10, 2, color);
        gfx_fill(s, x, y + 1, 8, 4, color);
        gfx_hline(s, x + 2, y + 6, 11, C_WASHI_2);
    } else {
        gfx_round_rect(s, x + 1, y, 12, 15, 2, color);
        gfx_fill(s, x + 1, y, 7, 5, color);
        gfx_hline(s, x + 4, y + 7, 6, C_WASHI_2);
        gfx_hline(s, x + 4, y + 10, 6, C_WASHI_2);
    }
}

static void draw_explorer(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_WASHI);
    gfx_fill(s, ox, oy, cw, 34, C_WASHI_2);
    gfx_hline(s, ox, oy + 33, cw, C_WASHI_3);
    gfx_round_rect(s, ox + 10, oy + 7, 46, 21, 5, C_WASHI);
    gfx_round_frame(s, ox + 10, oy + 7, 46, 21, 5, C_WASHI_3);
    gfx_text_small(s, ox + 22, oy + 14, "Up", C_TEXT, 0);
    small_text_clipped(s, ox + 68, oy + 14, cw - 84, w->path, C_TEXT, 0);
    gfx_fill(s, ox, oy + 34, cw, 24, C_WASHI_3);
    gfx_text_small(s, ox + 34, oy + 41, "Name", C_MUTED, 0);
    gfx_text_small(s, ox + cw - 166, oy + 41, "Type", C_MUTED, 0);
    gfx_text_small(s, ox + cw - 76, oy + 41, "Size", C_MUTED, 0);
    int list_y = oy + 58;
    int footer = 26;
    int visible = (ch - 58 - footer) / 30;
    if (visible < 1) {
        visible = 1;
    }
    if (w->explorer_selected >= 0) {
        if (w->explorer_selected < w->scroll) {
            w->scroll = w->explorer_selected;
        }
        if (w->explorer_selected >= w->scroll + visible) {
            w->scroll = w->explorer_selected - visible + 1;
        }
    }
    int max_scroll = w->explorer_count - visible;
    if (max_scroll < 0) {
        max_scroll = 0;
    }
    if (w->scroll > max_scroll) {
        w->scroll = max_scroll;
    }
    if (w->scroll < 0) {
        w->scroll = 0;
    }
    for (int row = 0; row < visible; ++row) {
        int index = w->scroll + row;
        if (index >= w->explorer_count) {
            break;
        }
        int y = list_y + row * 30;
        if (index == w->explorer_selected) {
            gfx_fill(s, ox, y, cw, 29, C_WASHI_3);
            gfx_fill(s, ox, y, 3, 29, accent);
        } else if ((row & 1) == 1) {
            gfx_fill(s, ox, y, cw, 29, GFX_RGB(238, 232, 220));
        }
        draw_mini_glyph(
            s,
            ox + 12,
            y + 7,
            w->explorer[index].d_type == 4,
            w->explorer[index].d_type == 4 ? C_GOLD_DIM : C_INDIGO);
        small_text_clipped(s, ox + 36, y + 10, cw - 220, w->explorer[index].d_name, C_TEXT, 0);
        char type[24], size[24];
        const char* label = entry_type_text(&w->explorer[index], type, sizeof(type));
        format_size(size, sizeof(size), w->explorer[index].size);
        small_text_clipped(s, ox + cw - 166, y + 10, 80, label, C_MUTED, 0);
        gfx_text_small(s, ox + cw - 74, y + 10, size, C_MUTED, 0);
    }
    if (w->explorer_count == 0) {
        const char* empty = "This folder is empty";
        gfx_text_small(s, ox + (cw - gfx_text_small_width(empty)) / 2, list_y + 34, empty, C_FAINT, 0);
    }
    int sy = oy + ch - footer;
    gfx_fill(s, ox, sy, cw, footer, C_WASHI_2);
    gfx_hline(s, ox, sy, cw, C_WASHI_3);
    char count[48];
    snprintf(count, sizeof(count), "%d item%s", w->explorer_count, w->explorer_count == 1 ? "" : "s");
    gfx_text_small(s, ox + 12, sy + 10, count, C_MUTED, 0);
    if (w->status[0]) {
        small_text_clipped(
            s, ox + 120, sy + 10, cw - 250, w->status, w->delete_armed ? C_VERMILION : C_MUTED, 0);
    }
    if (w->sort_mode) {
        gfx_text_small(s, ox + cw - 66, sy + 10, "A-Z", C_GOLD_DIM, 0);
    }
}

static int explorer_row_at(desktop_window* w, int ly) {
    int oy = header_h(w);
    int list_y = oy + 58;
    if (ly < list_y) {
        return -1;
    }
    int row = (ly - list_y) / 30;
    int visible = (w->height - oy - 1 - 58 - 26) / 30;
    if (row < 0 || row >= visible) {
        return -1;
    }
    int index = w->scroll + row;
    return index < w->explorer_count ? index : -1;
}

static int cmd_collect_lines(desktop_window* w, int max_cols, int* starts, int* lengths, int maximum) {
    int count = 0;
    int line_start = 0;
    int column = 0;
    for (int i = 0; i < w->output_len; ++i) {
        char c = w->output[i];
        if (c == '\r') {
            if (line_start == i) {
                line_start = i + 1;
            }
            continue;
        }
        if (c == '\n') {
            if (count < maximum) {
                int length = i - line_start;
                if (length > 0 && w->output[line_start + length - 1] == '\r') {
                    --length;
                }
                starts[count] = line_start;
                lengths[count] = length;
                ++count;
            }
            line_start = i + 1;
            column = 0;
            continue;
        }
        if (column >= max_cols) {
            if (count < maximum) {
                starts[count] = line_start;
                lengths[count] = i - line_start;
                ++count;
            }
            line_start = i;
            column = 0;
        }
        ++column;
    }
    if (count < maximum) {
        starts[count] = line_start;
        int n = w->output_len - line_start;
        if (n < 0) {
            n = 0;
        }
        lengths[count] = n;
        ++count;
    }
    return count;
}

static void draw_cmd(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_INK);
    gfx_fill(s, ox, oy, cw, 26, C_INK_2);
    gfx_hline(s, ox, oy + 25, cw, C_LACQUER_3);
    small_text_clipped(s, ox + 12, oy + 9, cw - 140, w->cwd[0] ? w->cwd : "/", accent_dim, 0);
    if (w->cmd_pid) {
        gfx_disc(s, ox + cw - 20, oy + 12, 3, accent);
        gfx_text_small(s, ox + cw - 12 - gfx_text_small_width("running"), oy + 9, "running", C_MUTED, 0);
    }
    int px = ox + 12, py = oy + 36;
    int pw = cw - 24 - 8;
    int cols = pw / 6;
    if (cols < 10) {
        cols = 10;
    }
    int rows = (ch - 36 - 14) / 12;
    if (rows < 2) {
        rows = 2;
    }
    static int starts[512];
    static int lengths[512];
    int lines = cmd_collect_lines(w, cols, starts, lengths, 512);
    int total = lines + 1;
    if (w->out_scroll > total - rows) {
        w->out_scroll = total - rows;
    }
    if (w->out_scroll < 0) {
        w->out_scroll = 0;
    }
    int first = total > rows ? total - rows - w->out_scroll : 0;
    if (first < 0) {
        first = 0;
    }
    for (int row = 0; row < rows; ++row) {
        int index = first + row;
        if (index >= total) {
            break;
        }
        int y = py + row * 12;
        if (index < lines) {
            int length = lengths[index];
            if (length > 0) {
                char temp[320];
                int n = length < (int)sizeof(temp) - 1 ? length : (int)sizeof(temp) - 1;
                memcpy(temp, w->output + starts[index], (u32)n);
                temp[n] = 0;
                gfx_text_small(s, px, y, temp, C_WASHI_2, 0);
            }
        } else {
            gfx_text_small(s, px, y, "KGS>", accent, 0);
            int prompt_w = 30;
            if (w->command[0]) {
                small_text_clipped(s, px + prompt_w, y, cols * 6 - prompt_w, w->command, C_WASHI, 0);
            }
            if (focus == (int)(w - windows) && ((frame_no / 25) & 1) == 0) {
                int caret = gfx_text_small_width(w->command);
                if (caret > cols * 6 - prompt_w - 6) {
                    caret = cols * 6 - prompt_w - 6;
                }
                gfx_fill(s, px + prompt_w + caret, y - 1, 2, 11, accent_hi);
            }
        }
    }
    if (total > rows) {
        int start = first;
        draw_scrollbar_v(s, ox + cw - 8, py, rows * 12, total, rows, start);
    }
}

static kgs_rect calc_button_rect(desktop_window* w, int index) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    int gx = ox + 14, gy = oy + 100;
    int gw = cw - 28, gh = ch - 114;
    int bw = (gw - 24) / 4, bh = (gh - 32) / 5;
    int row = index / 4, column = index % 4;
    return rect_make(gx + column * (bw + 8), gy + row * (bh + 8), bw, bh);
}

static int calc_button_at(desktop_window* w, int lx, int ly) {
    for (int i = 0; i < 20; ++i) {
        kgs_rect r = calc_button_rect(w, i);
        if (lx >= r.x && lx < r.x + r.w && ly >= r.y && ly < r.y + r.h) {
            return i;
        }
    }
    return -1;
}

static void draw_calculator(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_LACQUER);
    gfx_round_rect(s, ox + 12, oy + 14, cw - 24, 72, 8, C_INK);
    gfx_round_frame(s, ox + 12, oy + 14, cw - 24, 72, 8, C_LACQUER_3);
    const char* display = w->calc_display;
    int text_w = gfx_text_width(display) * 2;
    int dx = ox + cw - 24 - text_w;
    if (dx < ox + 22) {
        dx = ox + 22;
    }
    gfx_fill(s, ox + 12, oy + 14, cw - 24, 1, accent_dim);
    gfx_text_scaled(s, dx, oy + 34, display, C_WASHI, 0, 2, 1);
    for (int i = 0; i < 20; ++i) {
        kgs_rect r = calc_button_rect(w, i);
        const char* label = calc_labels[i / 4][i % 4];
        int operator=(i % 4) == 3 || i == 0 || i == 1 || i == 2;
        int equals = i == 19;
        u32 fill = equals ? accent_dim : (operator? C_LACQUER_3 : C_LACQUER_2);
        u32 ink = equals ? C_INK : (operator? accent_hi : C_WASHI);
        if (w->calc_hover == i) {
            fill = equals ? accent : C_LACQUER_3;
        }
        gfx_round_rect(s, r.x, r.y, r.w, r.h, 6, fill);
        gfx_round_frame(s, r.x, r.y, r.w, r.h, 6, w->calc_hover == i ? accent : C_LACQUER_3);
        int tw = gfx_text_width(label);
        gfx_text(s, r.x + (r.w - tw) / 2, r.y + (r.h - 12) / 2, label, ink, 0);
    }
}

static void draw_taskmanager(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_WASHI);
    gfx_fill(s, ox, oy, cw, 44, C_WASHI_2);
    gfx_hline(s, ox, oy + 43, cw, C_WASHI_3);
    const char* tabs[2] = { "Processes", "Services" };
    for (int i = 0; i < 2; ++i) {
        int x = ox + 14 + i * 118;
        if (w->tm_tab == i) {
            gfx_fill(s, x, oy + 10, 108, 30, C_WASHI);
            gfx_fill(s, x, oy + 38, 108, 3, accent);
        }
        gfx_text_small(s, x + 14, oy + 19, tabs[i], w->tm_tab == i ? C_TEXT : C_MUTED, 0);
    }
    int list_y = oy + 66;
    int footer = 26;
    int rows = (ch - 66 - footer - 24) / 28;
    if (rows < 1) {
        rows = 1;
    }
    if (w->tm_tab == 0) {
        gfx_fill(s, ox, list_y - 24, cw, 24, C_WASHI_3);
        gfx_text_small(s, ox + 14, list_y - 17, "PID", C_MUTED, 0);
        gfx_text_small(s, ox + 70, list_y - 17, "Name", C_MUTED, 0);
        gfx_text_small(s, ox + cw - 170, list_y - 17, "State", C_MUTED, 0);
        gfx_text_small(s, ox + cw - 92, list_y - 17, "Heap", C_MUTED, 0);
        if (w->tm_selected >= process_count) {
            w->tm_selected = process_count - 1;
        }
        if (w->tm_selected < 0) {
            w->tm_selected = 0;
        }
        if (w->tm_selected >= w->scroll + rows) {
            w->scroll = w->tm_selected - rows + 1;
        }
        if (w->tm_selected < w->scroll) {
            w->scroll = w->tm_selected;
        }
        if (w->scroll < 0) {
            w->scroll = 0;
        }
        for (int row = 0; row < rows; ++row) {
            int index = w->scroll + row;
            if (index >= process_count) {
                break;
            }
            int y = list_y + row * 28;
            if (index == w->tm_selected) {
                gfx_fill(s, ox, y, cw, 27, C_WASHI_3);
                gfx_fill(s, ox, y, 3, 27, accent);
            }
            char pid[16];
            snprintf(pid, sizeof(pid), "%u", processes[index].pid);
            gfx_text_small(s, ox + 14, y + 9, pid, C_MUTED, 0);
            small_text_clipped(s, ox + 70, y + 9, cw - 260, processes[index].name, C_TEXT, 0);
            gfx_text_small(s, ox + cw - 170, y + 9, kos_state_name(processes[index].state), C_MUTED, 0);
            char heap[24];
            format_size(heap, sizeof(heap), processes[index].heap_bytes);
            gfx_text_small(s, ox + cw - 92, y + 9, heap, C_MUTED, 0);
        }
    } else {
        gfx_fill(s, ox, list_y - 24, cw, 24, C_WASHI_3);
        gfx_text_small(s, ox + 14, list_y - 17, "Service", C_MUTED, 0);
        gfx_text_small(s, ox + cw - 150, list_y - 17, "Program", C_MUTED, 0);
        gfx_text_small(s, ox + cw - 64, list_y - 17, "State", C_MUTED, 0);
        for (int i = 0; i < SERVICES && i < rows; ++i) {
            int y = list_y + i * 28;
            int running = service_seen(service_names[i]);
            if (i == w->tm_selected) {
                gfx_fill(s, ox, y, cw, 27, C_WASHI_3);
            }
            gfx_text_small(s, ox + 14, y + 9, service_names[i], C_TEXT, 0);
            small_text_clipped(s, ox + cw - 150, y + 9, 120, service_paths[i], C_MUTED, 0);
            gfx_disc(s, ox + cw - 70, y + 13, 3, running ? C_JADE : C_WASHI_3);
            gfx_text_small(s, ox + cw - 58, y + 9, running ? "up" : "idle", running ? C_JADE : C_FAINT, 0);
        }
    }
    int sy = oy + ch - footer;
    gfx_fill(s, ox, sy, cw, footer, C_WASHI_2);
    gfx_hline(s, ox, sy, cw, C_WASHI_3);
    char summary[64];
    if (w->tm_tab == 0) {
        snprintf(summary, sizeof(summary), "%d processes", process_count);
    } else {
        snprintf(summary, sizeof(summary), "%d services", SERVICES);
    }
    gfx_text_small(s, ox + 12, sy + 10, summary, C_MUTED, 0);
    gfx_text_small(s, ox + cw - 128, sy + 10, "F5  Refresh", C_GOLD_DIM, 0);
}

static int tm_row_at(desktop_window* w, int ly) {
    int oy = header_h(w);
    int list_y = oy + 66;
    if (ly < list_y) {
        return -1;
    }
    int rows = (w->height - oy - 1 - 66 - 26 - 24) / 28;
    int row = (ly - list_y) / 28;
    if (row < 0 || row >= rows) {
        return -1;
    }
    int index = w->scroll + row;
    int limit = w->tm_tab == 0 ? process_count : SERVICES;
    return index < limit ? index : -1;
}

static int accounts_row_at(desktop_window* w, int ly) {
    int oy = header_h(w);
    int y = oy + 52;
    if (ly < y) {
        return -1;
    }
    int row = (ly - y) / 56;
    if (row < 0 || row >= account_count) {
        return -1;
    }
    return row;
}

static kgs_rect accounts_admin_ok(desktop_window* w) {
    int pw = 340, ph = 186;
    int x = (w->width - pw) / 2;
    int y = (w->height - ph) / 2;
    return rect_make(x + pw - 104, y + ph - 44, 88, 28);
}

static void draw_accounts(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_WASHI);
    gfx_text(s, ox + 24, oy + 18, "Accounts", C_TEXT, 0);
    gfx_text_small(s, ox + 24, oy + 36, "Switch the session between local users", C_MUTED, 0);
    char current[32];
    current_account_name(current, sizeof(current));
    int y = oy + 52;
    for (int i = 0; i < account_count && y + 56 <= oy + ch - 34; ++i) {
        int selected = i == w->acc_selected;
        if (selected) {
            gfx_round_rect(s, ox + 12, y, cw - 24, 50, 6, C_WASHI_2);
            gfx_fill(s, ox + 12, y, 3, 50, accent);
        }
        gfx_disc(s, ox + 42, y + 25, 15, selected ? C_GOLD_DIM : C_WASHI_3);
        char initial[2] = { accounts[i].name[0] ? accounts[i].name[0] : '?', 0 };
        if (initial[0] >= 'a' && initial[0] <= 'z') {
            initial[0] -= 32;
        }
        int iw = gfx_text_width(initial);
        gfx_text(s, ox + 42 - iw / 2, y + 19, initial, C_WASHI, 0);
        gfx_text(s, ox + 68, y + 11, accounts[i].name, C_TEXT, 0);
        char meta[80];
        snprintf(meta, sizeof(meta), "uid %u   %s", accounts[i].uid, accounts[i].home);
        gfx_text_small(s, ox + 68, y + 30, meta, C_MUTED, 0);
        if (!strcmp(accounts[i].name, current)) {
            gfx_round_rect(s, ox + cw - 86, y + 15, 58, 20, 5, C_JADE);
            gfx_text_small(s, ox + cw - 76, y + 21, "active", C_WASHI, 0);
        } else if (selected) {
            gfx_text_small(s, ox + cw - 76, y + 21, "Enter", C_GOLD_DIM, 0);
        }
        y += 56;
    }
    gfx_hline(s, ox, oy + ch - 30, cw, C_WASHI_3);
    gfx_text_small(s, ox + 14, oy + ch - 20, "Enter  switch user", C_MUTED, 0);
    if (w->admin_message[0]) {
        gfx_text_small(
            s,
            ox + cw - 14 - gfx_text_small_width(w->admin_message),
            oy + ch - 20,
            w->admin_message,
            C_VERMILION,
            0);
    }
    if (w->admin_mode) {
        gfx_fill(s, ox, oy, cw, ch, C_INK);
        gfx_round_rect(s, 0, 0, cw, ch, 0, C_INK);
        int pw = 340, ph = 186;
        int px = (w->width - pw) / 2;
        int py = (w->height - ph) / 2;
        gfx_round_rect(s, px, py, pw, ph, 10, C_LACQUER);
        gfx_round_frame(s, px, py, pw, ph, 10, accent_dim);
        gfx_text(s, px + 20, py + 18, "Root password", C_WASHI, 0);
        gfx_text_small(s, px + 20, py + 38, "Elevation is required to switch users", C_FAINT, 0);
        gfx_round_rect(s, px + 20, py + 58, pw - 40, 34, 6, C_INK);
        gfx_round_frame(s, px + 20, py + 58, pw - 40, 34, 6, accent_dim);
        char dots[40];
        int n = w->admin_len < 30 ? w->admin_len : 30;
        for (int i = 0; i < n; ++i) {
            dots[i] = '*';
        }
        dots[n] = 0;
        gfx_text(s, px + 30, py + 68, dots, C_WASHI, 0);
        if ((frame_no / 25) % 2 == 0) {
            gfx_fill(s, px + 30 + n * 12, py + 66, 2, 16, accent);
        }
        kgs_rect ok = accounts_admin_ok(w);
        gfx_round_rect(s, ok.x - 96, ok.y, 88, 28, 5, C_LACQUER_2);
        gfx_text_small(s, ok.x - 84, ok.y + 10, "Esc  Cancel", C_WASHI, 0);
        gfx_round_rect(s, ok.x, ok.y, ok.w, ok.h, 5, accent_dim);
        gfx_text_small(s, ok.x + 22, ok.y + 10, "Unlock", C_INK, 0);
    }
}

static void draw_info(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_WASHI);
    gfx_fill(s, ox, oy, cw, 4, accent);
    gfx_text_scaled(s, ox + 26, oy + 26, "KINTSUGI", C_TEXT, 0, 2, 1);
    gfx_text_small(s, ox + 28, oy + 52, "A quiet desktop built on lacquer, paper and gold", C_MUTED, 0);
    char user[32];
    current_account_name(user, sizeof(user));
    const char* labels[] = { "System", "Session", "Display", "Wallpaper", "Accent", "Shell" };
    const char* values[] = { "Kintsugi OS",
                             user,
                             "0 x 0",
                             wall_names[wallpaper_mode],
                             theme_mode == 0       ? "Gold"
                                 : theme_mode == 1 ? "Silver"
                                                   : "Vermilion",
                             "/bin/SHELL.ELF" };
    char display[24];
    snprintf(display, sizeof(display), "%d x %d", screen_w, screen_h);
    values[2] = display;
    int y = oy + 92;
    for (int i = 0; i < 6; ++i) {
        gfx_text_small(s, ox + 28, y, labels[i], C_FAINT, 0);
        gfx_text_small(s, ox + 132, y, values[i], C_TEXT, 0);
        gfx_hline(s, ox + 28, y + 15, cw - 56, C_WASHI_2);
        y += 32;
    }
    gfx_hline(s, ox + 28, oy + ch - 78, cw - 56, C_WASHI_3);
    gfx_text_small(s, ox + 28, oy + ch - 62, "Ctrl+Alt+T  Terminal      Ctrl+Alt+N  Notepad", C_MUTED, 0);
    gfx_text_small(s, ox + 28, oy + ch - 44, "Super  Launcher            F2  Rename window", C_MUTED, 0);
    int seam = oy + 70;
    for (int i = 0; i < 5; ++i) {
        int sx = ox + cw - 120 + i * 18;
        gfx_fill(s, sx, seam + (i & 1) * 10, 12, 2, accent_dim);
    }
}

static u32 tui_palette(int index) {
    static const u32 colors[16] = { GFX_RGB(17, 15, 14),    GFX_RGB(54, 74, 122),   GFX_RGB(72, 126, 102),
                                    GFX_RGB(72, 126, 126),  GFX_RGB(172, 74, 58),   GFX_RGB(126, 86, 126),
                                    GFX_RGB(150, 116, 62),  GFX_RGB(200, 192, 178), GFX_RGB(92, 86, 78),
                                    GFX_RGB(112, 142, 196), GFX_RGB(126, 178, 142), GFX_RGB(126, 186, 186),
                                    GFX_RGB(220, 118, 92),  GFX_RGB(186, 136, 186), GFX_RGB(226, 198, 112),
                                    GFX_RGB(242, 236, 224) };
    if (index < 0 || index > 15) {
        return colors[7];
    }
    return colors[index];
}

static void draw_tui(desktop_window* w, gfx_surface* s) {
    int ox = 1, oy = header_h(w);
    int cw = w->width - 2, ch = w->height - oy - 1;
    gfx_fill(s, ox, oy, cw, ch, C_INK);
    gfx_fill(s, ox, oy, cw, 26, C_INK_2);
    gfx_hline(s, ox, oy + 25, cw, C_LACQUER_3);
    gfx_text_small(s, ox + 12, oy + 9, w->tui_alive ? "terminal session" : "session ended", C_MUTED, 0);
    char pid[32];
    snprintf(pid, sizeof(pid), "pid %d", w->tui_pid);
    gfx_text_small(s, ox + cw - 12 - gfx_text_small_width(pid), oy + 9, pid, C_FAINT, 0);
    int gw = TUI_COLS * TUI_CELL_W, gh = TUI_ROWS * TUI_CELL_H;
    int gx = ox + (cw - gw) / 2;
    int gy = oy + 34;
    if (gx < ox + 4) {
        gx = ox + 4;
    }
    if (gy + gh > oy + ch - 4) {
        gy = oy + ch - 4 - gh;
    }
    if (gy < oy + 30) {
        gy = oy + 30;
    }
    gfx_fill(s, gx - 3, gy - 3, gw + 6, gh + 6, C_LACQUER_3);
    gfx_fill(s, gx, gy, gw, gh, C_INK);
    for (int row = 0; row < TUI_ROWS; ++row) {
        for (int col = 0; col < TUI_COLS; ++col) {
            ktui_cell* cell = &w->tui[row][col];
            u32 bg = tui_palette((cell->color >> 4) & 15);
            u32 fg = tui_palette(cell->color & 15);
            int x = gx + col * TUI_CELL_W;
            int y = gy + row * TUI_CELL_H;
            gfx_fill(s, x, y, TUI_CELL_W, TUI_CELL_H, bg);
            unsigned char c = cell->character;
            if (c >= 32 && c < 127) {
                char text[2] = { (char)c, 0 };
                gfx_text_small(s, x, y + 2, text, fg, 0);
            }
        }
    }
    gfx_round_frame(s, gx - 3, gy - 3, gw + 6, gh + 6, 2, accent_dim);
}

static void draw_window_content(desktop_window* w, gfx_surface* s) {
    switch (w->app) {
        case APP_NOTEPAD:
            draw_notepad(w, s);
            break;
        case APP_EXPLORER:
            draw_explorer(w, s);
            break;
        case APP_TASKMGR:
            draw_taskmanager(w, s);
            break;
        case APP_CMD:
            draw_cmd(w, s);
            break;
        case APP_TUI:
            draw_tui(w, s);
            break;
        case APP_CALC:
            draw_calculator(w, s);
            break;
        case APP_ACCOUNTS:
            draw_accounts(w, s);
            break;
        case APP_INFO:
            draw_info(w, s);
            break;
    }
}

static void window_render(desktop_window* w) {
    if (!w->used) {
        return;
    }
    window_alloc_surface(w);
    if (!w->surface || !w->surface_dirty) {
        return;
    }
    draw_window_chrome(w, w->surface);
    draw_window_content(w, w->surface);
    w->surface_dirty = 0;
}

static void rebuild_background(void) {
    if (!background) {
        background = gfx_surface_create(screen_w, screen_h);
    }
    if (!background) {
        return;
    }
    gfx_gradient_v(background, 0, 0, screen_w, screen_h, C_LACQUER, C_INK);
    if (wallpaper_mode >= 0 && wallpaper_mode < WALL_IMAGES) {
        gfx_surface cached;
        gfx_surface* image = 0;
        if (wall_cache_ready[wallpaper_mode]) {
            cached.width = WALL_CACHE_W;
            cached.height = WALL_CACHE_H;
            cached.pixels = wall_cache_pixels[wallpaper_mode];
            image = &cached;
        } else {
            char path[64];
            snprintf(path, sizeof(path), "/images/%s.PPM", wall_files[wallpaper_mode]);
            image = gfx_image_load(path);
            if (!image) {
                snprintf(path, sizeof(path), "/IMAGES/%s.PPM", wall_files[wallpaper_mode]);
                image = gfx_image_load(path);
            }
            if (image && image->width == WALL_CACHE_W && image->height == WALL_CACHE_H) {
                memcpy(
                    wall_cache_pixels[wallpaper_mode], image->pixels, (u32)WALL_CACHE_W * WALL_CACHE_H * 4u);
                wall_cache_ready[wallpaper_mode] = 1;
            }
        }
        if (image) {
            int percent = screen_w * 100 / image->width;
            int vertical = screen_h * 100 / image->height;
            if (vertical < percent) {
                percent = vertical;
            }
            if (percent < 1) {
                percent = 1;
            }
            int dw = image->width * percent / 100;
            int dh = image->height * percent / 100;
            gfx_blit_scale(
                background,
                (screen_w - dw) / 2,
                (screen_h - dh) / 2,
                image,
                0,
                0,
                image->width,
                image->height,
                percent,
                100);
            if (image != &cached) {
                gfx_surface_destroy(image);
            }
        }
    } else {
        for (int i = 0; i < 7; ++i) {
            int y = screen_h / 2 - 60 + i * 18;
            gfx_fill(background, screen_w / 3 + i * 24, y, 220 - i * 18, 2, accent_dim);
        }
        gfx_text_scaled(background, screen_w / 3, screen_h / 2 - 130, "KINTSUGI", C_LACQUER_3, 0, 3, 1);
    }
    gfx_fill(background, 0, 0, screen_w, 2, C_INK);
    gfx_fill(background, 0, screen_h - 2, screen_w, 2, C_INK);
    damage_full();
}

typedef struct {
    const char* label;
    int special;
    app_kind app;
} dock_entry;

#define DOCK_COUNT 10
#define DOCK_SPECIAL_LAUNCH 1
#define DOCK_SPECIAL_SETTINGS 2
#define DOCK_SPECIAL_LOGOUT 3

static const dock_entry dock_entries[DOCK_COUNT] = {
    { "Launcher",   DOCK_SPECIAL_LAUNCH,   APP_INFO     },
    { "Notepad",    0,                     APP_NOTEPAD  },
    { "Files",      0,                     APP_EXPLORER },
    { "Terminal",   0,                     APP_CMD      },
    { "Monitor",    0,                     APP_TASKMGR  },
    { "Calculator", 0,                     APP_CALC     },
    { "Accounts",   0,                     APP_ACCOUNTS },
    { "Settings",   DOCK_SPECIAL_SETTINGS, APP_INFO     },
    { "About",      0,                     APP_INFO     },
    { "Log out",    DOCK_SPECIAL_LOGOUT,   APP_INFO     }
};

static kgs_rect dock_item_rect(int index) {
    kgs_rect d = dock_rect();
    int slot = (d.w - 16) / DOCK_COUNT;
    if (slot > 56) {
        slot = 56;
    }
    int total = slot * DOCK_COUNT;
    int x = d.x + (d.w - total) / 2;
    return rect_make(x + index * slot, d.y + 4, slot, d.h - 8);
}

static int dock_hit(int mx, int my) {
    for (int i = 0; i < DOCK_COUNT; ++i) {
        kgs_rect r = dock_item_rect(i);
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
            return i;
        }
    }
    return -1;
}

static int app_is_open(app_kind app) {
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (windows[i].used && windows[i].app == app && !windows[i].closing) {
            return 1;
        }
    }
    return 0;
}

static void draw_dock_glyph(gfx_surface* s, int index, int cx, int cy, u32 color) {
    const dock_entry* entry = &dock_entries[index];
    if (entry->special == DOCK_SPECIAL_LAUNCH) {
        gfx_round_rect(s, cx - 10, cy - 10, 8, 8, 2, color);
        gfx_round_rect(s, cx + 2, cy - 10, 8, 8, 2, color);
        gfx_round_rect(s, cx - 10, cy + 2, 8, 8, 2, color);
        gfx_round_rect(s, cx + 2, cy + 2, 8, 8, 2, color);
    } else if (entry->special == DOCK_SPECIAL_SETTINGS) {
        draw_glyph(s, 8, cx - 10, cy - 10, color);
    } else if (entry->special == DOCK_SPECIAL_LOGOUT) {
        gfx_round_frame(s, cx - 9, cy - 9, 12, 18, 2, color);
        gfx_fill(s, cx - 2, cy - 1, 12, 2, color);
        gfx_fill(s, cx + 6, cy - 5, 2, 2, color);
        gfx_fill(s, cx + 8, cy - 3, 2, 2, color);
        gfx_fill(s, cx + 10, cy - 1, 2, 2, color);
        gfx_fill(s, cx + 8, cy + 1, 2, 2, color);
        gfx_fill(s, cx + 6, cy + 3, 2, 2, color);
    } else {
        draw_glyph(s, app_glyph_kind(entry->app), cx - 10, cy - 10, color);
    }
}

static void dock_render(void) {
    kgs_rect d = dock_rect();
    if (!dock_surface || dock_surface->width != d.w || dock_surface->height != d.h) {
        if (dock_surface) {
            gfx_surface_destroy(dock_surface);
        }
        dock_surface = gfx_surface_create(d.w, d.h);
    }
    if (!dock_surface) {
        return;
    }
    gfx_round_rect(dock_surface, 0, 0, d.w, d.h, 18, C_LACQUER);
    gfx_round_top_gradient(dock_surface, 1, 1, d.w - 2, 20, 16, C_LACQUER_2, C_LACQUER);
    gfx_round_frame(dock_surface, 0, 0, d.w, d.h, 18, accent_dim);
    gfx_hline(dock_surface, 18, 2, d.w - 36, C_LACQUER_3);
    for (int i = 0; i < DOCK_COUNT; ++i) {
        kgs_rect r = dock_item_rect(i);
        int rx = r.x - d.x, ry = r.y - d.y;
        int hover = dock_hover == i;
        if (hover) {
            gfx_round_rect(dock_surface, rx + 2, ry + 2, r.w - 4, r.h - 4, 10, C_LACQUER_3);
        }
        int cx = rx + r.w / 2, cy = ry + r.h / 2 - 3 - (hover ? 2 : 0);
        const dock_entry* entry = &dock_entries[i];
        u32 glyph = hover ? accent_hi : C_WASHI_2;
        draw_dock_glyph(dock_surface, i, cx, cy, glyph);
        if (entry->special == 0 && app_is_open(entry->app)) {
            gfx_disc(dock_surface, rx + r.w / 2, ry + r.h - 6, 2, accent);
        } else if (entry->special == DOCK_SPECIAL_LAUNCH && start_open) {
            gfx_disc(dock_surface, rx + r.w / 2, ry + r.h - 6, 2, accent);
        } else if (entry->special == DOCK_SPECIAL_SETTINGS && settings_open) {
            gfx_disc(dock_surface, rx + r.w / 2, ry + r.h - 6, 2, accent);
        }
    }
    dock_dirty = 0;
}

static void paint_dock(gfx_surface* s) {
    if (dock_dirty) {
        dock_render();
    }
    if (!dock_surface) {
        return;
    }
    kgs_rect d = dock_rect();
    gfx_round_rect(s, d.x + 4, d.y + 7, d.w, d.h, 18, C_INK);
    gfx_blit(s, d.x, d.y, dock_surface, 0, 0, d.w, d.h);
}

typedef struct {
    const char* label;
    int special;
    app_kind app;
} launch_entry;

#define LAUNCH_COUNT 10

static const launch_entry launcher_entries[LAUNCH_COUNT] = {
    { "Notepad",    0,                     APP_NOTEPAD  },
    { "Files",      0,                     APP_EXPLORER },
    { "Terminal",   0,                     APP_CMD      },
    { "Monitor",    0,                     APP_TASKMGR  },
    { "Calculator", 0,                     APP_CALC     },
    { "Accounts",   0,                     APP_ACCOUNTS },
    { "Settings",   DOCK_SPECIAL_SETTINGS, APP_INFO     },
    { "About",      0,                     APP_INFO     },
    { "Task list",  0,                     APP_TASKMGR  },
    { "Log out",    DOCK_SPECIAL_LOGOUT,   APP_INFO     }
};

static kgs_rect launcher_rect(void) {
    int w = LAUNCH_W, h = LAUNCH_H;
    return rect_make((screen_w - w) / 2, (screen_h - h) / 2 - 10, w, h);
}

static kgs_rect launcher_cell_rect(int index) {
    kgs_rect p = launcher_rect();
    int col = index % 3, row = index / 3;
    return rect_make(p.x + 18 + col * 118, p.y + 92 + row * 78, 108, 70);
}

static int launcher_hit(int mx, int my) {
    for (int i = 0; i < LAUNCH_COUNT; ++i) {
        kgs_rect r = launcher_cell_rect(i);
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
            return i;
        }
    }
    return -1;
}

static void draw_launcher(gfx_surface* s) {
    kgs_rect p = launcher_rect();
    gfx_round_rect(s, p.x + 6, p.y + 8, p.w, p.h, 14, C_INK);
    gfx_round_rect(s, p.x, p.y, p.w, p.h, 14, C_LACQUER);
    gfx_round_frame(s, p.x, p.y, p.w, p.h, 14, accent_dim);
    gfx_round_top_gradient(s, p.x + 1, p.y + 1, p.w - 2, 58, 13, C_LACQUER_2, C_LACQUER);
    gfx_text(s, p.x + 22, p.y + 16, "Kintsugi", C_WASHI, 0);
    gfx_text_small(s, p.x + 22, p.y + 36, "Everything in its place", C_FAINT, 0);
    gfx_fill(s, p.x + 22, p.y + 64, 38, 2, accent);
    for (int i = 0; i < LAUNCH_COUNT; ++i) {
        kgs_rect r = launcher_cell_rect(i);
        int selected = i == start_selected;
        int hover = i == launcher_hover;
        if (selected || hover) {
            gfx_round_rect(s, r.x, r.y, r.w, r.h, 8, C_LACQUER_2);
            gfx_round_frame(s, r.x, r.y, r.w, r.h, 8, selected ? accent : C_LACQUER_3);
        }
        const launch_entry* entry = &launcher_entries[i];
        u32 color = selected ? accent_hi : C_WASHI_2;
        int cx = r.x + r.w / 2, cy = r.y + 22;
        if (entry->special == DOCK_SPECIAL_SETTINGS) {
            draw_glyph(s, 8, cx - 10, cy - 10, color);
        } else if (entry->special == DOCK_SPECIAL_LOGOUT) {
            draw_dock_glyph(s, 9, cx, cy, color);
        } else {
            draw_glyph(s, app_glyph_kind(entry->app), cx - 10, cy - 10, color);
        }
        int tw = gfx_text_small_width(entry->label);
        gfx_text_small(s, cx - tw / 2, r.y + 48, entry->label, selected ? C_WASHI : C_WASHI_2, 0);
    }
    gfx_hline(s, p.x + 18, p.y + p.h - 40, p.w - 36, C_LACQUER_3);
    gfx_text_small(s, p.x + 20, p.y + p.h - 26, "Enter  Open      Esc  Close", C_FAINT, 0);
    gfx_text_small(s, p.x + p.w - 20 - gfx_text_small_width("KGS"), p.y + p.h - 26, "KGS", accent_dim, 0);
}

static kgs_rect settings_rect(void) {
    return rect_make((screen_w - SET_W) / 2, (screen_h - SET_H) / 2, SET_W, SET_H);
}

static kgs_rect settings_nav_rect(int index) {
    kgs_rect p = settings_rect();
    return rect_make(p.x + 12, p.y + 70 + index * 46, 138, 38);
}

static kgs_rect settings_close_rect(void) {
    kgs_rect p = settings_rect();
    return rect_make(p.x + p.w - 38, p.y + 12, 24, 24);
}

static kgs_rect settings_wall_rect(int index) {
    kgs_rect p = settings_rect();
    int col = index % 3, row = index / 3;
    int x = p.x + 172 + col * 178;
    int y = p.y + 92 + row * 150;
    return rect_make(x, y, 164, 132);
}

static kgs_rect settings_theme_rect(int index) {
    kgs_rect p = settings_rect();
    return rect_make(p.x + 176, p.y + 108 + index * 76, 420, 60);
}

static void draw_settings(gfx_surface* s) {
    kgs_rect p = settings_rect();
    gfx_round_rect(s, p.x + 6, p.y + 8, p.w, p.h, 14, C_INK);
    gfx_round_rect(s, p.x, p.y, p.w, p.h, 14, C_LACQUER);
    gfx_round_frame(s, p.x, p.y, p.w, p.h, 14, accent_dim);
    gfx_round_top_gradient(s, p.x + 1, p.y + 1, p.w - 2, 56, 13, C_LACQUER_2, C_LACQUER);
    gfx_text(s, p.x + 22, p.y + 17, "Settings", C_WASHI, 0);
    gfx_fill(s, p.x + 22, p.y + 44, 42, 2, accent);
    kgs_rect close = settings_close_rect();
    gfx_round_rect(s, close.x, close.y, close.w, close.h, 5, C_LACQUER_2);
    draw_close_x(s, close.x + 9, close.y + 9, C_MUTED);
    const char* nav[3] = { "Wallpaper", "Appearance", "About" };
    for (int i = 0; i < 3; ++i) {
        kgs_rect r = settings_nav_rect(i);
        if (settings_tab == i) {
            gfx_round_rect(s, r.x, r.y, r.w, r.h, 7, C_LACQUER_2);
            gfx_fill(s, r.x, r.y + 8, 3, r.h - 16, accent);
        }
        gfx_text_small(s, r.x + 16, r.y + 14, nav[i], settings_tab == i ? C_WASHI : C_MUTED, 0);
    }
    gfx_vline(s, p.x + 160, p.y + 64, p.h - 80, C_LACQUER_3);
    if (settings_tab == 0) {
        gfx_text_small(s, p.x + 176, p.y + 70, "Choose a backdrop for the desktop", C_FAINT, 0);
        for (int i = 0; i < WALL_COUNT; ++i) {
            kgs_rect r = settings_wall_rect(i);
            int selected = wallpaper_mode == i;
            gfx_round_rect(s, r.x, r.y, r.w, r.h, 7, C_LACQUER_2);
            gfx_round_frame(s, r.x, r.y, r.w, r.h, 7, selected ? accent : C_LACQUER_3);
            if (selected) {
                gfx_round_frame(s, r.x - 2, r.y - 2, r.w + 4, r.h + 4, 8, accent_dim);
            }
            int tw = r.w - 12, th = 96;
            if (i < WALL_IMAGES && wall_thumbs[i]) {
                gfx_surface* thumb = wall_thumbs[i];
                int percent = tw * 100 / thumb->width;
                int vertical = th * 100 / thumb->height;
                if (vertical < percent) {
                    percent = vertical;
                }
                int dw = thumb->width * percent / 100;
                int dh = thumb->height * percent / 100;
                gfx_blit_scale(
                    s,
                    r.x + 6 + (tw - dw) / 2,
                    r.y + 6 + (th - dh) / 2,
                    thumb,
                    0,
                    0,
                    thumb->width,
                    thumb->height,
                    percent,
                    100);
            } else {
                gfx_fill(s, r.x + 6, r.y + 6, tw, th, C_INK);
                gfx_fill(s, r.x + 12, r.y + 34, tw - 12, 2, accent_dim);
                gfx_text_scaled(s, r.x + 14, r.y + 40, "INK", C_LACQUER_3, 0, 2, 1);
            }
            gfx_text_small(s, r.x + 8, r.y + 108, wall_names[i], selected ? C_WASHI : C_MUTED, 0);
            if (selected) {
                gfx_disc(s, r.x + r.w - 12, r.y + 112, 3, accent);
            }
        }
    } else if (settings_tab == 1) {
        gfx_text_small(s, p.x + 176, p.y + 70, "Accent metal used for seams and selection", C_FAINT, 0);
        const char* names[3] = { "Gold", "Silver", "Vermilion" };
        const char* notes[3] = { "Warm kintsugi lacquer", "Quiet graphite", "Deep urushi red" };
        u32 swatches[3] = { C_GOLD, GFX_RGB(178, 184, 192), GFX_RGB(196, 84, 58) };
        for (int i = 0; i < 3; ++i) {
            kgs_rect r = settings_theme_rect(i);
            int selected = theme_mode == i;
            gfx_round_rect(s, r.x, r.y, r.w, r.h, 8, selected ? C_LACQUER_2 : C_LACQUER);
            gfx_round_frame(s, r.x, r.y, r.w, r.h, 8, selected ? accent : C_LACQUER_3);
            gfx_disc(s, r.x + 28, r.y + 30, 12, swatches[i]);
            gfx_text(s, r.x + 54, r.y + 14, names[i], C_WASHI, 0);
            gfx_text_small(s, r.x + 54, r.y + 34, notes[i], C_MUTED, 0);
            if (selected) {
                gfx_text_small(s, r.x + r.w - 58, r.y + 22, "active", C_GOLD_DIM, 0);
            }
        }
        gfx_text_small(s, p.x + 176, p.y + 348, "Theme changes stay in /etc/KGS.CFG", C_FAINT, 0);
    } else {
        gfx_text_scaled(s, p.x + 176, p.y + 74, "KINTSUGI", C_WASHI, 0, 2, 1);
        gfx_text_small(s, p.x + 178, p.y + 104, "KintsugiOS desktop shell", C_MUTED, 0);
        gfx_text_small(s, p.x + 178, p.y + 134, "KGS draws directly on the framebuffer:", C_MUTED, 0);
        gfx_text_small(s, p.x + 178, p.y + 150, "no toolkit, no compositor process.", C_MUTED, 0);
        gfx_text_small(s, p.x + 178, p.y + 180, "Windows keep their own surfaces and only", C_MUTED, 0);
        gfx_text_small(s, p.x + 178, p.y + 196, "damaged rectangles are recomposited.", C_MUTED, 0);
        gfx_text_small(s, p.x + 178, p.y + 226, "Wallpapers: five generated kintsugi studies", C_MUTED, 0);
        gfx_text_small(s, p.x + 178, p.y + 242, "plus a solid ink field.", C_MUTED, 0);
        gfx_hline(s, p.x + 178, p.y + 278, 420, C_LACQUER_3);
        gfx_text_small(s, p.x + 178, p.y + 292, "Super  launcher    Ctrl+Alt+T  terminal", C_FAINT, 0);
        gfx_text_small(s, p.x + 178, p.y + 308, "F2  rename        Alt+F4  close", C_FAINT, 0);
        gfx_text_small(s, p.x + 178, p.y + 324, "F5  refresh       Ctrl+Alt+L  log out", C_FAINT, 0);
    }
}

static const char* desktop_icon_labels[4] = { "Home", "README", "Terminal", "Settings" };

static kgs_rect desktop_icon_rect(int index) {
    return rect_make(28, 42 + index * 96, 92, 84);
}

static int desktop_icon_at(int mx, int my) {
    for (int i = 0; i < 4; ++i) {
        kgs_rect r = desktop_icon_rect(i);
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
            return i;
        }
    }
    return -1;
}

static void draw_desktop_icons(gfx_surface* s, kgs_rect clip) {
    for (int i = 0; i < 4; ++i) {
        kgs_rect r = desktop_icon_rect(i);
        if (!rect_intersect(r, clip, &(kgs_rect){ 0, 0, 0, 0 })) {
            continue;
        }
        int hover = hover_icon == i;
        int px = r.x + 23, py = r.y + 6;
        if (hover) {
            gfx_round_rect(s, r.x + 4, r.y, r.w - 8, r.h - 4, 8, C_LACQUER_2);
            gfx_round_frame(s, r.x + 4, r.y, r.w - 8, r.h - 4, 8, accent_dim);
        }
        gfx_round_rect(s, px, py, 44, 44, 8, hover ? C_LACQUER_3 : C_LACQUER);
        gfx_round_frame(s, px, py, 44, 44, 8, hover ? accent : accent_dim);
        if (i == 0) {
            draw_glyph(s, 1, px + 12, py + 12, hover ? accent_hi : C_WASHI_2);
        } else if (i == 1) {
            draw_glyph(s, 0, px + 12, py + 12, hover ? accent_hi : C_WASHI_2);
        } else if (i == 2) {
            draw_glyph(s, 3, px + 12, py + 12, hover ? accent_hi : C_WASHI_2);
        } else {
            draw_glyph(s, 8, px + 12, py + 12, hover ? accent_hi : C_WASHI_2);
        }
        int tw = gfx_text_small_width(desktop_icon_labels[i]);
        gfx_text_small(
            s, r.x + (r.w - tw) / 2, r.y + 60, desktop_icon_labels[i], hover ? C_WASHI : C_WASHI_2, 0);
    }
}

enum {
    CTX_TERMINAL = 1,
    CTX_SETTINGS,
    CTX_WALLPAPER,
    CTX_LOGOUT,
    CTX_CLOSE,
    CTX_MINIMIZE,
    CTX_MAXIMIZE,
    CTX_RAISE
};

static const char* context_label(int index, int target) {
    if (target < 0) {
        static const char* labels[4] = { "Open Terminal", "Settings", "Change wallpaper", "Log out" };
        return index >= 0 && index < 4 ? labels[index] : 0;
    }
    static const char* labels[4] = { "Bring to front", "Minimize", "Maximize", "Close" };
    return index >= 0 && index < 4 ? labels[index] : 0;
}

static int context_action(int index, int target) {
    if (target < 0) {
        static const int actions[4] = { CTX_TERMINAL, CTX_SETTINGS, CTX_WALLPAPER, CTX_LOGOUT };
        return index >= 0 && index < 4 ? actions[index] : 0;
    }
    static const int actions[4] = { CTX_RAISE, CTX_MINIMIZE, CTX_MAXIMIZE, CTX_CLOSE };
    return index >= 0 && index < 4 ? actions[index] : 0;
}

static int context_count(void) {
    return 4;
}

static kgs_rect context_rect(void) {
    int h = CTX_PAD * 2 + context_count() * CTX_ITEM_H;
    int x = ctx_x, y = ctx_y;
    if (x + CTX_W > screen_w - 4) {
        x = screen_w - CTX_W - 4;
    }
    if (y + h > screen_h - 4) {
        y = screen_h - h - 4;
    }
    if (x < 4) {
        x = 4;
    }
    if (y < 4) {
        y = 4;
    }
    return rect_make(x, y, CTX_W, h);
}

static kgs_rect context_item_rect(int index) {
    kgs_rect r = context_rect();
    return rect_make(r.x + 4, r.y + CTX_PAD + index * CTX_ITEM_H, r.w - 8, CTX_ITEM_H);
}

static int context_item_at(int mx, int my) {
    for (int i = 0; i < context_count(); ++i) {
        kgs_rect r = context_item_rect(i);
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
            return i;
        }
    }
    return -1;
}

static void draw_context(gfx_surface* s) {
    if (!ctx_open) {
        return;
    }
    kgs_rect p = context_rect();
    gfx_round_rect(s, p.x + 4, p.y + 6, p.w, p.h, 8, C_INK);
    gfx_round_rect(s, p.x, p.y, p.w, p.h, 8, C_LACQUER_2);
    gfx_round_frame(s, p.x, p.y, p.w, p.h, 8, accent_dim);
    for (int i = 0; i < context_count(); ++i) {
        kgs_rect r = context_item_rect(i);
        if (ctx_hover == i) {
            gfx_round_rect(s, r.x, r.y, r.w, r.h, 4, C_LACQUER_3);
            gfx_fill(s, r.x, r.y + 5, 2, r.h - 10, accent);
        }
        gfx_text_small(s, r.x + 14, r.y + 9, context_label(i, ctx_target), C_WASHI, 0);
    }
}

static kgs_rect logout_rect(void) {
    return rect_make(screen_w / 2 - 210, screen_h / 2 - 98, 420, 196);
}

static kgs_rect logout_button_rect(int index) {
    kgs_rect p = logout_rect();
    return rect_make(p.x + 212 + index * 98, p.y + 146, 88, 30);
}

static void draw_logout(gfx_surface* s) {
    if (!logout_confirm) {
        return;
    }
    kgs_rect p = logout_rect();
    gfx_round_rect(s, p.x + 6, p.y + 8, p.w, p.h, 12, C_INK);
    gfx_round_rect(s, p.x, p.y, p.w, p.h, 12, C_LACQUER);
    gfx_round_frame(s, p.x, p.y, p.w, p.h, 12, accent_dim);
    gfx_round_top_gradient(s, p.x + 1, p.y + 1, p.w - 2, 44, 11, C_LACQUER_2, C_LACQUER);
    gfx_text(s, p.x + 20, p.y + 14, "Log out", C_WASHI, 0);
    gfx_text_small(s, p.x + 22, p.y + 60, "This closes the current desktop session and", C_MUTED, 0);
    gfx_text_small(s, p.x + 22, p.y + 76, "returns to the account login screen.", C_MUTED, 0);
    gfx_text_small(s, p.x + 22, p.y + 102, "Unsaved Notepad content will be lost.", C_VERMILION, 0);
    for (int i = 0; i < 2; ++i) {
        kgs_rect r = logout_button_rect(i);
        int primary = i == 1;
        u32 fill = primary ? (logout_hover == i ? C_VERMILION : accent_dim) : C_LACQUER_2;
        gfx_round_rect(s, r.x, r.y, r.w, r.h, 5, fill);
        gfx_round_frame(s, r.x, r.y, r.w, r.h, 5, logout_hover == i ? accent : C_LACQUER_3);
        const char* label = primary ? "Log out" : "Cancel";
        int tw = gfx_text_small_width(label);
        gfx_text_small(s, r.x + (r.w - tw) / 2, r.y + 10, label, primary ? C_WASHI : C_WASHI_2, 0);
    }
}

static void draw_menu_panel(gfx_surface* s) {
    if (menu_window < 0 || menu_window >= MAX_WINDOWS || !windows[menu_window].used) {
        return;
    }
    desktop_window* w = &windows[menu_window];
    int count = 0;
    const menu_spec* specs = menus_for_app(w->app, &count);
    if (!specs || menu_top < 0 || menu_top >= count || !rect_valid(menu_panel)) {
        return;
    }
    const menu_spec* menu = &specs[menu_top];
    kgs_rect p = menu_panel;
    gfx_round_rect(s, p.x + 4, p.y + 6, p.w, p.h, 8, C_INK);
    gfx_round_rect(s, p.x, p.y, p.w, p.h, 8, C_LACQUER_2);
    gfx_round_frame(s, p.x, p.y, p.w, p.h, 8, accent_dim);
    int iy = p.y + CTX_PAD;
    int slot = 0;
    for (int i = 0; i < menu->count; ++i) {
        const menu_item* item = &menu->items[i];
        if (item->separator) {
            gfx_hline(s, p.x + 10, iy + CTX_SEP_H / 2, p.w - 20, C_LACQUER_3);
            iy += CTX_SEP_H;
            ++slot;
            continue;
        }
        kgs_rect r = menu_items[slot];
        if (menu_hover == slot) {
            gfx_round_rect(s, r.x, r.y, r.w, r.h, 4, C_LACQUER_3);
            gfx_fill(s, r.x, r.y + 5, 2, r.h - 10, accent);
        }
        if (menu_item_checked(w, item->action)) {
            gfx_fill(s, r.x + 10, r.y + 12, 5, 2, accent);
            gfx_fill(s, r.x + 13, r.y + 9, 2, 5, accent);
        }
        gfx_text_small(s, r.x + 24, r.y + 9, item->label, C_WASHI, 0);
        if (item->shortcut) {
            int sw = gfx_text_small_width(item->shortcut);
            gfx_text_small(s, r.x + r.w - sw - 10, r.y + 9, item->shortcut, C_FAINT, 0);
        }
        iy += CTX_ITEM_H;
        ++slot;
    }
}

static int overlay_is_open(void) {
    return start_open || settings_open || ctx_open || logout_confirm;
}

static void paint_overlays(gfx_surface* s, kgs_rect clip) {
    if (overlay_is_open()) {
        gfx_tint(s, clip.x, clip.y, clip.w, clip.h, C_INK, 148);
    }
    if (start_open) {
        draw_launcher(s);
    }
    if (settings_open) {
        draw_settings(s);
    }
    if (menu_window >= 0) {
        draw_menu_panel(s);
    }
    if (ctx_open) {
        draw_context(s);
    }
    if (logout_confirm) {
        draw_logout(s);
    }
}

static int window_visible(desktop_window* w) {
    return w->used && !w->minimized;
}

static void compose_rect(kgs_rect r) {
    if (!frame || !background) {
        return;
    }
    gfx_blit(frame, r.x, r.y, background, r.x, r.y, r.w, r.h);
    draw_desktop_icons(frame, r);
    draw_clock(frame);
    for (int z = 1; z <= z_counter; ++z) {
        for (int i = 0; i < MAX_WINDOWS; ++i) {
            desktop_window* w = &windows[i];
            if (!window_visible(w) || w->z != z) {
                continue;
            }
            int wx = win_vx(w), wy = win_vy(w);
            kgs_rect wr = rect_make(wx, wy, w->width, w->height);
            kgs_rect out;
            if (!rect_intersect(r, wr, &out)) {
                continue;
            }
            window_render(w);
            if (!w->surface) {
                continue;
            }
            if (out.x >= wx + 10 && out.y >= wy + 10 && out.x + out.w <= wx + w->width - 10
                && out.y + out.h <= wy + w->height - 10) {
                gfx_blit(frame, out.x, out.y, w->surface, out.x - wx, out.y - wy, out.w, out.h);
            } else {
                gfx_blit_round(frame, wx, wy, w->surface, 9);
            }
        }
    }
    paint_dock(frame);
    paint_overlays(frame, r);
}

static void cursor_restore(void) {
    if (!cursor_shown || !frame || !rect_valid(cursor_saved)) {
        return;
    }
    for (int row = 0; row < cursor_saved.h; ++row) {
        u32* dst = frame->pixels + (cursor_saved.y + row) * frame->width + cursor_saved.x;
        memcpy(dst, cursor_backup + row * cursor_saved.w, (u32)cursor_saved.w * sizeof(u32));
    }
    damage_add(cursor_saved.x, cursor_saved.y, cursor_saved.w, cursor_saved.h);
    cursor_shown = 0;
}

static const unsigned char cursor_mask[CURSOR_H][CURSOR_W] = {
    { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 2, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 2, 2, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 2, 2, 2, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 2, 2, 2, 2, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 0, 0 },
    { 1, 2, 2, 2, 2, 1, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 1, 2, 2, 1, 1, 0, 0, 0, 0, 0, 0 },
    { 0, 0, 1, 2, 2, 1, 1, 0, 0, 0, 0, 0 },
    { 0, 0, 0, 1, 2, 2, 1, 1, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 1, 2, 2, 1, 1, 0, 0, 0 },
    { 0, 0, 0, 0, 0, 1, 2, 2, 1, 1, 0, 0 },
    { 0, 0, 0, 0, 0, 0, 1, 2, 2, 1, 0, 0 }
};

static void cursor_draw(void) {
    if (!frame) {
        return;
    }
    int w = CURSOR_W + CURSOR_PAD * 2;
    int h = CURSOR_H + CURSOR_PAD * 2;
    int x = cursor_x - CURSOR_PAD, y = cursor_y - CURSOR_PAD;
    if (x + w > screen_w) {
        x = screen_w - w;
    }
    if (y + h > screen_h) {
        y = screen_h - h;
    }
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    cursor_saved = rect_make(x, y, w, h);
    for (int row = 0; row < h; ++row) {
        u32* src = frame->pixels + (y + row) * frame->width + x;
        memcpy(cursor_backup + row * w, src, (u32)w * sizeof(u32));
    }
    cursor_shown = 1;
    for (int row = 0; row < CURSOR_H; ++row) {
        for (int column = 0; column < CURSOR_W; ++column) {
            unsigned char pixel = cursor_mask[row][column];
            if (!pixel) {
                continue;
            }
            u32 color = pixel == 1 ? C_INK : (row < 3 ? C_GOLD_HI : C_WASHI);
            gfx_fill(frame, cursor_x + column, cursor_y + row, 1, 1, color);
        }
    }
    damage_add(cursor_saved.x, cursor_saved.y, cursor_saved.w, cursor_saved.h);
}

static void present_damage(void) {
    if (!damage_count) {
        return;
    }
    gfx_dirty dirty = { 0, 0, 0, 0, 0 };
    for (int i = 0; i < damage_count; ++i) {
        gfx_dirty_add(&dirty, damage[i].x, damage[i].y, damage[i].w, damage[i].h);
    }
    if (dirty.valid) {
        gfx_present_dirty(frame, 0, 0, &dirty);
    }
    damage_count = 0;
}

static void default_window_size(app_kind app, int* width, int* height) {
    switch (app) {
        case APP_NOTEPAD:
            *width = 720;
            *height = 480;
            break;
        case APP_EXPLORER:
            *width = 760;
            *height = 500;
            break;
        case APP_TASKMGR:
            *width = 620;
            *height = 420;
            break;
        case APP_CMD:
            *width = 720;
            *height = 430;
            break;
        case APP_TUI:
            *width = 620;
            *height = 400;
            break;
        case APP_CALC:
            *width = 330;
            *height = 470;
            break;
        case APP_ACCOUNTS:
            *width = 540;
            *height = 470;
            break;
        case APP_INFO:
            *width = 560;
            *height = 440;
            break;
    }
}

static int topmost_window(void) {
    int best = -1;
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (!window_visible(&windows[i])) {
            continue;
        }
        if (best < 0 || windows[i].z > windows[best].z) {
            best = i;
        }
    }
    return best;
}

static void activate_window(int index) {
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) {
        return;
    }
    int old = focus;
    desktop_window* w = &windows[index];
    w->minimized = 0;
    w->z = ++z_counter;
    focus = index;
    if (old >= 0 && old != index && windows[old].used) {
        window_invalidate_title(&windows[old]);
    }
    window_invalidate_all(w);
    dock_invalidate();
}

static void close_window(int index) {
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) {
        return;
    }
    desktop_window* w = &windows[index];
    int x = win_vx(w) - SHADOW, y = win_vy(w) - SHADOW;
    int width = w->width + SHADOW * 2, height = w->height + SHADOW * 2;
    if (w->surface) {
        gfx_surface_destroy(w->surface);
        w->surface = 0;
    }
    if (menu_window == index) {
        menu_window = -1;
        menu_top = -1;
        menu_hover = -1;
        menu_panel = rect_make(0, 0, 0, 0);
    }
    memset(w, 0, sizeof(*w));
    w->used = 0;
    if (focus == index) {
        focus = topmost_window();
    }
    damage_add(x, y, width, height);
    dock_invalidate();
    if (focus >= 0) {
        window_invalidate_title(&windows[focus]);
    }
}

static void window_begin_close(int index) {
    close_window(index);
}

static void window_minimize(int index) {
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) {
        return;
    }
    desktop_window* w = &windows[index];
    if (w->minimized) {
        return;
    }
    w->minimized = 1;
    damage_add(win_vx(w) - SHADOW, win_vy(w) - SHADOW, w->width + SHADOW * 2, w->height + SHADOW * 2);
    if (focus == index) {
        focus = topmost_window();
    }
    dock_invalidate();
    if (focus >= 0) {
        window_invalidate_title(&windows[focus]);
    }
}

static void window_toggle_maximize(int index) {
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) {
        return;
    }
    desktop_window* w = &windows[index];
    if (!w->maximized) {
        w->restore_x = w->x;
        w->restore_y = w->y;
        w->restore_w = w->width;
        w->restore_h = w->height;
        w->x = 6;
        w->y = 6;
        w->width = screen_w - 12;
        w->height = screen_h - DOCK_H - DOCK_BOTTOM - 18;
        w->maximized = 1;
    } else {
        w->x = w->restore_x;
        w->y = w->restore_y;
        w->width = w->restore_w;
        w->height = w->restore_h;
        w->maximized = 0;
    }
    window_invalidate_all(w);
    activate_window(index);
}

static void open_app(app_kind app) {
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (windows[i].used && windows[i].app == app && !windows[i].closing) {
            activate_window(i);
            return;
        }
    }
    int index = -1;
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (!windows[i].used) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        return;
    }
    desktop_window* w = &windows[index];
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->app = app;
    w->z = ++z_counter;
    w->text_scroll = 0;
    w->explorer_selected = -1;
    w->acc_selected = 0;
    w->calc_fresh = 1;
    w->tm_selected = 0;
    w->text[0] = 0;
    w->status[0] = 0;
    w->path[0] = 0;
    w->cwd[0] = '/';
    w->cwd[1] = 0;
    w->find_text[0] = 0;
    default_window_size(app, &w->width, &w->height);
    w->x = 90 + index * 34;
    w->y = 52 + index * 30;
    if (w->x + w->width > screen_w - 8) {
        w->x = screen_w - w->width - 8;
    }
    if (w->y + w->height > screen_h - DOCK_H - DOCK_BOTTOM - 8) {
        w->y = screen_h - DOCK_H - DOCK_BOTTOM - w->height - 8;
    }
    if (w->x < 8) {
        w->x = 8;
    }
    if (w->y < 8) {
        w->y = 8;
    }
    switch (app) {
        case APP_NOTEPAD:
            copy_text(w->path, sizeof(w->path), "/DOC.TXT");
            copy_text(w->title, sizeof(w->title), "Untitled - Notepad");
            copy_text(w->status, sizeof(w->status), "Document ready");
            break;
        case APP_EXPLORER:
            copy_text(w->path, sizeof(w->path), "/");
            copy_text(w->title, sizeof(w->title), "Files");
            refresh_explorer(w);
            break;
        case APP_TASKMGR:
            copy_text(w->title, sizeof(w->title), "Task Manager");
            refresh_processes();
            break;
        case APP_CMD:
            copy_text(w->title, sizeof(w->title), "Terminal");
            copy_text(w->path, sizeof(w->path), "/");
            append_text(
                w->output,
                &w->output_len,
                sizeof(w->output),
                "KGS shell\r\nType a command. Output appears here.\r\n\r\n");
            break;
        case APP_TUI:
            copy_text(w->title, sizeof(w->title), "Terminal session");
            break;
        case APP_CALC:
            copy_text(w->title, sizeof(w->title), "Calculator");
            calc_reset(w);
            break;
        case APP_ACCOUNTS:
            copy_text(w->title, sizeof(w->title), "Accounts");
            load_accounts();
            for (int i = 0; i < account_count; ++i) {
                char current[32];
                current_account_name(current, sizeof(current));
                if (!strcmp(accounts[i].name, current)) {
                    w->acc_selected = i;
                }
            }
            break;
        case APP_INFO:
            copy_text(w->title, sizeof(w->title), "About Kintsugi");
            break;
    }
    focus = index;
    menu_close();
    start_open = 0;
    settings_open = 0;
    ctx_open = 0;
    w->surface = 0;
    w->surface_dirty = 1;
    window_alloc_surface(w);
    window_invalidate_all(w);
    dock_invalidate();
}

static void menu_apply(desktop_window* w, int action) {
    if (!w) {
        return;
    }
    int index = (int)(w - windows);
    switch (action) {
        case ACT_FILE_NEW:
            w->text_len = 0;
            w->text_cursor = 0;
            w->text[0] = 0;
            w->modified = 0;
            copy_text(w->path, sizeof(w->path), "/DOC.TXT");
            copy_text(w->title, sizeof(w->title), "Untitled - Notepad");
            notepad_status(w, "New document");
            window_invalidate_title(w);
            break;
        case ACT_FILE_OPEN:
            notepad_open(w, "/README.TXT");
            break;
        case ACT_FILE_SAVE:
            notepad_save(w);
            break;
        case ACT_FILE_CLOSE:
            window_begin_close(index);
            break;
        case ACT_EDIT_FIND:
            w->find_open = 1;
            w->find_len = 0;
            w->find_text[0] = 0;
            notepad_status(w, "Find: type a query");
            break;
        case ACT_EDIT_FIND_NEXT:
            notepad_find_next(w);
            break;
        case ACT_EDIT_CLEAR:
            w->output_len = 0;
            w->output[0] = 0;
            w->out_scroll = 0;
            window_invalidate_content(w);
            break;
        case ACT_EDIT_DELETE:
            explorer_delete(w);
            break;
        case ACT_FILE_NEWFILE:
            explorer_new(w, 0);
            break;
        case ACT_FILE_NEWDIR:
            explorer_new(w, 1);
            break;
        case ACT_VIEW_UP:
            explorer_up(w);
            break;
        case ACT_VIEW_REFRESH:
            if (w->app == APP_EXPLORER) {
                refresh_explorer(w);
            }
            if (w->app == APP_TASKMGR) {
                refresh_processes();
            }
            window_invalidate_content(w);
            break;
        case ACT_VIEW_SORT:
            w->sort_mode = !w->sort_mode;
            refresh_explorer(w);
            window_invalidate_content(w);
            break;
        case ACT_VIEW_PROCESSES:
            w->tm_tab = 0;
            w->scroll = 0;
            refresh_processes();
            window_invalidate_content(w);
            break;
        case ACT_VIEW_SERVICES:
            w->tm_tab = 1;
            w->scroll = 0;
            refresh_processes();
            window_invalidate_content(w);
            break;
        case ACT_HELP_ABOUT:
            open_app(APP_INFO);
            break;
    }
}

static int menu_action_for_slot(desktop_window* w, int slot) {
    int count = 0;
    const menu_spec* specs = menus_for_app(w->app, &count);
    if (!specs || menu_top < 0 || menu_top >= count) {
        return ACT_NONE;
    }
    const menu_spec* menu = &specs[menu_top];
    int current = 0;
    for (int i = 0; i < menu->count; ++i) {
        if (menu->items[i].separator) {
            ++current;
            continue;
        }
        if (current == slot) {
            return menu->items[i].action;
        }
        ++current;
    }
    return ACT_NONE;
}

static int menu_slot_count(desktop_window* w) {
    int count = 0;
    const menu_spec* specs = menus_for_app(w->app, &count);
    if (!specs || menu_top < 0 || menu_top >= count) {
        return 0;
    }
    return specs[menu_top].count;
}

static void menu_move(int direction) {
    if (menu_window < 0 || menu_window >= MAX_WINDOWS) {
        return;
    }
    desktop_window* w = &windows[menu_window];
    int slots = menu_slot_count(w);
    if (slots < 1) {
        return;
    }
    int next = menu_hover;
    for (int step = 0; step < slots; ++step) {
        next += direction;
        if (next < 0) {
            next = slots - 1;
        }
        if (next >= slots) {
            next = 0;
        }
        int action = menu_action_for_slot(w, next);
        if (action != ACT_NONE) {
            break;
        }
    }
    if (next != menu_hover) {
        menu_hover = next;
        damage_add(menu_panel.x, menu_panel.y, menu_panel.w, menu_panel.h);
    }
}

static void request_logoff(void) {
    logout_confirm = 1;
    start_open = 0;
    settings_open = 0;
    ctx_open = 0;
    menu_close();
    damage_full();
}

static void do_logoff(void) {
    int parent = getppid();
    if (parent > 1) {
        kill_sig(parent, 15);
    }
    running = 0;
}

static void handle_key(int key) {
    if (key == 0) {
        return;
    }
    if (logout_confirm) {
        if (key == 27 || key == 10 || key == 13) {
            logout_confirm = 0;
            damage_full();
        }
        return;
    }
    if (ctx_open) {
        if (key == 27) {
            ctx_open = 0;
            damage_add(0, 0, screen_w, screen_h);
        }
        return;
    }
    if (key == 276) {
        settings_open = !settings_open;
        start_open = 0;
        ctx_open = 0;
        menu_close();
        if (settings_open) {
            settings_tab = 0;
        }
        damage_full();
        return;
    }
    if (settings_open) {
        if (key == 27) {
            settings_open = 0;
            damage_full();
        } else if (key == 9) {
            settings_tab = (settings_tab + 1) % 3;
            damage_full();
        } else if (key == 258 || key == 259) {
            int step = key == 259 ? 1 : -1;
            if (settings_tab == 0) {
                wallpaper_mode = (wallpaper_mode + step + WALL_COUNT) % WALL_COUNT;
                save_desktop_settings();
                background_dirty = 1;
                damage_full();
            } else if (settings_tab == 1) {
                theme_mode = (theme_mode + step + 3) % 3;
                apply_palette();
                save_desktop_settings();
                background_dirty = 1;
                for (int i = 0; i < MAX_WINDOWS; ++i) {
                    if (windows[i].used) {
                        window_invalidate_all(&windows[i]);
                    }
                }
                dock_dirty = 1;
                dock_invalidate();
                damage_full();
            }
        }
        return;
    }
    if (start_open) {
        if (key == 27) {
            start_open = 0;
            damage_full();
            return;
        }
        if (key == 258) {
            if (start_selected % 3 > 0) {
                --start_selected;
            }
            damage_full();
            return;
        }
        if (key == 259) {
            if (start_selected % 3 < 2 && start_selected + 1 < LAUNCH_COUNT) {
                ++start_selected;
            }
            damage_full();
            return;
        }
        if (key == 256) {
            if (start_selected >= 3) {
                start_selected -= 3;
            }
            damage_full();
            return;
        }
        if (key == 257) {
            if (start_selected + 3 < LAUNCH_COUNT) {
                start_selected += 3;
            }
            damage_full();
            return;
        }
        if (key == 10 || key == 13) {
            const launch_entry* entry = &launcher_entries[start_selected];
            start_open = 0;
            if (entry->special == DOCK_SPECIAL_SETTINGS) {
                settings_open = 1;
            } else if (entry->special == DOCK_SPECIAL_LOGOUT) {
                request_logoff();
            } else {
                open_app(entry->app);
            }
            damage_full();
        }
        return;
    }
    if (key == 277) {
        if (menu_window >= 0) {
            menu_close();
        } else if (focus >= 0 && windows[focus].used) {
            menu_open_at(focus, 0);
        }
        return;
    }
    if (menu_window >= 0) {
        if (key == 27) {
            menu_close();
            return;
        }
        if (key == 256) {
            menu_move(-1);
            return;
        }
        if (key == 257) {
            menu_move(1);
            return;
        }
        if (key == 258 || key == 259) {
            desktop_window* w = &windows[menu_window];
            int count = 0;
            menus_for_app(w->app, &count);
            int next = menu_top + (key == 259 ? 1 : -1);
            if (next < 0) {
                next = count - 1;
            }
            if (next >= count) {
                next = 0;
            }
            menu_open_at(menu_window, next);
            return;
        }
        if (key == 10 || key == 13) {
            desktop_window* w = &windows[menu_window];
            int action = menu_action_for_slot(w, menu_hover);
            menu_close();
            if (action != ACT_NONE) {
                menu_apply(w, action);
            }
            return;
        }
    }
    if (key == 23) {
        if (focus >= 0) {
            window_begin_close(focus);
        }
        return;
    }
    if (key == 272) {
        refresh_processes();
        if (focus >= 0 && windows[focus].used) {
            if (windows[focus].app == APP_EXPLORER) {
                refresh_explorer(&windows[focus]);
            }
            window_invalidate_content(&windows[focus]);
        }
        return;
    }
    if (focus < 0 || !windows[focus].used) {
        return;
    }
    desktop_window* w = &windows[focus];
    if (w->app == APP_TUI && w->tui_alive) {
        syscall(KOS_SYS_KEY_INJECT, (u32)w->tui_pid, (u32)key, 0, 0);
        return;
    }
    if (w->app == APP_ACCOUNTS) {
        if (w->admin_mode) {
            if (key == 27) {
                w->admin_mode = 0;
                w->admin_len = 0;
                w->admin_password[0] = 0;
                w->admin_message[0] = 0;
                window_invalidate_content(w);
            } else if (key == 10 || key == 13) {
                account_switch(w);
            } else if (key == 8 && w->admin_len > 0) {
                w->admin_password[--w->admin_len] = 0;
                window_invalidate_content(w);
            } else if (key >= 32 && key < 127 && w->admin_len < 63) {
                w->admin_password[w->admin_len++] = (char)key;
                w->admin_password[w->admin_len] = 0;
                window_invalidate_content(w);
            }
        } else {
            if (key == 256 && w->acc_selected > 0) {
                w->acc_selected--;
            } else if (key == 257 && w->acc_selected + 1 < account_count) {
                w->acc_selected++;
            } else if (key == 10 || key == 13) {
                if (getuid() == 0) {
                    account_switch(w);
                } else {
                    w->admin_mode = 1;
                    w->admin_len = 0;
                    w->admin_password[0] = 0;
                    w->admin_message[0] = 0;
                }
            } else if (key == 27) {
                window_begin_close(focus);
            }
            window_invalidate_content(w);
        }
        return;
    }
    if (w->app == APP_CALC) {
        char text[2] = { 0, 0 };
        if (key >= '0' && key <= '9') {
            text[0] = (char)key;
            calc_press(w, text);
        } else if (key == 10 || key == 13) {
            calc_press(w, "=");
        } else if (key == 27) {
            calc_press(w, "C");
        } else if (key == 8) {
            w->calc_value /= 10;
            calc_show(w);
        } else if (key == '+' || key == '-' || key == '*' || key == '/') {
            text[0] = (char)key;
            calc_press(w, text);
        }
        window_invalidate_content(w);
        return;
    }
    if (w->app == APP_NOTEPAD) {
        if (w->find_open) {
            if (key == 27) {
                w->find_open = 0;
                window_invalidate_content(w);
            } else if (key == 10 || key == 13) {
                notepad_find_next(w);
            } else if (key == 8 && w->find_len > 0) {
                w->find_text[--w->find_len] = 0;
                window_invalidate_content(w);
            } else if (key >= 32 && key < 127 && w->find_len < 63) {
                w->find_text[w->find_len++] = (char)key;
                w->find_text[w->find_len] = 0;
                window_invalidate_content(w);
            }
            return;
        }
        if (key == 6) {
            w->find_open = 1;
            w->find_len = 0;
            w->find_text[0] = 0;
            notepad_status(w, "Find: type a query");
            return;
        }
        if (key == 19) {
            notepad_save(w);
            return;
        }
        if (key == 15) {
            notepad_open(w, "/README.TXT");
            return;
        }
        if (key == 14) {
            menu_apply(w, ACT_FILE_NEW);
            return;
        }
        if (key == 8) {
            notepad_backspace(w);
            return;
        }
        if (key == 262) {
            notepad_delete(w);
            return;
        }
        if (key == 258 && w->text_cursor > 0) {
            --w->text_cursor;
            window_invalidate_content(w);
            return;
        }
        if (key == 259 && w->text_cursor < w->text_len) {
            ++w->text_cursor;
            window_invalidate_content(w);
            return;
        }
        if (key == 260) {
            while (w->text_cursor > 0 && w->text[w->text_cursor - 1] != '\n') {
                --w->text_cursor;
            }
            window_invalidate_content(w);
            return;
        }
        if (key == 261) {
            while (w->text_cursor < w->text_len && w->text[w->text_cursor] != '\n') {
                ++w->text_cursor;
            }
            window_invalidate_content(w);
            return;
        }
        if (key == 256) {
            notepad_move_vertical(w, -1);
            return;
        }
        if (key == 257) {
            notepad_move_vertical(w, 1);
            return;
        }
        if (key == 10 || key == 13) {
            notepad_insert(w, "\r\n", 2);
            return;
        }
        if (key >= 32 && key < 127) {
            char text[2] = { (char)key, 0 };
            notepad_insert(w, text, 1);
        }
        return;
    }
    if (w->app == APP_CMD) {
        if (key == 12) {
            w->output_len = 0;
            w->output[0] = 0;
            w->out_scroll = 0;
            window_invalidate_content(w);
            return;
        }
        if (w->cmd_pid) {
            return;
        }
        if (key == 256 && w->history_count) {
            if (w->history_pos <= 0) {
                w->history_pos = w->history_count - 1;
            } else {
                --w->history_pos;
            }
            copy_text(w->command, sizeof(w->command), w->history[w->history_pos]);
            window_invalidate_content(w);
            return;
        }
        if (key == 257 && w->history_count) {
            if (w->history_pos + 1 < w->history_count) {
                ++w->history_pos;
                copy_text(w->command, sizeof(w->command), w->history[w->history_pos]);
            } else {
                w->history_pos = w->history_count;
                w->command[0] = 0;
            }
            window_invalidate_content(w);
            return;
        }
        if (key == 10 || key == 13) {
            char line[192];
            copy_text(line, sizeof(line), w->command);
            w->command[0] = 0;
            start_cmd(w, line);
            window_invalidate_content(w);
        } else if (key == 8 && w->command[0]) {
            w->command[(int)strlen(w->command) - 1] = 0;
            window_invalidate_content(w);
        } else if (key >= 32 && key < 127 && strlen(w->command) + 1 < sizeof(w->command)) {
            int n = (int)strlen(w->command);
            w->command[n] = (char)key;
            w->command[n + 1] = 0;
            window_invalidate_content(w);
        }
        return;
    }
    if (w->app == APP_EXPLORER) {
        if (key == 256 && w->explorer_count) {
            if (w->explorer_selected > 0) {
                --w->explorer_selected;
            } else {
                w->explorer_selected = 0;
            }
            window_invalidate_content(w);
        } else if (key == 257 && w->explorer_count) {
            if (w->explorer_selected + 1 < w->explorer_count) {
                ++w->explorer_selected;
            }
            window_invalidate_content(w);
        } else if (key == 10 || key == 13) {
            explorer_enter(w, w->explorer_selected);
        } else if (key == 8) {
            explorer_up(w);
        } else if (key == 262) {
            w->delete_armed = 1;
            copy_text(w->status, sizeof(w->status), "Confirm deletion");
            window_invalidate_content(w);
        } else if (key == 's' || key == 'S') {
            w->sort_mode = !w->sort_mode;
            refresh_explorer(w);
            window_invalidate_content(w);
        }
        return;
    }
    if (w->app == APP_TASKMGR) {
        if (key == 9) {
            w->tm_tab = !w->tm_tab;
            w->scroll = 0;
            refresh_processes();
            window_invalidate_content(w);
        } else if (key == 256 && w->tm_selected > 0) {
            --w->tm_selected;
            window_invalidate_content(w);
        } else if (key == 257) {
            int limit = w->tm_tab == 0 ? process_count : SERVICES;
            if (w->tm_selected + 1 < limit) {
                ++w->tm_selected;
            }
            window_invalidate_content(w);
        }
    }
}

static void draw_clock(gfx_surface* s) {
    int width = gfx_text_small_width(clock_text);
    int x = screen_w - width - 26;
    gfx_round_rect(s, x, 12, width + 16, 20, 6, C_LACQUER_2);
    gfx_round_frame(s, x, 12, width + 16, 20, 6, accent_dim);
    gfx_text_small(s, x + 8, 18, clock_text, C_WASHI_2, 0);
}

static int window_at(int mx, int my) {
    int best = -1, best_z = -1;
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        desktop_window* w = &windows[i];
        if (!window_visible(w)) {
            continue;
        }
        if (mx >= win_vx(w) && mx < win_vx(w) + w->width && my >= win_vy(w) && my < win_vy(w) + w->height) {
            if (w->z > best_z) {
                best_z = w->z;
                best = i;
            }
        }
    }
    return best;
}

static int window_control_at(desktop_window* w, int mx, int my) {
    for (int c = 0; c < 3; ++c) {
        kgs_rect r = window_control_rect(w, c);
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
            return c;
        }
    }
    return -1;
}

static int double_click(int id) {
    int result = (int)frame_no - last_click_frame < 32 && last_click_window == id;
    last_click_frame = (int)frame_no;
    last_click_window = id;
    return result;
}

static void scroll_focus(int wheel) {
    if (wheel == 0 || focus < 0 || !windows[focus].used) {
        return;
    }
    desktop_window* w = &windows[focus];
    if (w->app == APP_EXPLORER) {
        w->scroll -= wheel;
        if (w->scroll < 0) {
            w->scroll = 0;
        }
        int visible = (w->height - header_h(w) - 1 - 58 - 26) / 30;
        int maximum = w->explorer_count - visible;
        if (maximum < 0) {
            maximum = 0;
        }
        if (w->scroll > maximum) {
            w->scroll = maximum;
        }
    } else if (w->app == APP_CMD) {
        w->out_scroll += wheel;
        if (w->out_scroll < 0) {
            w->out_scroll = 0;
        }
        if (w->out_scroll > 200) {
            w->out_scroll = 200;
        }
    } else if (w->app == APP_NOTEPAD) {
        w->text_scroll -= wheel;
        if (w->text_scroll < 0) {
            w->text_scroll = 0;
        }
    } else if (w->app == APP_TASKMGR) {
        w->scroll -= wheel;
        if (w->scroll < 0) {
            w->scroll = 0;
        }
    }
    window_invalidate_content(w);
}

static void dock_action(int index) {
    if (index < 0 || index >= DOCK_COUNT) {
        return;
    }
    const dock_entry* entry = &dock_entries[index];
    if (entry->special == DOCK_SPECIAL_LAUNCH) {
        start_open = !start_open;
        settings_open = 0;
        ctx_open = 0;
        menu_close();
        damage_full();
    } else if (entry->special == DOCK_SPECIAL_SETTINGS) {
        settings_open = !settings_open;
        start_open = 0;
        ctx_open = 0;
        menu_close();
        if (settings_open) {
            settings_tab = 0;
        }
        damage_full();
    } else if (entry->special == DOCK_SPECIAL_LOGOUT) {
        request_logoff();
    } else {
        open_app(entry->app);
    }
}

static void launch_open(int index) {
    if (index < 0 || index >= LAUNCH_COUNT) {
        return;
    }
    const launch_entry* entry = &launcher_entries[index];
    start_open = 0;
    if (entry->special == DOCK_SPECIAL_SETTINGS) {
        settings_open = 1;
    } else if (entry->special == DOCK_SPECIAL_LOGOUT) {
        request_logoff();
    } else {
        open_app(entry->app);
    }
    damage_full();
}

static int settings_click(int mx, int my) {
    kgs_rect panel = settings_rect();
    if (!(mx >= panel.x && mx < panel.x + panel.w && my >= panel.y && my < panel.y + panel.h)) {
        settings_open = 0;
        damage_full();
        return 1;
    }
    kgs_rect close = settings_close_rect();
    if (mx >= close.x && mx < close.x + close.w && my >= close.y && my < close.y + close.h) {
        settings_open = 0;
        damage_full();
        return 1;
    }
    for (int i = 0; i < 3; ++i) {
        kgs_rect r = settings_nav_rect(i);
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
            settings_tab = i;
            damage_full();
            return 1;
        }
    }
    if (settings_tab == 0) {
        for (int i = 0; i < WALL_COUNT; ++i) {
            kgs_rect r = settings_wall_rect(i);
            if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
                wallpaper_mode = i;
                save_desktop_settings();
                background_dirty = 1;
                damage_full();
                return 1;
            }
        }
    } else if (settings_tab == 1) {
        for (int i = 0; i < 3; ++i) {
            kgs_rect r = settings_theme_rect(i);
            if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
                theme_mode = i;
                apply_palette();
                save_desktop_settings();
                background_dirty = 1;
                for (int n = 0; n < MAX_WINDOWS; ++n) {
                    if (windows[n].used) {
                        window_invalidate_all(&windows[n]);
                    }
                }
                dock_dirty = 1;
                dock_invalidate();
                damage_full();
                return 1;
            }
        }
    }
    return 1;
}

static int launcher_click(int mx, int my) {
    kgs_rect panel = launcher_rect();
    if (!(mx >= panel.x && mx < panel.x + panel.w && my >= panel.y && my < panel.y + panel.h)) {
        start_open = 0;
        damage_full();
        return 1;
    }
    int hit = launcher_hit(mx, my);
    if (hit >= 0) {
        start_selected = hit;
        launch_open(hit);
    }
    return 1;
}

static void context_execute(int action) {
    int target = ctx_target;
    ctx_open = 0;
    if (action == CTX_TERMINAL) {
        open_app(APP_CMD);
    } else if (action == CTX_SETTINGS) {
        settings_open = 1;
        settings_tab = 0;
    } else if (action == CTX_WALLPAPER) {
        settings_open = 1;
        settings_tab = 0;
    } else if (action == CTX_LOGOUT) {
        request_logoff();
    } else if (target >= 0 && target < MAX_WINDOWS && windows[target].used) {
        if (action == CTX_CLOSE) {
            window_begin_close(target);
        } else if (action == CTX_MINIMIZE) {
            window_minimize(target);
        } else if (action == CTX_MAXIMIZE) {
            window_toggle_maximize(target);
        } else if (action == CTX_RAISE) {
            activate_window(target);
        }
    }
    damage_full();
}

static int context_click(int mx, int my) {
    if (!ctx_open) {
        return 0;
    }
    int hit = context_item_at(mx, my);
    if (hit >= 0) {
        context_execute(context_action(hit, ctx_target));
        return 1;
    }
    ctx_open = 0;
    damage_full();
    return 1;
}

static void click_window_content(desktop_window* w, int mx, int my) {
    int lx = mx - win_vx(w), ly = my - win_vy(w);
    int hh = header_h(w);
    if (w->app == APP_NOTEPAD) {
        if (w->find_open && lx >= w->width - 44 && ly >= hh + 2 && ly < hh + 32) {
            w->find_open = 0;
            window_invalidate_content(w);
            return;
        }
        int x = 0, y = 0, cols = 0, rows = 0;
        notepad_text_layout(w, &x, &y, &cols, &rows);
        if (ly >= y) {
            w->text_cursor = notepad_index_at(w, lx, ly);
            window_invalidate_content(w);
        }
    } else if (w->app == APP_EXPLORER) {
        if (lx >= 10 && lx < 60 && ly >= hh + 6 && ly < hh + 30) {
            explorer_up(w);
            return;
        }
        int row = explorer_row_at(w, ly);
        if (row >= 0) {
            w->explorer_selected = row;
            w->delete_armed = 0;
            copy_text(w->status, sizeof(w->status), "");
            window_invalidate_content(w);
            if (double_click(2000 + (int)(w - windows) * 64 + row)) {
                explorer_enter(w, row);
            }
        }
    } else if (w->app == APP_CALC) {
        int button = calc_button_at(w, lx, ly);
        if (button >= 0) {
            calc_press(w, calc_labels[button / 4][button % 4]);
            window_invalidate_content(w);
        }
    } else if (w->app == APP_TASKMGR) {
        for (int i = 0; i < 2; ++i) {
            int x = 15 + i * 118;
            if (lx >= x && lx < x + 108 && ly >= hh + 10 && ly < hh + 40) {
                w->tm_tab = i;
                w->scroll = 0;
                refresh_processes();
                window_invalidate_content(w);
                return;
            }
        }
        int row = tm_row_at(w, ly);
        if (row >= 0) {
            w->tm_selected = row;
            window_invalidate_content(w);
        }
    } else if (w->app == APP_ACCOUNTS) {
        if (w->admin_mode) {
            kgs_rect ok = accounts_admin_ok(w);
            if (lx >= ok.x && lx < ok.x + ok.w && ly >= ok.y && ly < ok.y + ok.h) {
                account_switch(w);
                return;
            }
            int pw = 340, ph = 186;
            int px = (w->width - pw) / 2, py = (w->height - ph) / 2;
            if (lx < px || lx >= px + pw || ly < py || ly >= py + ph) {
                w->admin_mode = 0;
                w->admin_len = 0;
                w->admin_password[0] = 0;
                w->admin_message[0] = 0;
                window_invalidate_content(w);
            }
            return;
        }
        int row = accounts_row_at(w, ly);
        if (row >= 0) {
            w->acc_selected = row;
            window_invalidate_content(w);
            if (double_click(3000 + (int)(w - windows) * 16 + row)) {
                if (getuid() == 0) {
                    account_switch(w);
                } else {
                    w->admin_mode = 1;
                    w->admin_len = 0;
                    w->admin_password[0] = 0;
                    w->admin_message[0] = 0;
                    window_invalidate_content(w);
                }
            }
        }
    }
}

static void click_window(int index, int mx, int my) {
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) {
        return;
    }
    desktop_window* w = &windows[index];
    int lx = mx - win_vx(w), ly = my - win_vy(w);
    int control = window_control_at(w, mx, my);
    if (control >= 0) {
        activate_window(index);
        if (control == 0) {
            window_minimize(index);
        } else if (control == 1) {
            window_toggle_maximize(index);
        } else {
            window_begin_close(index);
        }
        return;
    }
    if (ly < TITLE_H) {
        activate_window(index);
        if (!w->maximized) {
            drag_window = index;
            drag_x = lx;
            drag_y = ly;
            menu_close();
        }
        return;
    }
    if (header_h(w) > TITLE_H) {
        int top = 0;
        if (menu_top_at(w, lx, ly, &top)) {
            activate_window(index);
            menu_open_at(index, top);
            return;
        }
    }
    activate_window(index);
    click_window_content(w, mx, my);
}

static void drag_update(int mx, int my) {
    if (drag_window < 0 || drag_window >= MAX_WINDOWS || !windows[drag_window].used) {
        drag_window = -1;
        return;
    }
    desktop_window* w = &windows[drag_window];
    int nx = mx - drag_x, ny = my - drag_y;
    if (nx < 4) {
        nx = 4;
    }
    if (ny < 4) {
        ny = 4;
    }
    if (nx + w->width > screen_w - 4) {
        nx = screen_w - w->width - 4;
    }
    if (ny + w->height > screen_h - DOCK_H - DOCK_BOTTOM - 4) {
        ny = screen_h - DOCK_H - DOCK_BOTTOM - w->height - 4;
    }
    if (nx == w->x && ny == w->y) {
        return;
    }
    damage_add(win_vx(w) - SHADOW, win_vy(w) - SHADOW, w->width + SHADOW * 2, w->height + SHADOW * 2);
    w->x = nx;
    w->y = ny;
    damage_add(win_vx(w) - SHADOW, win_vy(w) - SHADOW, w->width + SHADOW * 2, w->height + SHADOW * 2);
}

static void handle_press(int mx, int my) {
    if (logout_confirm) {
        for (int i = 0; i < 2; ++i) {
            kgs_rect r = logout_button_rect(i);
            if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
                logout_confirm = 0;
                logout_hover = -1;
                if (i == 1) {
                    do_logoff();
                } else {
                    damage_full();
                }
                return;
            }
        }
        return;
    }
    if (settings_open) {
        settings_click(mx, my);
        return;
    }
    if (start_open) {
        launcher_click(mx, my);
        return;
    }
    if (ctx_open) {
        context_click(mx, my);
        return;
    }
    if (menu_window >= 0) {
        kgs_rect panel = menu_panel;
        if (mx >= panel.x && mx < panel.x + panel.w && my >= panel.y && my < panel.y + panel.h) {
            for (int i = 0; i < menu_item_count; ++i) {
                kgs_rect r = menu_items[i];
                if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
                    int action = menu_action_for_slot(&windows[menu_window], i);
                    desktop_window* target = &windows[menu_window];
                    menu_close();
                    if (action != ACT_NONE) {
                        menu_apply(target, action);
                    }
                    return;
                }
            }
            return;
        }
        int wi = window_at(mx, my);
        if (wi >= 0) {
            int top = 0;
            if (menu_top_at(&windows[wi], mx - win_vx(&windows[wi]), my - win_vy(&windows[wi]), &top)) {
                menu_open_at(wi, top);
                return;
            }
        }
        menu_close();
    }
    kgs_rect dock = dock_rect();
    if (mx >= dock.x && mx < dock.x + dock.w && my >= dock.y && my < dock.y + dock.h) {
        int hit = dock_hit(mx, my);
        if (hit >= 0) {
            dock_action(hit);
        }
        return;
    }
    int wi = window_at(mx, my);
    if (wi < 0) {
        int icon = desktop_icon_at(mx, my);
        if (icon >= 0) {
            if (double_click(100 + icon)) {
                if (icon == 0) {
                    open_app(APP_EXPLORER);
                } else if (icon == 1) {
                    open_app(APP_NOTEPAD);
                    if (focus >= 0 && windows[focus].app == APP_NOTEPAD) {
                        notepad_open(&windows[focus], "/README.TXT");
                    }
                } else if (icon == 2) {
                    open_app(APP_CMD);
                } else {
                    settings_open = 1;
                    settings_tab = 0;
                    damage_full();
                }
            } else {
                damage_add(
                    desktop_icon_rect(icon).x,
                    desktop_icon_rect(icon).y,
                    desktop_icon_rect(icon).w,
                    desktop_icon_rect(icon).h);
            }
            return;
        }
        focus = -1;
        damage_full();
        return;
    }
    click_window(wi, mx, my);
}

static void handle_right_press(int mx, int my) {
    int wi = window_at(mx, my);
    ctx_target = wi;
    ctx_x = mx;
    ctx_y = my;
    ctx_hover = -1;
    ctx_open = 1;
    start_open = 0;
    settings_open = 0;
    logout_confirm = 0;
    menu_close();
    damage_full();
}

static void update_hover(int mx, int my) {
    int blocked = overlay_is_open() || menu_window >= 0;
    int old_dock = dock_hover;
    dock_hover = -1;
    if (!blocked) {
        kgs_rect dock = dock_rect();
        if (mx >= dock.x && mx < dock.x + dock.w && my >= dock.y && my < dock.y + dock.h) {
            dock_hover = dock_hit(mx, my);
        }
    }
    if (dock_hover != old_dock) {
        dock_invalidate();
    }
    int old_icon = hover_icon;
    hover_icon = -1;
    if (!blocked && window_at(mx, my) < 0) {
        hover_icon = desktop_icon_at(mx, my);
    }
    if (hover_icon != old_icon) {
        if (old_icon >= 0) {
            kgs_rect r = desktop_icon_rect(old_icon);
            damage_add(r.x, r.y, r.w, r.h);
        }
        if (hover_icon >= 0) {
            kgs_rect r = desktop_icon_rect(hover_icon);
            damage_add(r.x, r.y, r.w, r.h);
        }
    }
    int old_hover_window = hover_window, old_hover_control = hover_control;
    hover_window = -1;
    hover_control = -1;
    if (!blocked) {
        int wi = window_at(mx, my);
        if (wi >= 0) {
            desktop_window* w = &windows[wi];
            int ly = my - win_vy(w);
            int control = window_control_at(w, mx, my);
            if (ly < TITLE_H && control >= 0) {
                hover_window = wi;
                hover_control = control;
            }
        }
    }
    if (hover_window != old_hover_window || hover_control != old_hover_control) {
        if (old_hover_window >= 0 && windows[old_hover_window].used) {
            window_invalidate_title(&windows[old_hover_window]);
        }
        if (hover_window >= 0) {
            window_invalidate_title(&windows[hover_window]);
        }
    }
    int old_mw = hover_menu_window, old_mt = hover_menu_top;
    hover_menu_window = -1;
    hover_menu_top = -1;
    if (!blocked) {
        int wi = window_at(mx, my);
        if (wi >= 0) {
            int top = 0;
            if (menu_top_at(&windows[wi], mx - win_vx(&windows[wi]), my - win_vy(&windows[wi]), &top)) {
                hover_menu_window = wi;
                hover_menu_top = top;
            }
        }
    }
    if (hover_menu_window != old_mw || hover_menu_top != old_mt) {
        if (old_mw >= 0 && windows[old_mw].used) {
            window_invalidate_menu(&windows[old_mw]);
        }
        if (hover_menu_window >= 0) {
            window_invalidate_menu(&windows[hover_menu_window]);
        }
    }
    if (menu_window >= 0) {
        int old = menu_hover;
        menu_hover = -1;
        for (int i = 0; i < menu_item_count; ++i) {
            kgs_rect r = menu_items[i];
            if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
                menu_hover = i;
                break;
            }
        }
        if (menu_hover != old) {
            damage_add(menu_panel.x, menu_panel.y, menu_panel.w, menu_panel.h);
        }
    }
    if (start_open) {
        int old = launcher_hover;
        launcher_hover = launcher_hit(mx, my);
        if (launcher_hover != old) {
            kgs_rect p = launcher_rect();
            damage_add(p.x, p.y, p.w, p.h);
        }
    }
    if (ctx_open) {
        int old = ctx_hover;
        ctx_hover = context_item_at(mx, my);
        if (ctx_hover != old) {
            kgs_rect p = context_rect();
            damage_add(p.x, p.y, p.w, p.h);
        }
    }
    if (logout_confirm) {
        int old = logout_hover;
        logout_hover = -1;
        for (int i = 0; i < 2; ++i) {
            kgs_rect r = logout_button_rect(i);
            if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h) {
                logout_hover = i;
            }
        }
        if (logout_hover != old) {
            kgs_rect p = logout_rect();
            damage_add(p.x, p.y, p.w, p.h);
        }
    }
}

static void poll_tui_window(desktop_window* w) {
    if (!w || !w->tui_alive || !w->tui_pid) {
        return;
    }
    int status = 0;
    if (waitpid(w->tui_pid, &status, WNOHANG) == w->tui_pid) {
        w->tui_alive = 0;
        window_invalidate_content(w);
        return;
    }
    syscall(KOS_SYS_TUI_ATTACH, (u32)w->tui_pid, 0, 0, 0);
    syscall(KOS_SYS_TUI_READ, (u32)w->tui, 0, 0, 0);
    window_invalidate_content(w);
}

static void poll_tui_request(void) {
    char name[32];
    if (read_text_file("/tmp/TUI2KGS.REQ", name, sizeof(name)) <= 0) {
        return;
    }
    syscall(11, (u32) "/tmp/TUI2KGS.REQ", 1, 0, 0);
    for (int i = 0; name[i]; ++i) {
        if (name[i] == '\r' || name[i] == '\n' || name[i] == ' ' || name[i] == '\t') {
            name[i] = 0;
            break;
        }
    }
    if (!name[0]) {
        return;
    }
    open_app(APP_TUI);
    if (focus < 0 || !windows[focus].used || windows[focus].app != APP_TUI) {
        return;
    }
    desktop_window* w = &windows[focus];
    copy_text(w->title, sizeof(w->title), name);
    window_invalidate_title(w);
    start_tui_window(w, name);
    window_invalidate_content(w);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    syscall(KOS_SYS_GFX_MODE, 1, 0, 0, 0);
    kos_gfx_info info;
    if (gfx_screen_info(&info) || info.width < 320 || info.height < 240) {
        return 1;
    }
    screen_w = (int)info.width;
    screen_h = (int)info.height;
    load_desktop_settings();
    apply_palette();
    frame = gfx_surface_create(screen_w, screen_h);
    background = gfx_surface_create(screen_w, screen_h);
    if (!frame || !background) {
        if (frame) {
            gfx_surface_destroy(frame);
        }
        if (background) {
            gfx_surface_destroy(background);
        }
        gfx_exit_to_terminal();
        return 1;
    }
    for (int i = 0; i < WALL_IMAGES; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "/images/T_%s.PPM", wall_files[i]);
        wall_thumbs[i] = gfx_image_load(path);
        if (!wall_thumbs[i]) {
            snprintf(path, sizeof(path), "/IMAGES/T_%s.PPM", wall_files[i]);
            wall_thumbs[i] = gfx_image_load(path);
        }
    }
    rebuild_background();
    open_app(APP_NOTEPAD);
    open_app(APP_CMD);
    kos_mouse mouse;
    syscall(KOS_SYS_MOUSE, (u32)&mouse, 0, 0, 0);
    cursor_x = clamp_int(mouse.x, 0, screen_w - 1);
    cursor_y = clamp_int(mouse.y, 0, screen_h - 1);
    int old_buttons = (int)mouse.buttons;
    unsigned last_second = 0;
    damage_full();
    while (running) {
        ++frame_no;
        syscall(KOS_SYS_MOUSE, (u32)&mouse, 0, 0, 0);
        if (mouse.wheel) {
            scroll_focus(mouse.wheel);
        }
        int mx = clamp_int(mouse.x, 0, screen_w - 1);
        int my = clamp_int(mouse.y, 0, screen_h - 1);
        if (mx != cursor_x || my != cursor_y) {
            cursor_restore();
            cursor_x = mx;
            cursor_y = my;
        }
        int left = (mouse.buttons & 1) != 0;
        int right = (mouse.buttons & 2) != 0;
        int pressed = left && !(old_buttons & 1);
        int released = !left && (old_buttons & 1);
        int right_pressed = right && !(old_buttons & 2);
        old_buttons = (int)mouse.buttons;
        if (pressed) {
            handle_press(cursor_x, cursor_y);
        } else if (released) {
            drag_window = -1;
        } else if (left && drag_window >= 0) {
            drag_update(cursor_x, cursor_y);
        }
        if (right_pressed) {
            handle_right_press(cursor_x, cursor_y);
        }
        for (int i = 0; i < 4; ++i) {
            int key = syscall(8, 0, 0, 0, 0);
            if (!key) {
                break;
            }
            handle_key(key);
        }
        if ((frame_no % 10) == 0) {
            poll_tui_request();
        }
        if ((frame_no % 3) == 0) {
            for (int i = 0; i < MAX_WINDOWS; ++i) {
                if (windows[i].used && windows[i].app == APP_CMD) {
                    poll_cmd_window(&windows[i]);
                }
            }
        }
        if ((frame_no % 2) == 0 && focus >= 0 && windows[focus].used && windows[focus].app == APP_TUI) {
            poll_tui_window(&windows[focus]);
        }
        if ((frame_no % 100) == 0) {
            refresh_processes();
        }
        unsigned now = kos_rtc();
        if (now != last_second) {
            last_second = now;
            char next[12];
            snprintf(next, sizeof(next), "%02u:%02u", (now >> 16) & 31, (now >> 8) & 63);
            if (strcmp(next, clock_text)) {
                copy_text(clock_text, sizeof(clock_text), next);
                damage_add(screen_w - 90, 8, 78, 28);
            }
        }
        update_hover(cursor_x, cursor_y);
        if (damage_count) {
            if (cursor_shown) {
                cursor_restore();
            }
            int count = damage_count;
            for (int i = 0; i < count; ++i) {
                compose_rect(damage[i]);
            }
            cursor_draw();
            present_damage();
        }
        if (background_dirty) {
            background_dirty = 0;
            rebuild_background();
        }
        syscall(KOS_SYS_SLEEP, 10, 0, 0, 0);
    }
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (windows[i].surface) {
            gfx_surface_destroy(windows[i].surface);
        }
    }
    for (int i = 0; i < WALL_IMAGES; ++i) {
        if (wall_thumbs[i]) {
            gfx_surface_destroy(wall_thumbs[i]);
        }
    }
    if (dock_surface) {
        gfx_surface_destroy(dock_surface);
    }
    if (frame) {
        gfx_surface_destroy(frame);
    }
    if (background) {
        gfx_surface_destroy(background);
    }
    gfx_exit_to_terminal();
    return 0;
}
