#include "../shared/text.h"
#include "authabi.h"
#include "errors.h"
#include "gfx.h"
#include "sysabi.h"
#include "tuiabi.h"

/* Foreground for surfaces filled with the theme face. A dark theme has a pale
 * text colour, so hardcoded black would become unreadable there. */
#define GUI_INK (gui_theme.text)
/* KGUI - pixel window manager, Win95-like desktop and three graphic apps:
 * KGFM (files), KGED (editor), KGTERM (terminal). */

#define MAX_WINDOWS 12
#define MENUBAR_HEIGHT 24
#define DOCK_HEIGHT 64
#define TASKBAR_HEIGHT DOCK_HEIGHT
#define TITLE_HEIGHT 24
#define STATUS_HEIGHT 20
#define MAX_RESULTS 24
#define TRAY_WIDTH 300
/* NeXTSTEP places the three window controls at the leading (left) edge. */
#define TITLE_CLOSE_X 10
#define TITLE_MIN_X 28
#define TITLE_ZOOM_X 46
#define TITLE_BUTTON_Y 8
#define TITLE_BUTTON_SIZE 13
#define NOTE_CAPACITY 4096
#define TERM_ROWS 48
#define TERM_COLS 96
#define MAX_PROCESS_ROWS 16
#define POLL_INTERVAL 5
#define WALLPAPER_COUNT 8
#define DOCK_SLOT 50
#define DOCK_TILE 44
#define DOCK_REFLECTION 9
/* Title-bar buttons, window-relative. Keep these in sync with gfx_titlebar(),
 * which draws at (2,2) with width (w->width - 4). */
#define TITLE_BUTTON_W TITLE_BUTTON_SIZE
/* The arrow tip is exactly (0,0): hit testing must not be offset from the
 * pixels the user sees. */
#define GUI_CURSOR_HIT_MARGIN 0

static int zvalid(int index) {
    return index >= 0 && index < MAX_WINDOWS;
}

typedef struct {
    int used, x, y, width, height;
    int saved_x, saved_y, saved_width, saved_height;
    int minimized, maximized;
    int anim_open, anim_progress; /* open animation: scale 0.75 -> 1.0 */
    int anim_close; /* closing animation: scale 1.0 -> 0.75 */
    char title[48];
    gfx_surface* surface;
    int kind; /* 0 KGFM, 1 KGED, 2 KGTERM, 3 About, 4 Notepad */
    /* KGFM */
    char path[160];
    kos_long_dirent entries[80];
    int entry_count, selected, top;
    char shelf[8][160], shelf_label[8][16];
    int shelf_count, shelf_selected;
    /* KGED */
    gfx_surface* canvas;
    int tool;
    u32 color;
    int drawing, last_paint_x, last_paint_y;
    /* KGTERM - in-window shell */
    char output[TERM_ROWS][TERM_COLS + 1];
    u32 output_color[TERM_ROWS];
    int out_count, out_top;
    /* Partially received line: program output may arrive in several reads. */
    char pending[TERM_COLS + 1];
    int pending_length;
    u32 pending_ink;
    char input[128];
    int input_length;
    char history[16][120];
    int history_count, history_pos;
    /* Notepad and code editor */
    char text[NOTE_CAPACITY];
    int text_length;
    int text_top;
    int text_cursor; /* byte index of the insertion point */
    char file_path[160];
    /* Administration window */
    int admin_field;
    char admin_password[64];
    char admin_command[128];
    char admin_output[256];
    /* KSystem - task and service manager */
    int sys_tab, sys_selected;
    /* Settings document */
    int settings_tab;
} gui_window;

static gui_window windows[MAX_WINDOWS];
static int zorder[MAX_WINDOWS] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static int window_count;
static u32 desktop_color = GFX_RGB(0, 128, 128);
/* Settings document and wallpaper engine. */
static gfx_surface* wallpaper_surface;
static int wallpaper_kind, wallpaper_color_a, wallpaper_color_b, wallpaper_scale = 32;
static int dock_size = 34, dock_autohide;
static int dock_hover_key = -1, dock_mag_key = -1, dock_mag;
/* Launch bounce: the Dock icon of a freshly opened window hops once. */
static int dock_bounce_key = -1, dock_bounce_frame;

static int dock_bounce_offset(int kind) {
    static const int curve[10] = { 0, -3, -6, -8, -9, -8, -6, -3, 0, 0 };
    if (dock_bounce_frame >= 10 || kind != dock_bounce_key) {
        return 0;
    }
    return curve[dock_bounce_frame];
}

static int volume_master = 70, volume_music = 70, volume_effects = 70;
static const char* const wallpaper_names[WALLPAPER_COUNT] = { "Solid", "Grid",    "Diagonal", "Checker",
                                                              "Dots",  "Stripes", "Weave",    "Ripple" };
static int gui_language; /* 0 English, 1 Russian */
static char gui_toast[64];
static int gui_toast_until;
static char settings_users[8][32];
static int settings_user_count;
static int context_open, context_x, context_y, context_window, fm_action, context_kind;
static char context_items[10][32];
static int context_count, context_hover = -1;
/* Rectangle of the last composited overlay. It must be invalidated when the
 * overlay closes or moves, otherwise its pixels survive the next partial
 * repaint (the classic "leftover menu pieces" artifact). */
static gfx_dirty overlay_prev = { 0, 0, 0, 0, 0 };
/* Teardown is deferred until compose has finished walking zorder: destroying a
 * window inside that walk corrupts the iteration and can skip a redraw. */
static int pending_close[MAX_WINDOWS], pending_close_count;
static int global_menu_column = -1;
static gfx_surface* desktop;
static int screen_width, screen_height;
static int focused = -1;
static int menu; /* 0 none, 1 Start, 2 Programs, 3 Search, 4 Run, 5 Help */
static char dialog_input[160];
static int dialog_length;
static char search_results[MAX_RESULTS][160];
static int search_count;
static int dragging, resizing, drag_dx, drag_dy;
/* During a drag, drag_move() accumulates its rectangles here instead of
 * presenting them immediately; the frame loop presents them once. */
static int gui_defer_present;
static gfx_dirty gui_deferred_dirty = { 0, 0, 0, 0, 0 };
/* compose() normally presents its damage at the end. During a window drag the
 * dragged window is painted on top of the freshly composed scene first, so the
 * caller holds the present and issues exactly one blit for the whole frame. */
static int compose_hold_present;
static int dialog_window_index = -1;
/* Set when the focused window moved through the keyboard: the old position
 * must be repainted, so the frame cannot use a single-window dirty rect. */
static int gui_keyboard_move;
static kos_mouse gui_mouse;
static unsigned previous_buttons;
static int program_category = -1;
static int external_focus = -1;
static int last_click_index = -1, last_click_window = -1;
static u32 last_click_tick, gui_frame;
/* A TUI child renders its 80x25 presentation into the active KGTERM window. */
static int tui_child_pid = -1;
static gui_window* tui_window;
static ktui_cell tui_cells[25][80];
static int tui_saved_x, tui_saved_y, tui_saved_w, tui_saved_h;
static gui_window* paint_window;
static int paint_dirty;
/* Non-blocking CLI child: the GUI keeps repainting while a program runs. */
static int cli_child_pid = -1, cli_fd = -1, cli_frames;
static gui_window* cli_window;
static int drag_index = -1;
static int keyboard_resize;
static int last_title_click = -1;
static u32 last_title_tick;
/* Cached external-client surfaces: allocating one per composited frame made
 * pointer movement noticeably stutter. */
static gfx_surface* external_surface[8];
/* The kernel publishes a generation counter for its window list. Re-reading
 * the whole list every frame costs a syscall and a copy; the cache only
 * refreshes when a client actually changes something. */
static kos_gui_window_info external_cache[8];
static int external_cache_count;
static u32 external_cache_gen = 0xffffffffu;
/* Resource monitor samples. */
static u32 monitor_cpu, monitor_previous_ticks;
static int monitor_frame;
/* Task manager snapshot, refreshed a few times per second rather than per frame. */
static kos_process_info sys_processes[MAX_PROCESS_ROWS];
static int sys_process_count, sys_refresh_frame;
static u32 sys_service_pids[8];

static int external_sync(void) {
    u32 gen = (u32)syscall(KOS_SYS_GFX_WINDOW_GEN, 0, 0, 0, 0);
    if (gen != external_cache_gen) {
        external_cache_gen = gen;
        int count = gfx_window_list(external_cache, 8);
        external_cache_count = count > 0 ? (count > 8 ? 8 : count) : 0;
    }
    return external_cache_count;
}

static int external_locate(int id, kos_gui_window_info* out) {
    kos_gui_window_info list[8];
    int count = gfx_window_list(list, 8);
    for (int i = 0; i < count; ++i) {
        if (list[i].id == id) {
            *out = list[i];
            return 1;
        }
    }
    return 0;
}

static void close_window(gui_window* w);
static void window_finish(gui_window* w);
static void open_help_document(void);
static void notepad_save(gui_window* w, const char* name);
static void open_save_dialog(gui_window* w);
static gui_window* activate_window_kind(int kind, const char* title);
static gui_window* create_window(const char* title, int x, int y, int width, int height, int kind);
static void term_prompt_string(gui_window* w, char* out, u32 cap);
static void term_shell_banner(gui_window* w);
static void draw_window(gui_window* w);
static void toggle_maximize(gui_window* w);
static void window_surface_rebuilt(gui_window* w);
static void tui_launch(gui_window* w, const char* name);
static void tui_finish(void);
static void term_launch(gui_window* w, const char* name, char** argv, int argc);
static void launch_category_item(int category, int item);
static void draw_monitor(gui_window* w, gfx_surface* s, int content_y, int status_y);
static void draw_system(gui_window* w, gfx_surface* s, int content_y, int status_y);
static const kos_desktop_info* desktop_info_snapshot(void);
static const char* system_clock_cached(void);
static void draw_pictogram(gfx_surface* s, int x, int y, int size, int kind, u32 color);
static gfx_surface* icon_tile_get(int kind, int size, u32 color);

/* Single source of truth for the Programs submenu: drawing, hit testing and
 * keyboard shortcuts all use these tables, so no entry can be unreachable. */
static const char* const program_names[5][9] = {
    { "Notepad", "kfetch",  "KCED",     0,         0,           0,         0,       0, 0 },
    { "KPaint",  "KGED",    0,          0,         0,           0,         0,       0, 0 },
    { "KGFM",    "KGTERM",  "KMonitor", "KSystem", "KServices", "KSersys", "KInfo", 0, 0 },
    { "KMusa",   "KListen", "SoundCtl", 0,         0,           0,         0,       0, 0 },
    { "KRrawl",  "KMines",  "K2048",    "KLife",   "KTmux",     0,         0,       0, 0 }
};
static const int program_counts[5] = { 3, 2, 7, 3, 5 };

static int program_count(int category) {
    return category >= 0 && category < 5 ? program_counts[category] : 0;
}

static int start_menu_height(void) {
    if (menu == 2) {
        return 220;
    }
    if (menu == 6) {
        int height = 38 + (program_count(program_category) + 1) * 28;
        return height > screen_height - TASKBAR_HEIGHT - 8 ? screen_height - TASKBAR_HEIGHT - 8 : height;
    }
    return 272;
}

static int text_length(const char* s) {
    int n = 0;
    while (s[n]) {
        ++n;
    }
    return n;
}

static void toast(const char* text) {
    int n = 0;
    while (text[n] && n + 1 < (int)sizeof(gui_toast)) {
        gui_toast[n] = text[n];
        ++n;
    }
    gui_toast[n] = 0;
    gui_toast_until = 80;
}

static int text_equal(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static int text_equal_ci(const char* a, const char* b) {
    while (*a && *b) {
        char ca = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char cb = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (ca != cb) {
            return 0;
        }
        ++a;
        ++b;
    }
    return *a == *b;
}

static int text_has(const char* haystack, const char* needle) {
    if (!*needle) {
        return 1;
    }
    /* File names are upper-case in the image; queries are typed lower-case. */
    for (const char* p = haystack; *p; ++p) {
        const char *h = p, *n = needle;
        while (*h && *n) {
            char a = *h, b = *n;
            if (a >= 'a' && a <= 'z') {
                a -= 32;
            }
            if (b >= 'a' && b <= 'z') {
                b -= 32;
            }
            if (a != b) {
                break;
            }
            ++h;
            ++n;
        }
        if (!*n) {
            return 1;
        }
    }
    return 0;
}

static int number_text(char* out, int cap, unsigned value) {
    char digits[12];
    int d = 11;
    digits[d] = 0;
    do {
        digits[--d] = '0' + value % 10;
        value /= 10;
    } while (value);
    int n = 0;
    while (d < 12 && digits[d] && n + 1 < cap) {
        out[n++] = digits[d++];
    }
    out[n] = 0;
    return n;
}

static void text_copy(char* out, int capacity, const char* in) {
    int n = 0;
    while (in[n] && n + 1 < capacity) {
        out[n] = in[n];
        ++n;
    }
    out[n] = 0;
}

static void dirty_full(gfx_dirty* dirty) {
    dirty->left = 0;
    dirty->top = 0;
    dirty->right = screen_width;
    dirty->bottom = screen_height;
    dirty->valid = 1;
}

static int dirty_rect_hit(gfx_dirty* dirty, int x, int y, int width, int height) {
    if (!dirty || !dirty->valid || width <= 0 || height <= 0) {
        return 1; /* No explicit region: everything must be painted. */
    }
    return x < dirty->right && x + width > dirty->left && y < dirty->bottom && y + height > dirty->top;
}

/* Content damage: the window rectangle only. Nothing outside the frame can
 * have changed, so the expensive drop shadow does not need recomposing. */
static void dirty_window_content(gfx_dirty* dirty, gui_window* w) {
    dirty->valid = 0;
    gfx_dirty_add(dirty, w->x, w->y, w->width, w->height);
}

static int dirty_within_rect(const gfx_dirty* dirty, int x, int y, int width, int height) {
    if (!dirty || !dirty->valid) {
        return 0;
    }
    return dirty->left >= x && dirty->top >= y && dirty->right <= x + width && dirty->bottom <= y + height;
}

static int window_at(int px, int py) {
    for (int i = MAX_WINDOWS - 1; i >= 0; --i) {
        int index = zorder[i];
        if (!zvalid(index)) {
            continue;
        }
        gui_window* w = &windows[index];
        if (!w->used || w->minimized) {
            continue;
        }
        if (px >= w->x && px < w->x + w->width && py >= w->y && py < w->y + w->height) {
            return index;
        }
    }
    return -1;
}

static void raise_window(int index) {
    if (!zvalid(index) || !windows[index].used) {
        return;
    }
    int position = 0;
    while (position < MAX_WINDOWS && zorder[position] != index) {
        ++position;
    }
    if (position == MAX_WINDOWS) {
        /* Reopened windows are not in the z-order yet: insert them at the top. */
        int slot = 0;
        while (slot < MAX_WINDOWS && zvalid(zorder[slot])) {
            ++slot;
        }
        if (slot >= MAX_WINDOWS) {
            slot = MAX_WINDOWS - 1;
        }
        zorder[slot] = index;
        position = slot;
    }
    for (int i = position; i < MAX_WINDOWS - 1; ++i) {
        zorder[i] = zorder[i + 1];
    }
    zorder[MAX_WINDOWS - 1] = index;
    focused = index;
}

static void fm_refresh(gui_window* w) {
    w->entry_count = 0;
    u32 cursor = 0;
    while (w->entry_count < 80
           && syscall(KOS_SYS_READDIR_LONG, (u32)w->path, (u32)&cursor, (u32)&w->entries[w->entry_count], 0)
               > 0) {
        ++w->entry_count;
    }
    if (w->selected >= w->entry_count) {
        w->selected = w->entry_count ? w->entry_count - 1 : 0;
    }
    if (w->top > w->selected) {
        w->top = w->selected;
    }
}

static void fm_up(gui_window* w) {
    int n = text_length(w->path);
    while (n > 1 && w->path[n - 1] == '/') {
        --n;
    }
    while (n > 1 && w->path[n - 1] != '/') {
        --n;
    }
    if (n > 1) {
        --n;
    }
    w->path[n] = 0;
    w->selected = w->top = 0;
    fm_refresh(w);
}

static void fm_selected_path(gui_window* w, char* out, u32 capacity) {
    int n = 0;
    while (w->path[n] && n + 1 < (int)capacity) {
        out[n] = w->path[n];
        ++n;
    }
    if (w->path[n - 1] != '/' && n + 1 < (int)capacity) {
        out[n++] = '/';
    }
    if (w->selected < w->entry_count) {
        const char* name = w->entries[w->selected].name;
        int i = 0;
        while (name[i] && n + i + 1 < (int)capacity) {
            out[n + i] = name[i];
            ++i;
        }
        n += i;
    }
    out[n] = 0;
}

static void fm_join(gui_window* w, const char* name, char* out, u32 capacity) {
    int n = 0;
    while (w->path[n] && n + 1 < (int)capacity) {
        out[n] = w->path[n];
        ++n;
    }
    if (out[n - 1] != '/' && n + 1 < (int)capacity) {
        out[n++] = '/';
    }
    int i = 0;
    while (name[i] && n + i + 1 < (int)capacity) {
        out[n + i] = name[i];
        ++i;
    }
    out[n + i] = 0;
}

static void fm_enter(gui_window* w);

/* ---- Documents: one code path for create, open and save ---- */

static const char* path_basename(const char* path) {
    const char* base = path;
    if (!path) {
        return "";
    }
    for (const char* p = path; *p; ++p) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    return base;
}

static int path_has_suffix(const char* path, const char* suffix) {
    int n = (int)text_length(path), m = (int)text_length(suffix);
    if (m > n) {
        return 0;
    }
    for (int i = 0; i < m; ++i) {
        char a = path[n - m + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a + 32);
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b + 32);
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

/* Source files open in the code editor; everything else in the text editor.
 * This is the single routing rule used by Finder, the File menu and the
 * editor's own Open button, so a .c file can never land in Notepad again. */
static int document_kind_for_path(const char* path) {
    static const char* const code_suffix[] = { ".c",   ".h", ".cpp", ".hpp", ".cc",
                                               ".asm", ".s", ".inc", ".sh",  ".mk" };
    for (int i = 0; i < (int)(sizeof(code_suffix) / sizeof(code_suffix[0])); ++i) {
        if (path_has_suffix(path, code_suffix[i])) {
            return 10;
        }
    }
    return 4;
}

static void document_title(gui_window* w, const char* path) {
    const char* base = (path && *path) ? path_basename(path) : "Untitled";
    snprintf(w->title, sizeof(w->title), "%s - %s", w->kind == 10 ? "KCED" : "TextEdit", base);
}

static gui_window* open_document(const char* path) {
    int kind = document_kind_for_path(path);
    int slot = 0;
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (windows[i].used) {
            ++slot;
        }
    }
    gui_window* w = create_window("Document", 180 + (slot % 5) * 26, 60 + (slot % 5) * 26, 660, 440, kind);
    if (!w) {
        toast("No free window");
        return 0;
    }
    /* create_window seeds the code editor with a template; an opened file
     * replaces it entirely. */
    w->text_length = 0;
    w->text[0] = 0;
    w->file_path[0] = 0;
    int fd = open(path, KOS_O_READ);
    if (fd >= 0) {
        int n = read(fd, w->text, NOTE_CAPACITY - 1);
        if (n > 0) {
            w->text[n] = 0;
            w->text_length = n;
        }
        close(fd);
        text_copy(w->file_path, sizeof(w->file_path), path);
        w->text_cursor = w->text_length;
    } else {
        toast(kos_error(fd));
    }
    document_title(w, path);
    draw_window(w);
    return w;
}

static void fm_open(gui_window* w) {
    if (w->selected >= w->entry_count) {
        return;
    }
    if (w->entries[w->selected].stat.directory) {
        fm_enter(w);
        return;
    }
    char path[256];
    fm_selected_path(w, path, sizeof(path));
    open_document(path);
}

static void fm_enter(gui_window* w) {
    if (w->selected >= w->entry_count) {
        return;
    }
    kos_long_dirent* entry = &w->entries[w->selected];
    if (!entry->stat.directory) {
        return;
    }
    int n = text_length(w->path);
    if (w->path[n - 1] != '/') {
        w->path[n++] = '/';
    }
    int i = 0;
    while (entry->name[i] && n + i + 1 < (int)sizeof(w->path)) {
        w->path[n + i] = entry->name[i];
        ++i;
    }
    w->path[n + i] = 0;
    w->selected = w->top = 0;
    fm_refresh(w);
}

#define TERM_DEFAULT_INK GFX_RGB(120, 255, 120)
static u32 term_ink = TERM_DEFAULT_INK;

static u32 term_sgr_color(unsigned code, u32 current) {
    if (code == 0 || code == 39) {
        return TERM_DEFAULT_INK;
    }
    if (code == 1) {
        return GFX_WHITE;
    }
    if (code == 8 || code == 90) {
        return GFX_RGB(128, 128, 128);
    }
    if (code == 31 || code == 91) {
        return GFX_RGB(255, 120, 120);
    }
    if (code == 32 || code == 92) {
        return GFX_RGB(120, 255, 120);
    }
    if (code == 33 || code == 93) {
        return GFX_RGB(255, 255, 120);
    }
    if (code == 34 || code == 94) {
        return GFX_RGB(120, 180, 255);
    }
    if (code == 35 || code == 95) {
        return GFX_RGB(255, 120, 255);
    }
    if (code == 36 || code == 96) {
        return GFX_RGB(120, 255, 255);
    }
    if (code == 37 || code == 97) {
        return GFX_WHITE;
    }
    return current;
}

static void term_push_row(gui_window* w, const char* text, u32 color) {
    int index;
    if (w->out_count < TERM_ROWS) {
        index = w->out_count++;
    } else {
        for (int i = 1; i < TERM_ROWS; ++i) {
            text_copy(w->output[i - 1], sizeof(w->output[0]), w->output[i]);
            w->output_color[i - 1] = w->output_color[i];
        }
        index = TERM_ROWS - 1;
    }
    text_copy(w->output[index], sizeof(w->output[0]), text);
    w->output_color[index] = color;
}

/* Program output may contain ANSI SGR sequences (kfetch uses them). Render
 * the text instead of showing raw escape bytes. The partial line lives in the
 * window so a program whose output arrives in several reads is still joined
 * into single rows. */
static void term_color(gui_window* w, u32 color, u32* ink) {
    *ink = color;
    /* The first colour chosen for a row describes the whole line; kfetch
     * resets to default before its newline, which would otherwise make every
     * line green. */
    if (w->pending_length == 0 && color != TERM_DEFAULT_INK) {
        w->pending_ink = color;
    }
}

static void term_write(gui_window* w, const char* data, int size) {
    int limit = (w->width - 28) / 12;
    if (limit < 8) {
        limit = 8;
    }
    if (limit > TERM_COLS) {
        limit = TERM_COLS;
    }
    u32 ink = term_ink;
    char* row = w->pending;
    int length = w->pending_length;
    for (int i = 0; i < size; ++i) {
        unsigned char c = (unsigned char)data[i];
        if (c == 27) {
            int j = i + 1;
            if (j < size && data[j] == '[') {
                ++j;
                unsigned value = 0;
                int have_value = 0;
                while (j < size && ((data[j] >= '0' && data[j] <= '9') || data[j] == ';')) {
                    if (data[j] == ';') {
                        if (have_value) {
                            term_color(w, term_sgr_color(value, ink), &ink);
                        }
                        value = 0;
                        have_value = 0;
                    } else {
                        value = value * 10 + (unsigned)(data[j] - '0');
                        have_value = 1;
                    }
                    ++j;
                }
                if (have_value) {
                    term_color(w, term_sgr_color(value, ink), &ink);
                }
                if (j < size) {
                    ++j; /* consume the final command byte (usually 'm') */
                }
                i = j - 1;
            } else {
                while (j < size && (unsigned char)data[j] >= 0x40 && (unsigned char)data[j] <= 0x7e) {
                    ++j;
                }
                i = j < size ? j : size - 1;
            }
            continue;
        }
        if (c == '\n') {
            row[length] = 0;
            term_push_row(w, row, w->pending_ink != TERM_DEFAULT_INK ? w->pending_ink : ink);
            length = 0;
            w->pending_ink = TERM_DEFAULT_INK;
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\b') {
            if (length) {
                --length;
            }
            continue;
        }
        if (c == '\t') {
            while (length < limit && length % 8) {
                row[length++] = ' ';
            }
            continue;
        }
        if (c < 32 || c == 127) {
            continue;
        }
        if (length >= limit) {
            row[length] = 0;
            term_push_row(w, row, w->pending_ink != TERM_DEFAULT_INK ? w->pending_ink : ink);
            length = 0;
            w->pending_ink = TERM_DEFAULT_INK;
        }
        row[length++] = (char)c;
    }
    row[length] = 0;
    w->pending_length = length;
    term_ink = ink;
}

static void term_flush(gui_window* w) {
    if (!w || !w->pending_length) {
        return;
    }
    term_push_row(w, w->pending, w->pending_ink != TERM_DEFAULT_INK ? w->pending_ink : term_ink);
    w->pending[0] = 0;
    w->pending_length = 0;
    w->pending_ink = TERM_DEFAULT_INK;
}

static void term_print(gui_window* w, const char* line) {
    term_ink = TERM_DEFAULT_INK;
    w->pending_ink = TERM_DEFAULT_INK;
    if (!*line) {
        term_push_row(w, "", term_ink);
        return;
    }
    term_write(w, line, text_length(line));
    term_flush(w);
    term_ink = TERM_DEFAULT_INK;
}

static void split_command(char* line, char** argv, int* argc) {
    *argc = 0;
    char* p = line;
    while (*p && *argc < 8) {
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (!*p) {
            break;
        }
        argv[(*argc)++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            ++p;
        }
        if (*p) {
            *p++ = 0;
        }
    }
}

static void term_prompt_string(gui_window* w, char* out, u32 cap) {
    char user[32];
    user[0] = 0;
    syscall(KOS_SYS_GETUSER, (u32)user, sizeof(user), 0, 0);
    if (!user[0]) {
        text_copy(user, sizeof(user), "user");
    }
    int n = 0;
    const char* parts[3] = { "[", "@kintsugi ", "]$ " };
    for (int p = 0; p < 3; ++p) {
        const char* s = parts[p];
        if (p == 1) {
            for (int i = 0; user[i] && n + 1 < (int)cap; ++i) {
                out[n++] = user[i];
            }
        }
        while (*s && n + 1 < (int)cap) {
            out[n++] = *s++;
        }
        if (p == 1) {
            for (int i = 0; w->path[i] && n + 1 < (int)cap; ++i) {
                out[n++] = w->path[i];
            }
        }
    }
    out[n] = 0;
}

static void shell_path(gui_window* w, const char* arg, char* out, u32 cap) {
    if (arg[0] == '/') {
        text_copy(out, cap, arg);
    } else {
        text_copy(out, cap, w->path);
        int n = text_length(out);
        if (n == 0 || out[n - 1] != '/') {
            out[n++] = '/';
        }
        int i = 0;
        while (arg[i] && n + 1 < (int)cap) {
            out[n++] = arg[i++];
        }
        out[n] = 0;
    }
    if (!out[0]) {
        out[0] = '/';
        out[1] = 0;
    }
    char* parts[32];
    int count = 0;
    char* p = out;
    while (*p) {
        while (*p == '/') {
            ++p;
        }
        if (!*p) {
            break;
        }
        char* start = p;
        while (*p && *p != '/') {
            ++p;
        }
        if (*p) {
            *p++ = 0;
        }
        int len = text_length(start);
        if (len == 1 && start[0] == '.') {
            continue;
        }
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (count) {
                --count;
            }
            continue;
        }
        if (count < 32) {
            parts[count++] = start;
        }
    }
    int n = 1;
    out[0] = '/';
    for (int i = 0; i < count; ++i) {
        if (n > 1 && n + 1 < (int)cap) {
            out[n++] = '/';
        }
        for (int j = 0; parts[i][j] && n + 1 < (int)cap; ++j) {
            out[n++] = parts[i][j];
        }
    }
    out[n] = 0;
}

static void build_bin_path(const char* name, char* path, u32 cap) {
    if (name[0] == '/') {
        text_copy(path, cap, name);
        return;
    }
    text_copy(path, cap, "/bin/");
    int n = text_length(path), i = 0;
    while (name[i] && n + i + 4 < (int)cap) {
        path[n + i] = name[i];
        ++i;
    }
    path[n + i] = '.';
    path[n + i + 1] = 'E';
    path[n + i + 2] = 'L';
    path[n + i + 3] = 'F';
    path[n + i + 4] = 0;
}

static int cli_offset;
static int gui_child_pid = -1;

/* Read whatever the child has written so far. Polling instead of waiting for
 * exit makes fast commands appear immediately and long ones show progress. */
static int cli_poll(gui_window* w) {
    if (!w || !w->used || cli_fd < 0) {
        return 0;
    }
    char output[2048];
    int size = syscall(2, (u32) "/tmp/kgui-term.out", (u32)cli_offset, (u32)output, sizeof(output) - 1);
    if (size > 0) {
        cli_offset += size;
        term_write(w, output, size);
        return 1;
    }
    return 0;
}

static void cli_finish(int timeout) {
    int pid = cli_child_pid;
    cli_child_pid = -1;
    if (pid > 0) {
        if (timeout) {
            kill(pid);
        }
        wait(pid);
    }
    gui_window* w = cli_window;
    cli_window = 0;
    cli_poll(w);
    term_flush(w);
    if (cli_fd >= 0) {
        close(cli_fd);
        cli_fd = -1;
    }
    term_ink = TERM_DEFAULT_INK;
}

static void term_run_program(gui_window* w, const char* name, char** argv, int argc) {
    char path[160];
    build_bin_path(name, path, sizeof(path));
    /* A second command supersedes the first instead of being refused, so the
     * Start menu and the in-window shell never appear to "do nothing". */
    if (cli_child_pid > 0) {
        cli_finish(1);
        term_print(w, "[previous command stopped]");
    }
    int capture = open("/tmp/kgui-term.out", KOS_O_WRITE | KOS_O_CREATE | KOS_O_TRUNC);
    if (capture < 0) {
        term_print(w, "terminal: cannot capture output");
        return;
    }
    cli_offset = 0;
    dup2(capture, 1);
    int pid = spawn(path, argc, argv);
    int tty = open("/dev/tty", KOS_O_WRITE);
    if (tty >= 0) {
        dup2(tty, 1);
        close(tty);
    }
    if (pid < 0) {
        close(capture);
        term_print(w, kos_error(pid));
        return;
    }
    cli_child_pid = pid;
    cli_fd = capture;
    cli_window = w;
    cli_frames = 0;
    term_print(w, "[running]");
}

static int name_equal(const char* a, const char* b) {
    while (*a && *b) {
        char x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z') {
            x += 32;
        }
        if (y >= 'A' && y <= 'Z') {
            y += 32;
        }
        if (x != y) {
            return 0;
        }
    }
    return !*a && !*b;
}

static int is_tui_name(const char* name) {
    static const char* const apps[] = { "kiwi",    "kpaint",  "kuned",   "vik",      "kc",      "kterm",
                                        "kset",    "ktte",    "k2048",   "kmines",   "klife",   "kcsv",
                                        "krrawl",  "kmusa",   "klisten", "soundctl", "ktmux",   "kservices",
                                        "ksersys", "kinfo",   "kman",    "pager",    "journal", "hiero",
                                        "kbsm",    "kmemman", "kprocm",  "kdiskman", "ktui",    "dir",
                                        "ksdaemon" };
    for (unsigned i = 0; i < sizeof(apps) / sizeof(apps[0]); ++i) {
        const char *a = apps[i], *b = name;
        while (*a && *b) {
            char x = *a, y = *b;
            if (x >= 'A' && x <= 'Z') {
                x += 32;
            }
            if (y >= 'A' && y <= 'Z') {
                y += 32;
            }
            if (x != y) {
                break;
            }
            ++a;
            ++b;
        }
        if (!*a && !*b) {
            return 1;
        }
    }
    return 0;
}

static int is_gui_name(const char* name) {
    return name_equal(name, "gdemo");
}

/* One entry point for every program launch, shared by the shell prompt, the
 * Run dialog and the Start menu. TUI programs need presentation capture, GUI
 * clients draw into their own kernel window, and everything else is a plain
 * command whose stdout is shown in the terminal. */
static void term_launch(gui_window* w, const char* name, char** argv, int argc) {
    if (!name || !*name) {
        return;
    }
    if (name_equal(name, "kgui")) {
        term_print(w, "kgui is already running");
        return;
    }
    if (is_gui_name(name)) {
        char path[160];
        build_bin_path(name, path, sizeof(path));
        if (gui_child_pid > 0) {
            kill(gui_child_pid);
            wait(gui_child_pid);
            gui_child_pid = -1;
        }
        gui_child_pid = spawn(path, argc, argv);
        if (gui_child_pid < 0) {
            term_print(w, kos_error(gui_child_pid));
            gui_child_pid = -1;
        } else {
            term_print(w, "[GUI client started]");
        }
        return;
    }
    if (is_tui_name(name)) {
        if (cli_child_pid > 0) {
            cli_finish(1);
        }
        if (tui_child_pid > 0) {
            kill(tui_child_pid);
            tui_finish();
        }
        tui_launch(w, name);
        return;
    }
    term_run_program(w, name, argv, argc);
}

/* Applications built on the TUI library present through syscall 7. The
 * kernel redirects that presentation to a capture buffer while they run,
 * and the compositor paints the cells into this window. */
static void tui_launch(gui_window* w, const char* name) {
    char path[160];
    build_bin_path(name, path, sizeof(path));
    char* args[8];
    args[0] = (char*)name;
    args[1] = 0;
    int pid = spawn(path, 1, args);
    if (pid < 0) {
        term_print(w, kos_error(pid));
        return;
    }
    /* Clear the presentation buffer before attaching: stale cells from an
     * earlier session must never flash in a newly opened TUI window. */
    for (int row = 0; row < 25; ++row) {
        for (int col = 0; col < 80; ++col) {
            tui_cells[row][col].character = ' ';
            tui_cells[row][col].color = 0x07;
        }
    }
    syscall(KOS_SYS_TUI_ATTACH, (u32)pid, 0, 0, 0);
    tui_child_pid = pid;
    tui_window = w;
    tui_saved_x = w->x;
    tui_saved_y = w->y;
    tui_saved_w = w->width;
    tui_saved_h = w->height;
    w->x = 2;
    w->y = MENUBAR_HEIGHT + 2;
    w->width = screen_width - 4;
    w->height = screen_height - MENUBAR_HEIGHT - TASKBAR_HEIGHT - 6;
    window_surface_rebuilt(w);
    raise_window((int)(w - windows));
    draw_window(w);
}

static void tui_finish(void) {
    if (tui_child_pid > 0) {
        wait(tui_child_pid);
    }
    syscall(KOS_SYS_TUI_ATTACH, 0, 0, 0, 0);
    tui_child_pid = -1;
    if (tui_window) {
        gui_window* w = tui_window;
        w->x = tui_saved_x;
        w->y = tui_saved_y;
        w->width = tui_saved_w;
        w->height = tui_saved_h;
        window_surface_rebuilt(w);
        term_print(w, "[TUI application finished]");
        tui_window = 0;
    }
}

static void term_shell_banner(gui_window* w) {
    w->out_count = w->out_top = 0;
    w->pending[0] = 0;
    w->pending_length = 0;
    w->pending_ink = TERM_DEFAULT_INK;
    w->input[0] = 0;
    w->input_length = 0;
    text_copy(w->path, sizeof(w->path), "/home/user");
    term_print(w, "KintsugiOS Shell 0.7 (KGTERM)");
    term_print(w, "Type help for the command list.");
}

static void term_shell_command(gui_window* w) {
    char line[128];
    text_copy(line, sizeof(line), w->input);
    char shown[200];
    term_prompt_string(w, shown, sizeof(shown));
    int n = text_length(shown);
    for (int i = 0; line[i] && n + 1 < (int)sizeof(shown); ++i) {
        shown[n++] = line[i];
    }
    shown[n] = 0;
    term_print(w, shown);
    if (w->history_count < 16) {
        text_copy(w->history[w->history_count], sizeof(w->history[0]), line);
        ++w->history_count;
    } else {
        for (int i = 1; i < 16; ++i) {
            text_copy(w->history[i - 1], sizeof(w->history[0]), w->history[i]);
        }
        text_copy(w->history[15], sizeof(w->history[0]), line);
    }
    w->history_pos = w->history_count;

    char* argv[8];
    int argc;
    split_command(line, argv, &argc);
    if (!argc) {
        return;
    }
    if (text_equal(argv[0], "help")) {
        term_print(w, "help clear pwd cd ls cat echo mkdir rmdir rm touch date uptime free ps history exit");
        term_print(w, "Other names run from /bin: TUI apps take over the window, others print here.");
        term_print(w, "Ctrl+C stops a running command; the wheel scrolls the output.");
        return;
    }
    if (text_equal(argv[0], "clear")) {
        w->out_count = w->out_top = 0;
        return;
    }
    if (text_equal(argv[0], "exit")) {
        close_window(w);
        return;
    }
    if (text_equal(argv[0], "pwd")) {
        term_print(w, w->path);
        return;
    }
    if (text_equal(argv[0], "cd")) {
        char target[160];
        shell_path(w, argc > 1 ? argv[1] : "/home/user", target, sizeof(target));
        kos_stat stat;
        if (syscall(11, (u32)target, 4, (u32)&stat, 0) || !stat.directory) {
            term_print(w, "cd: no such directory");
        } else {
            text_copy(w->path, sizeof(w->path), target);
        }
        return;
    }
    if (text_equal(argv[0], "ls")) {
        char target[160];
        shell_path(w, argc > 1 ? argv[1] : ".", target, sizeof(target));
        u32 cursor = 0;
        kos_long_dirent entry;
        char line_out[120];
        while (syscall(KOS_SYS_READDIR_LONG, (u32)target, (u32)&cursor, (u32)&entry, 0) > 0) {
            line_out[0] = 0;
            int used = 0;
            for (int i = 0; entry.name[i] && used + 2 < (int)sizeof(line_out); ++i) {
                line_out[used++] = entry.name[i];
            }
            if (entry.stat.directory && used + 1 < (int)sizeof(line_out)) {
                line_out[used++] = '/';
            }
            line_out[used] = 0;
            term_print(w, line_out);
        }
        return;
    }
    if (text_equal(argv[0], "cat")) {
        if (argc < 2) {
            term_print(w, "usage: cat <file>");
            return;
        }
        char target[160];
        shell_path(w, argv[1], target, sizeof(target));
        int fd = open(target, KOS_O_READ);
        if (fd < 0) {
            term_print(w, kos_error(fd));
            return;
        }
        char buffer[512];
        int size = read(fd, buffer, sizeof(buffer) - 1);
        close(fd);
        if (size > 0) {
            buffer[size] = 0;
            int start = 0;
            for (int i = 0; i <= size; ++i) {
                if (i == size || buffer[i] == '\n') {
                    buffer[i] = 0;
                    term_print(w, buffer + start);
                    start = i + 1;
                }
            }
        } else {
            term_print(w, "cat: empty file");
        }
        return;
    }
    if (text_equal(argv[0], "echo")) {
        char text[128];
        text[0] = 0;
        int used = 0;
        for (int i = 1; i < argc; ++i) {
            if (used) {
                text[used++] = ' ';
            }
            for (const char* p = argv[i]; *p && used + 1 < 128; ++p) {
                text[used++] = *p;
            }
        }
        text[used] = 0;
        term_print(w, text);
        return;
    }
    if (text_equal(argv[0], "mkdir") || text_equal(argv[0], "rmdir") || text_equal(argv[0], "rm")
        || text_equal(argv[0], "touch")) {
        if (argc < 2) {
            term_print(w, "usage: mkdir|rmdir|rm|touch <path>");
            return;
        }
        char target[160];
        shell_path(w, argv[1], target, sizeof(target));
        int result = text_equal(argv[0], "mkdir") ? syscall(11, (u32)target, 0, 0, 0)
            : text_equal(argv[0], "rmdir")        ? syscall(11, (u32)target, 2, 0, 0)
            : text_equal(argv[0], "rm")           ? syscall(11, (u32)target, 1, 0, 0)
                                                  : open(target, KOS_O_WRITE | KOS_O_CREATE);
        if (result < 0) {
            term_print(w, kos_error(result));
        } else if (text_equal(argv[0], "touch")) {
            close(result);
        }
        return;
    }
    if (text_equal(argv[0], "date") || text_equal(argv[0], "uptime")) {
        kos_desktop_info info = { 0 };
        syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0);
        char text[80];
        text_copy(text, sizeof(text), "uptime ");
        int m = text_length(text);
        unsigned v = info.uptime;
        char digits[11];
        int d = 10;
        digits[d] = 0;
        do {
            digits[--d] = '0' + v % 10;
            v /= 10;
        } while (v);
        while (d < 11 && digits[d] && m + 1 < (int)sizeof(text)) {
            text[m++] = digits[d++];
        }
        if (m + 2 < (int)sizeof(text)) {
            text[m++] = 's';
            text[m] = 0;
        }
        term_print(w, text);
        return;
    }
    if (text_equal(argv[0], "free")) {
        kos_desktop_info info = { 0 };
        syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0);
        char text[96];
        text_copy(text, sizeof(text), "free: ");
        int m = text_length(text);
        unsigned v = info.free_kib;
        char digits[11];
        int d = 10;
        digits[d] = 0;
        do {
            digits[--d] = '0' + v % 10;
            v /= 10;
        } while (v);
        while (d < 11 && digits[d] && m + 1 < (int)sizeof(text)) {
            text[m++] = digits[d++];
        }
        const char* tail = " KiB";
        while (*tail && m + 1 < (int)sizeof(text)) {
            text[m++] = *tail++;
        }
        text[m] = 0;
        term_print(w, text);
        return;
    }
    if (text_equal(argv[0], "ps")) {
        kos_process_info list[16];
        int count = syscall(16, (u32)list, 16, 0, 0);
        char text[100];
        for (int i = 0; i < count && i < 16; ++i) {
            text[0] = 0;
            int m = 0;
            unsigned v = list[i].pid;
            char digits[11];
            int d = 10;
            digits[d] = 0;
            do {
                digits[--d] = '0' + v % 10;
                v /= 10;
            } while (v);
            while (d < 11 && digits[d] && m + 1 < (int)sizeof(text)) {
                text[m++] = digits[d++];
            }
            text[m++] = ' ';
            for (int j = 0; list[i].name[j] && m + 1 < (int)sizeof(text); ++j) {
                text[m++] = list[i].name[j];
            }
            text[m] = 0;
            term_print(w, text);
        }
        return;
    }
    if (text_equal(argv[0], "history")) {
        for (int i = 0; i < w->history_count && i < 16; ++i) {
            term_print(w, w->history[i]);
        }
        return;
    }
    term_launch(w, argv[0], argv, argc);
}

static void term_execute(gui_window* w) {
    term_shell_command(w);
}

static void search_directory(const char* path, const char* query, int depth) {
    if (depth > 3 || search_count >= MAX_RESULTS) {
        return;
    }
    u32 cursor = 0;
    kos_long_dirent entry;
    while (syscall(KOS_SYS_READDIR_LONG, (u32)path, (u32)&cursor, (u32)&entry, 0) > 0) {
        if (entry.name[0] == '.') {
            continue;
        }
        if (text_has(entry.name, query)) {
            char line[160];
            int n = 0;
            while (path[n] && n + 1 < (int)sizeof(line)) {
                line[n] = path[n];
                ++n;
            }
            if (line[n - 1] != '/') {
                line[n++] = '/';
            }
            int i = 0;
            while (entry.name[i] && n + i + 1 < (int)sizeof(line)) {
                line[n + i] = entry.name[i];
                ++i;
            }
            line[n + i] = 0;
            text_copy(search_results[search_count++], sizeof(search_results[0]), line);
            if (search_count >= MAX_RESULTS) {
                return;
            }
        }
    }
    cursor = 0;
    while (syscall(KOS_SYS_READDIR_LONG, (u32)path, (u32)&cursor, (u32)&entry, 0) > 0) {
        if (!entry.stat.directory || entry.name[0] == '.') {
            continue;
        }
        char child[160];
        int n = 0;
        while (path[n] && n + 1 < (int)sizeof(child)) {
            child[n] = path[n];
            ++n;
        }
        if (child[n - 1] != '/') {
            child[n++] = '/';
        }
        int i = 0;
        while (entry.name[i] && n + i + 1 < (int)sizeof(child)) {
            child[n + i] = entry.name[i];
            ++i;
        }
        child[n + i] = 0;
        search_directory(child, query, depth + 1);
        if (search_count >= MAX_RESULTS) {
            return;
        }
    }
}

/* Notepad keeps a scrollable, wrapped view instead of dumping a fixed buffer
 * behind the status bar. Lines are laid out lazily so scrolling stays cheap. */
static int note_columns(gui_window* w) {
    int columns = (w->width - 32) / 12;
    return columns < 8 ? 8 : columns;
}

/* Byte index of the first character on a visual (wrapped) line. */
static int text_index_at(gui_window* w, int columns, int row, int column) {
    int r = 0, c = 0;
    if (row <= 0 && column <= 0) {
        return 0;
    }
    for (int i = 0; i < w->text_length; ++i) {
        if (r == row && c == column) {
            return i;
        }
        if (r > row) {
            return i;
        }
        char ch = w->text[i];
        if (ch == '\n') {
            if (r == row) {
                return i;
            }
            ++r;
            c = 0;
        } else if (++c >= columns) {
            ++r;
            c = 0;
        }
    }
    return w->text_length;
}

/* Visual row and column of the caret. Mirrors the wrap rule used by both
 * editors: a line breaks before the character that would cross the margin. */
static void text_rowcol(gui_window* w, int columns, int* row_out, int* col_out) {
    int row = 0, col = 0;
    int limit = w->text_cursor;
    if (limit > w->text_length) {
        limit = w->text_length;
    }
    if (columns < 1) {
        columns = 1;
    }
    for (int i = 0; i < limit; ++i) {
        char ch = w->text[i];
        if (ch == '\n') {
            ++row;
            col = 0;
        } else if (++col >= columns) {
            ++row;
            col = 0;
        }
    }
    *row_out = row;
    *col_out = col;
}

static void text_remove(gui_window* w, int at, int count) {
    if (at < 0 || count <= 0 || at >= w->text_length) {
        return;
    }
    if (at + count > w->text_length) {
        count = w->text_length - at;
    }
    for (int i = at; i + count <= w->text_length; ++i) {
        w->text[i] = w->text[i + count];
    }
    w->text_length -= count;
}

static void note_draw(gui_window* w, gfx_surface* s, int content_y, int status_y) {
    int columns = note_columns(w);
    int rows = (status_y - content_y - 10) / 15;
    if (rows < 1) {
        rows = 1;
    }
    int maximum = 1, column = 0;
    for (int i = 0; i < w->text_length; ++i) {
        if (w->text[i] == '\n') {
            ++maximum;
            column = 0;
        } else if (++column >= columns) {
            ++maximum;
            column = 0;
        }
    }
    if (w->text_top >= maximum) {
        w->text_top = maximum > rows ? maximum - rows : 0;
    }
    char line[TERM_COLS + 1];
    int length = 0, row = 0;
    for (int i = 0; i < w->text_length; ++i) {
        char c = w->text[i];
        if (c == '\n' || length >= columns) {
            if (row >= w->text_top && row - w->text_top < rows) {
                line[length] = 0;
                gfx_text(s, 14, content_y + 6 + (row - w->text_top) * 15, line, GFX_BLACK, 0);
            }
            ++row;
            length = 0;
            if (c == '\n') {
                continue;
            }
        }
        if (length < (int)sizeof(line) - 1) {
            line[length++] = c;
        }
    }
    if (length && row >= w->text_top && row - w->text_top < rows) {
        line[length] = 0;
        gfx_text(s, 14, content_y + 6 + (row - w->text_top) * 15, line, GFX_BLACK, 0);
    }
    /* Caret follows the insertion point, not the end of the buffer. */
    {
        int caret_row, caret_col;
        text_rowcol(w, columns, &caret_row, &caret_col);
        if (caret_row >= w->text_top && caret_row - w->text_top < rows) {
            gfx_fill(s, 14 + caret_col * 12, content_y + 6 + (caret_row - w->text_top) * 15, 2, 14, GFX_DARK);
        }
    }
}

/* Perceptual luminance (Rec. 601 weights, integer only) decides whether a
 * pictogram is drawn in white or near-black on its tile. */
static u32 icon_ink(u32 color) {
    unsigned r = (color >> 16) & 0xff, g = (color >> 8) & 0xff, b = color & 0xff;
    unsigned luminance = (r * 77 + g * 150 + b * 29) / 256;
    return luminance > 128 ? GFX_RGB(20, 24, 32) : GFX_WHITE;
}

/* Vector pictograms avoid unreadable letter soup at 14..26 px. Every shape is
 * built from the same gfx primitives as the rest of the GUI. */
/* Lightweight language tagging for the GUI code editor. Only the visible
 * line is scanned, so the cost is bounded by 80 characters. */
enum {
    GUI_LANG_TEXT,
    GUI_LANG_C,
    GUI_LANG_ASM,
    GUI_LANG_SHELL
};

static int gui_language_for_path(const char* path) {
    const char* dot = 0;
    for (const char* p = path; *p; ++p) {
        if (*p == '/') {
            dot = 0;
        } else if (*p == '.') {
            dot = p + 1;
        }
    }
    if (!dot) {
        return GUI_LANG_TEXT;
    }
    if (text_equal(dot, "c") || text_equal(dot, "h") || text_equal(dot, "cpp")) {
        return GUI_LANG_C;
    }
    if (text_equal(dot, "asm") || text_equal(dot, "s") || text_equal(dot, "inc")) {
        return GUI_LANG_ASM;
    }
    if (text_equal(dot, "sh") || text_equal(dot, "bat")) {
        return GUI_LANG_SHELL;
    }
    return GUI_LANG_TEXT;
}

static int gui_word_in(const char* word, const char* const* list, int count) {
    for (int i = 0; i < count; ++i) {
        if (text_equal(word, list[i])) {
            return 1;
        }
    }
    return 0;
}

static u32 gui_code_ink(int lang, const char* line, u32 index, u32 length) {
    static const char* const c_words[] = { "if",     "else",    "for",     "while",    "return",
                                           "static", "const",   "int",     "char",     "void",
                                           "struct", "typedef", "enum",    "unsigned", "switch",
                                           "case",   "break",   "include", "define" };
    static const char* const asm_words[] = { "mov",  "add",    "sub",     "cmp",   "and",   "or",   "xor",
                                             "push", "pop",    "inc",     "dec",   "jmp",   "call", "ret",
                                             "int",  "nop",    "hlt",     "je",    "jne",   "jl",   "jg",
                                             "jle",  "jge",    "section", ".text", ".data", "db",   "dw",
                                             "dd",   "global", "extern",  "bits",  "equ",   "eax",  "ebx",
                                             "ecx",  "edx",    "esi",     "edi",   "ebp",   "esp" };
    static const char* const sh_words[] = { "if",    "then", "else", "fi",   "for",    "do",    "done",
                                            "while", "case", "esac", "echo", "export", "local", "function" };
    u32 quote = 0, comment = 0;
    for (u32 i = 0; i < index && i < length; ++i) {
        char c = line[i];
        if (comment) {
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = quote == (u32)c ? 0 : (quote ? quote : (u32)c);
        } else if (c == '\\') {
            ++i;
        } else if (
            (lang == GUI_LANG_C && c == '/' && i + 1 < length && line[i + 1] == '/')
            || (lang == GUI_LANG_ASM && c == ';') || (lang == GUI_LANG_SHELL && c == '#')) {
            comment = 1;
        }
    }
    char c = line[index];
    if (comment || (lang == GUI_LANG_C && c == '/' && index + 1 < length && line[index + 1] == '/')) {
        return GFX_RGB(80, 140, 80);
    }
    if (quote || c == '"' || c == '\'') {
        return GFX_RGB(150, 70, 40);
    }
    if (c >= '0' && c <= '9') {
        return GFX_RGB(140, 60, 160);
    }
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
        u32 start = index;
        while (start
               && ((line[start - 1] >= 'a' && line[start - 1] <= 'z')
                   || (line[start - 1] >= 'A' && line[start - 1] <= 'Z') || line[start - 1] == '_')) {
            --start;
        }
        u32 end = index;
        while (end < length
               && ((line[end] >= 'a' && line[end] <= 'z') || (line[end] >= 'A' && line[end] <= 'Z')
                   || line[end] == '_')) {
            ++end;
        }
        char word[32];
        u32 n = 0;
        for (u32 i = start; i < end && n + 1 < sizeof(word); ++i) {
            word[n++] = line[i];
        }
        word[n] = 0;
        const char* const* list = lang == GUI_LANG_C ? c_words : lang == GUI_LANG_ASM ? asm_words : sh_words;
        int count = lang == GUI_LANG_C ? (int)(sizeof(c_words) / sizeof(c_words[0]))
            : lang == GUI_LANG_ASM     ? (int)(sizeof(asm_words) / sizeof(asm_words[0]))
                                       : (int)(sizeof(sh_words) / sizeof(sh_words[0]));
        if (lang && gui_word_in(word, list, count)) {
            return GFX_RGB(30, 70, 180);
        }
    }
    return GUI_INK;
}

/* KCED toolbar. Buttons live in the window surface, so hit-test and painter
 * share these exact constants. File actions come first, then the compiler. */
#define CODE_TOOLBAR_Y 3
#define CODE_TOOLBAR_H 26
/* Gutter and code column share one grid: 14 px margin, 44 px numbers. */
#define CODE_GUTTER_LEFT 14
#define CODE_GUTTER_WIDTH 44
#define CODE_TEXT_X (CODE_GUTTER_LEFT + CODE_GUTTER_WIDTH)
#define CODE_NEW_X 12
#define CODE_NEW_W 44
#define CODE_OPEN_X 60
#define CODE_OPEN_W 50
#define CODE_SAVE_X 114
#define CODE_SAVE_W 46
#define CODE_BUILD_X 176
#define CODE_BUILD_W 56
#define CODE_RUN_X 242
#define CODE_RUN_W 44

/* Build artefacts live in the current account's home. KFS3 treats the
 * well-known roots case-insensitively, and lowercase names also work on the
 * legacy FAT12 backend, so this path is valid for every installed user. */
static void code_build_paths(char* source, u32 capacity, char* binary, u32 binary_capacity) {
    const char* home = getenv("HOME");
    if (!home || !*home) {
        home = "/home/user";
    }
    snprintf(source, capacity, "%s/build.c", home);
    snprintf(binary, binary_capacity, "%s/build.elf", home);
}

static void code_draw(gui_window* w, gfx_surface* s, int content_y, int status_y) {
    gfx_fill(s, 8, content_y, w->width - 16, status_y - content_y - 6, GFX_WHITE);
    if (gui_theme.aqua) {
        gfx_round_frame(s, 8, content_y, w->width - 16, status_y - content_y - 6, 6, GFX_RGB(196, 199, 204));
    } else {
        gfx_bevel(s, 8, content_y, w->width - 16, status_y - content_y - 6, 0);
    }
    int ty = content_y + CODE_TOOLBAR_Y;
    gfx_button(s, CODE_NEW_X, ty, CODE_NEW_W, 20, "New", 0);
    gfx_button(s, CODE_OPEN_X, ty, CODE_OPEN_W, 20, "Open", 0);
    gfx_button(s, CODE_SAVE_X, ty, CODE_SAVE_W, 20, "Save", 0);
    /* Hairline between file actions and the compiler actions. */
    gfx_vline(s, CODE_BUILD_X - 8, ty + 2, 16, GFX_RGB(214, 217, 222));
    gfx_button(s, CODE_BUILD_X, ty, CODE_BUILD_W, 20, "Build", 0);
    gfx_button(s, CODE_RUN_X, ty, CODE_RUN_W, 20, "Run", 0);
    const char* name = w->file_path[0] ? path_basename(w->file_path) : "Untitled";
    int name_width = gfx_text_width(name);
    int name_x = w->width - 16 - name_width;
    if (name_x > CODE_RUN_X + CODE_RUN_W + 8) {
        gfx_text(s, name_x, ty + 3, name, GFX_RGB(96, 100, 108), 0);
    }
    int code_y = content_y + CODE_TOOLBAR_H;
    int columns = (w->width - CODE_TEXT_X - 12) / 12;
    int rows = (status_y - code_y - 12) / 15;
    if (columns < 8) {
        columns = 8;
    }
    if (rows < 1) {
        rows = 1;
    }
    int lang = gui_language_for_path(w->file_path);
    /* The typing path parks text_top at a huge value to mean "follow the
     * end". Clamp it here against the real line count, otherwise a short
     * document scrolls entirely out of view and typing looks broken. */
    int total_rows = 1;
    {
        int column = 0;
        for (int i = 0; i < w->text_length; ++i) {
            char ch = w->text[i];
            if (ch == '\n') {
                ++total_rows;
                column = 0;
            } else if (++column >= columns) {
                ++total_rows;
                column = 0;
            }
        }
    }
    if (w->text_top > total_rows - rows) {
        w->text_top = total_rows - rows;
    }
    if (w->text_top < 0) {
        w->text_top = 0;
    }
    u32 row = 0, line = 1;
    char buffer[128];
    u32 length = 0;
    for (int i = 0; i < w->text_length; ++i) {
        char ch = w->text[i];
        if (ch == '\n' || length >= (u32)columns) {
            if (row >= (u32)w->text_top && row - (u32)w->text_top < (u32)rows) {
                int y = code_y + 6 + (int)(row - (u32)w->text_top) * 15;
                char number[16];
                int n = number_text(number, sizeof(number), line);
                number[n] = 0;
                /* Right-aligned numbers keep the gutter edge straight. */
                gfx_text(
                    s,
                    CODE_GUTTER_LEFT + CODE_GUTTER_WIDTH - 8 - n * 12,
                    y,
                    number,
                    GFX_RGB(168, 172, 180),
                    GFX_WHITE);
                u32 run = 0;
                while (run < length) {
                    u32 ink = gui_code_ink(lang, buffer, run, length);
                    u32 end = run + 1;
                    while (end < length && gui_code_ink(lang, buffer, end, length) == ink) {
                        ++end;
                    }
                    char part[128];
                    u32 npart = 0;
                    for (u32 k = run; k < end && npart + 1 < sizeof(part); ++k) {
                        part[npart++] = buffer[k];
                    }
                    part[npart] = 0;
                    gfx_text(s, CODE_TEXT_X + (int)run * 12, y, part, ink, GFX_WHITE);
                    run = end;
                }
            }
            ++row;
            ++line;
            length = 0;
            if (ch == '\n') {
                continue;
            }
        }
        if (length + 1 < sizeof(buffer)) {
            buffer[length++] = ch;
        }
    }
    if (length && row >= (u32)w->text_top && row - (u32)w->text_top < (u32)rows) {
        /* The last line has no newline to close it. Without this terminator the
         * renderer walks into the previous line's bytes and prints garbage. */
        buffer[length] = 0;
        gfx_text(s, CODE_TEXT_X, code_y + 6 + (int)(row - (u32)w->text_top) * 15, buffer, GUI_INK, GFX_WHITE);
    }
    {
        int caret_row, caret_col;
        text_rowcol(w, columns, &caret_row, &caret_col);
        if (caret_row >= w->text_top && caret_row - w->text_top < rows) {
            int caret_x = CODE_TEXT_X + caret_col * 12;
            if (caret_x + 2 < w->width - 10) {
                gfx_fill(s, caret_x, code_y + 6 + (caret_row - w->text_top) * 15, 2, 14, GFX_RGB(40, 44, 52));
            }
        }
    }
    gfx_text(s, 12, status_y + 2, "KCED - Kintsugi Code Editor | Build ^B | Run ^R", GUI_INK, GFX_FACE);
}

/* One icon family for the whole desktop. Every tile is a rounded glass
 * square: 1px contact shadow, vertical colour ramp, top gloss, hairline
 * border, then a vector glyph. Kinds are stable ids shared by the Dock,
 * window buttons and desktop shortcuts. */
static void pictogram_glyph(gfx_surface* s, int x, int y, int size, int kind, u32 ink, u32 tile) {
    int m = size / 5;
    int w = size - 2 * m;
    int cx = x + size / 2;
    int cy = y + size / 2;
    switch (kind) {
        case 0: { /* launcher: K monogram */
            int stem_x = cx - w / 4;
            gfx_fill(s, stem_x, y + m + 1, w / 5 > 1 ? w / 5 : 2, w - 2, ink);
            gfx_line(s, stem_x + w / 5 + 1, cy - 1, x + size - m - 1, y + m + 1, 2, ink);
            gfx_line(s, stem_x + w / 5 + 1, cy + 1, x + size - m - 1, y + size - m - 1, 2, ink);
            break;
        }
        case 1: { /* file manager: folder with a tab, rounded body, depth */
            int top = y + m + w / 4;
            int body_h = y + size - m - top;
            int radius = size > 28 ? 3 : 2;
            /* Back tab, slightly darker, then the body over it. */
            gfx_round_rect(s, x + m, y + m, w * 2 / 3, w / 3, radius, ink);
            gfx_round_gradient(s, x + m, top, w, body_h, radius, gfx_blend(ink, GFX_WHITE, 26), ink);
            /* Inner paper lip: a lighter band keeps the silhouette readable on
             * both light and dark tiles. */
            gfx_round_rect(s, x + m + 2, top + 3, w - 4, body_h - 5, radius, gfx_blend(ink, GFX_WHITE, 86));
            gfx_hline(s, x + m + radius, top, w - radius * 2, gfx_blend(ink, GFX_WHITE, 150));
            gfx_hline(s, x + m + radius, y + size - m - 2, w - radius * 2, gfx_blend(ink, GFX_BLACK, 60));
            break;
        }
        case 2: { /* document: page, folded corner, ruled lines */
            int pw = w - w / 8;
            gfx_fill(s, x + m, y + m, pw, w, gfx_blend(ink, GFX_WHITE, 210));
            gfx_fill(s, x + m, y + m, pw, 2, ink);
            int fold = size / 5;
            for (int i = 0; i < fold; ++i) {
                gfx_hline(s, x + m + pw - fold + i, y + m + i, fold - i, ink);
            }
            gfx_fill(s, x + m + pw - fold, y + m, fold, fold, gfx_blend(tile, GFX_WHITE, 40));
            int line_ink = gfx_blend(tile, GFX_BLACK, 40);
            for (int row = 0; row < 4 && y + m + fold + 3 + row * (size / 8) < y + size - m - 2; ++row) {
                gfx_hline(
                    s, x + m + 3, y + m + fold + 3 + row * (size / 8), row == 3 ? pw / 2 : pw - 7, line_ink);
            }
            break;
        }
        case 3: { /* terminal: dark glass with a prompt */
            int pw = w, ph = w - 2;
            gfx_round_rect(s, x + m, y + m, pw, ph, 3, gfx_blend(GFX_BLACK, tile, 30));
            gfx_round_frame(s, x + m, y + m, pw, ph, 3, gfx_blend(ink, GFX_BLACK, 120));
            gfx_line(s, x + m + 3, y + m + 4, x + m + 5, y + m + 7, 1, ink);
            gfx_line(s, x + m + 5, y + m + 7, x + m + 3, y + m + 10, 1, ink);
            gfx_hline(s, x + m + 6, y + m + 10, w / 3, ink);
            break;
        }
        case 4: { /* display: glass screen on a stand */
            int sw = w - (size > 34 ? 4 : 2), sh = w * 2 / 3;
            gfx_round_rect(s, x + m, y + m, sw, sh, 2, ink);
            gfx_round_rect(s, x + m + 1, y + m + 1, sw - 2, sh - 2, 2, gfx_blend(tile, GFX_WHITE, 120));
            gfx_tint(s, x + m + 2, y + m + 2, sw - 4, sh / 2, GFX_WHITE, 110);
            gfx_fill(s, cx - 1, y + m + sh, 3, size / 8, ink);
            gfx_hline(s, x + m + 1, y + size - m - 1, sw - 1, ink);
            break;
        }
        case 5: { /* system: cog with eight rounded teeth and a hub */
            static const int dxs[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
            static const int dys[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
            int tooth = m + 1;
            int reach = w / 2 - 1;
            for (int i = 0; i < 8; ++i) {
                int tx = cx + dxs[i] * reach - tooth / 2;
                int ty = cy + dys[i] * reach - tooth / 2;
                gfx_round_rect(s, tx, ty, tooth, tooth, tooth / 2, ink);
            }
            gfx_disc(s, cx, cy, reach - 1, ink);
            gfx_disc(s, cx, cy, reach / 2 + 1, gfx_blend(ink, GFX_WHITE, 60));
            gfx_disc(s, cx, cy, reach / 3, tile);
            gfx_ring(s, cx, cy, reach / 3 + 1, 1, gfx_blend(tile, ink, 90));
            break;
        }
        case 6: { /* trash: lid, body, ribs */
            int body_top = y + m + w / 4;
            gfx_hline(s, x + m - 1, body_top, w + 2, ink);
            gfx_fill(s, x + m + 1, body_top - 2, w / 3, 2, ink);
            gfx_fill(s, x + m + 1, body_top + 2, w - 2, y + size - m - body_top - 2, ink);
            gfx_fill(
                s, x + m + 3, body_top + 4, w - 6, y + size - m - body_top - 5, gfx_blend(tile, ink, 45));
            for (int i = 0; i < 3; ++i) {
                gfx_vline(s, x + m + 4 + i * (w - 8) / 2, body_top + 5, size - 2 * m - 8, ink);
            }
            break;
        }
        case 7: { /* disk: shutter, label band and rail */
            gfx_round_rect(s, x + m, y + m, w, w, 2, ink);
            gfx_round_gradient(
                s,
                x + m + 1,
                y + m + 1,
                w - 2,
                w - 2,
                2,
                gfx_blend(ink, GFX_WHITE, 55),
                gfx_blend(ink, GFX_BLACK, 30));
            /* Shutter: metal plate with a rolled bottom edge. */
            gfx_fill(s, x + m + 2, y + m + 2, w / 2, w / 3, gfx_blend(tile, GFX_WHITE, 70));
            gfx_hline(s, x + m + 2, y + m + 2 + w / 3, w / 2, gfx_blend(ink, GFX_BLACK, 40));
            /* Label band across the lower half. */
            gfx_fill(s, x + m + 2, y + m + w / 2, w - 4, w / 3, gfx_blend(tile, GFX_WHITE, 150));
            gfx_hline(s, x + m + 3, y + m + w / 2 + 2, w - 6, gfx_blend(ink, GFX_BLACK, 70));
            gfx_hline(s, x + m + 3, y + m + w / 2 + 4, w / 2, gfx_blend(ink, GFX_BLACK, 40));
            break;
        }
        case 8: { /* audio: quaver */
            int stem_x = x + size - m - w / 3;
            gfx_vline(s, stem_x, y + m + 1, w - w / 4, ink);
            gfx_disc(s, stem_x - w / 5, y + size - m - w / 5, w / 5, ink);
            gfx_line(s, stem_x + 1, y + m + 1, x + size - m, y + m + 3, 2, ink);
            break;
        }
        case 9: { /* information */
            gfx_disc(s, cx, cy, w / 2, ink);
            gfx_disc(s, cx, cy, w / 2 - 2, gfx_blend(tile, GFX_WHITE, 60));
            gfx_fill(s, cx - 1, y + m + 3, 2, 3, ink);
            gfx_fill(s, cx - 1, cy - 1, 2, w / 2 - 2, ink);
            break;
        }
        case 10: { /* drawing: palette */
            gfx_round_rect(s, x + m, y + m, w, w, w / 3, gfx_blend(ink, GFX_WHITE, 150));
            gfx_disc(s, cx - w / 4, cy, 2, GFX_RGB(210, 60, 50));
            gfx_disc(s, cx + w / 4, cy, 2, GFX_RGB(50, 140, 80));
            gfx_disc(s, cx, cy + w / 4, 2, GFX_RGB(50, 90, 190));
            break;
        }
        default: { /* game: pad with a d-pad */
            gfx_round_rect(s, x + m, y + m + w / 5, w, w - w / 5, 3, ink);
            gfx_hline(s, x + m + 2, y + m + w / 5 + 2, w / 3, gfx_blend(tile, ink, 70));
            gfx_vline(s, x + m + w / 6, y + m + w / 5 + 2, w / 3, gfx_blend(tile, ink, 70));
            break;
        }
    }
}

/* At 12-17 px the detailed glyph turns to mud. Small tiles switch to a
 * bolder, lower-detail silhouette that still reads at a glance. */
static void pictogram_glyph_small(gfx_surface* s, int x, int y, int size, int kind, u32 ink, u32 tile) {
    int m = size / 4;
    int w = size - 2 * m;
    int cx = x + size / 2;
    int cy = y + size / 2;
    switch (kind) {
        case 0:
            gfx_fill(s, cx - w / 3, y + m, 2, w, ink);
            gfx_line(s, cx - w / 3 + 2, cy - 1, x + size - m, y + m, 2, ink);
            gfx_line(s, cx - w / 3 + 2, cy + 1, x + size - m, y + size - m, 2, ink);
            break;
        case 1:
            gfx_fill(s, x + m, y + m + 1, w / 2, 2, ink);
            gfx_fill(s, x + m, y + m + 3, w, w, ink);
            gfx_fill(s, x + m + 2, y + m + 5, w - 4, w - 4, gfx_blend(tile, ink, 70));
            break;
        case 2:
            gfx_fill(s, x + m, y + m, w - 1, w + 1, gfx_blend(ink, GFX_WHITE, 200));
            gfx_fill(s, x + m, y + m, 2, w + 1, ink);
            gfx_hline(s, x + m + 3, y + m + 3, w - 5, ink);
            gfx_hline(s, x + m + 3, y + m + 6, w - 5, ink);
            gfx_hline(s, x + m + 3, y + m + 9, w / 2, ink);
            break;
        case 3:
            gfx_round_rect(s, x + m, y + m, w, w, 2, gfx_blend(GFX_BLACK, tile, 40));
            gfx_line(s, x + m + 2, y + m + 3, x + m + 4, cy, 1, ink);
            gfx_line(s, x + m + 4, cy, x + m + 2, y + m + w - 2, 1, ink);
            gfx_hline(s, x + m + 5, y + m + w - 3, 3, ink);
            break;
        case 5:
            gfx_disc(s, cx, cy, w / 2, ink);
            gfx_disc(s, cx, cy, w / 5, tile);
            gfx_vline(s, cx, y + m - 1, 2, ink);
            gfx_vline(s, cx, y + size - m - 1, 2, ink);
            gfx_hline(s, x + m - 1, cy, 2, ink);
            gfx_hline(s, x + size - m - 1, cy, 2, ink);
            break;
        case 6:
            gfx_hline(s, x + m - 1, y + m + 2, w + 2, ink);
            gfx_fill(s, x + m + 1, y + m + 4, w - 2, w - 1, ink);
            gfx_vline(s, cx, y + m + 5, w - 3, gfx_blend(tile, ink, 50));
            break;
        default:
            gfx_disc(s, cx, cy, w / 2, ink);
            gfx_disc(s, cx, cy, w / 3, gfx_blend(tile, ink, 60));
            break;
    }
}

static void render_pictogram(gfx_surface* s, int x, int y, int size, int kind, u32 color) {
    if (!s || size < 12) {
        return;
    }
    int radius = size / 6;
    if (radius < 2) {
        radius = 2;
    }
    u32 ink = icon_ink(color);
    /* Contact shadow keeps tiles readable on patterned wallpapers. */
    gfx_round_rect(s, x + 1, y + 2, size, size, radius, gfx_blend(color, GFX_BLACK, 70));
    /* Glass body: light top, saturated bottom, hairline edge. */
    u32 top = gfx_blend(color, GFX_WHITE, 92);
    u32 bottom = gfx_blend(color, GFX_BLACK, 34);
    gfx_round_gradient(s, x, y, size, size, radius, top, bottom);
    gfx_round_frame(s, x, y, size, size, radius, gfx_blend(color, GFX_BLACK, 60));
    /* Gloss band across the upper 42 %. */
    int band = size * 42 / 100;
    for (int row = 0; row < band; ++row) {
        unsigned alpha = (unsigned)(110 * (band - row) / (band > 0 ? band : 1));
        gfx_tint(s, x + 2, y + 1 + row, size - 4, 1, GFX_WHITE, alpha);
    }
    if (size < 18) {
        pictogram_glyph_small(s, x, y, size, kind, ink, color);
    } else {
        pictogram_glyph(s, x, y, size, kind, ink, color);
    }
}

typedef struct {
    int x, y, kind; /* kind is a draw_pictogram() id */
    const char* label;
} desktop_icon;

/* Iconography follows the active theme so bright themes (Fruit, NeXTSTEP) and
 * muted ones (Graphite, Solar) keep the same icon language. */
static u32 desktop_icon_color(int kind) {
    switch (kind) {
        case 1:
            return gui_theme.accent;
        case 2:
            return gui_theme.success;
        case 3:
            return gui_theme.title;
        default:
            return gui_theme.shadow;
    }
}

static const desktop_icon desktop_icons[] = {
    { 22, 40,  1, "My Computer" },
    { 22, 130, 3, "Terminal"    },
    { 22, 220, 2, "Editor"      },
    { 22, 310, 6, "Trash"       }
};
#define DESKTOP_ICON_COUNT ((int)(sizeof(desktop_icons) / sizeof(desktop_icons[0])))
static int selected_icon = -1, last_icon_click = -1;
static u32 last_icon_tick;

/* Painter and hit-test share one rectangle: no more label clicks that miss. */
static void desktop_icon_rect(const desktop_icon* icon, int* x, int* y, int* width, int* height) {
    int label_width = gfx_text_width(icon->label) + 10;
    int total = label_width > 36 ? label_width : 36;
    *x = icon->x + 14 - total / 2;
    if (*x < 2) {
        *x = 2;
    }
    *y = icon->y - 2;
    *width = total;
    *height = 54;
}

static void draw_desktop_icon(gfx_surface* back, const desktop_icon* icon, int selected) {
    u32 color = desktop_icon_color(icon->kind);
    int size = gui_theme.aqua ? 28 : 18;
    draw_pictogram(back, icon->x, icon->y, size, icon->kind, color);
    int label_width = gfx_text_width(icon->label) + 12;
    int label_x = icon->x + 14 - label_width / 2;
    if (label_x < 2) {
        label_x = 2;
    }
    int label_y = icon->y + size + 2;
    if (gui_theme.aqua) {
        /* macOS shortcut label: translucent dark plate, white ink, accent
         * when selected. Legible on every wallpaper without a hard border. */
        gfx_round_rect(
            back, label_x, label_y, label_width, 17, 5, selected ? gui_theme.accent : GFX_RGB(52, 56, 64));
        if (!selected) {
            gfx_tint(back, label_x + 1, label_y + 1, label_width - 2, 15, GFX_WHITE, 18);
        }
        gfx_text(back, label_x + 6, label_y + 1, icon->label, GFX_WHITE, 0);
        if (selected) {
            int x, y, width, height;
            desktop_icon_rect(icon, &x, &y, &width, &height);
            gfx_round_frame(back, x, y, width, height, 6, gfx_blend(gui_theme.accent, GFX_WHITE, 90));
        }
        return;
    }
    /* A recessed plate keeps labels legible on light and patterned wallpapers. */
    gfx_fill(back, label_x, label_y, label_width, 16, GFX_FACE);
    gfx_bevel(back, label_x, label_y, label_width, 16, selected ? 0 : 1);
    gfx_text(back, label_x + 4, label_y + 2, icon->label, selected ? GUI_INK : gui_theme.text, GFX_FACE);
    if (selected) {
        int x, y, width, height;
        desktop_icon_rect(icon, &x, &y, &width, &height);
        gfx_bevel(back, x, y, width, height, 1);
    }
}

/* Folder silhouette for list rows and the Shelf. At 14-18 px a full glass
 * tile drowns the glyph, so list rows use the bare shape instead. */
/* Icon tiles are pure functions of (kind, size, colour). Rendering them once
 * and blitting the cached bitmap keeps the Dock, Finder rows and desktop
 * shortcuts cheap enough to repaint every frame under TCG. */
#define ICON_TILE_CACHE 24

typedef struct {
    int used, kind, size;
    u32 color;
    gfx_surface* surface;
} icon_tile;

static icon_tile icon_tiles[ICON_TILE_CACHE];
static int icon_tile_cursor;

static gfx_surface* icon_tile_get(int kind, int size, u32 color) {
    if (size < 12) {
        return 0;
    }
    for (int i = 0; i < ICON_TILE_CACHE; ++i) {
        icon_tile* tile = &icon_tiles[i];
        if (tile->used && tile->kind == kind && tile->size == size && tile->color == color) {
            return tile->surface;
        }
    }
    gfx_surface* surface = gfx_surface_create(size, size);
    if (!surface) {
        return 0;
    }
    render_pictogram(surface, 0, 0, size, kind, color);
    icon_tile* slot = &icon_tiles[icon_tile_cursor++ % ICON_TILE_CACHE];
    if (slot->surface) {
        gfx_surface_destroy(slot->surface);
    }
    slot->used = 1;
    slot->kind = kind;
    slot->size = size;
    slot->color = color;
    slot->surface = surface;
    return surface;
}

static void draw_pictogram(gfx_surface* s, int x, int y, int size, int kind, u32 color) {
    gfx_surface* tile = icon_tile_get(kind, size, color);
    if (tile) {
        gfx_blit(s, x, y, tile, 0, 0, size, size);
    }
}

static void draw_list_folder(gfx_surface* s, int x, int y, int size, u32 color) {
    if (!s || size < 8) {
        return;
    }
    int w = size;
    int h = size * 3 / 4;
    gfx_fill(s, x, y + 1, w / 2, 2, color);
    gfx_fill(s, x, y + 3, w, h - 1, color);
    gfx_fill(s, x + 2, y + 5, w - 4, h - 4, gfx_blend(color, GFX_WHITE, 120));
    gfx_hline(s, x, y + 3, w, gfx_blend(color, GFX_WHITE, 70));
}

static void draw_meter(gfx_surface* s, int x, int y, int width, int height, u32 used, u32 total, u32 color) {
    gfx_fill(s, x, y, width, height, GFX_RGB(224, 224, 224));
    gfx_bevel(s, x, y, width, height, 0);
    u32 filled = total ? used * (width - 4) / total : 0;
    if (filled > (u32)(width - 4)) {
        filled = width - 4;
    }
    gfx_fill(s, x + 2, y + 2, (int)filled, height - 4, color);
}

static void draw_monitor(gui_window* w, gfx_surface* s, int content_y, int status_y) {
    kos_desktop_info info = { 0 };
    syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0);
    ktui_stats stats = { 0 };
    syscall(9, (u32)&stats, 0, 0, 0);
    kos_disk_info disk = { 0 };
    syscall(19, (u32)&disk, 0, 0, 0);
    kos_process_info list[MAX_PROCESS_ROWS];
    int count = syscall(16, (u32)list, MAX_PROCESS_ROWS, 0, 0);
    if (count < 0) {
        count = 0;
    }
    u32 ticks = 0;
    for (int i = 0; i < count; ++i) {
        ticks += list[i].ticks;
    }
    if (++monitor_frame % 10 == 0) {
        u32 delta = ticks > monitor_previous_ticks ? ticks - monitor_previous_ticks : 0;
        monitor_cpu = delta * 100 / 10;
        if (monitor_cpu > 100) {
            monitor_cpu = 100;
        }
        monitor_previous_ticks = ticks;
    }
    gfx_fill(s, 8, content_y, w->width - 16, status_y - content_y - 6, GFX_WHITE);
    gfx_bevel(s, 8, content_y, w->width - 16, status_y - content_y - 6, 0);
    int y = content_y + 8;
    gfx_text(s, 14, y, "KMonitor - live resource usage", GFX_DARK, 0);
    char text[96];
    text_copy(text, sizeof(text), "Uptime ");
    int n = text_length(text);
    n += number_text(text + n, sizeof(text) - n, info.uptime);
    const char* tail = "s   Tasks ";
    while (*tail && n + 1 < (int)sizeof(text)) {
        text[n++] = *tail++;
    }
    n += number_text(text + n, sizeof(text) - n, info.processes);
    tail = "   CPU ";
    while (*tail && n + 1 < (int)sizeof(text)) {
        text[n++] = *tail++;
    }
    n += number_text(text + n, sizeof(text) - n, monitor_cpu);
    if (n + 2 < (int)sizeof(text)) {
        text[n++] = '%';
        text[n] = 0;
    }
    gfx_text(s, 14, y + 22, text, GFX_BLACK, 0);

    u32 ram_total = stats.ram_kib ? stats.ram_kib : info.ram_kib;
    u32 ram_used = ram_total > stats.free_pages * 4 ? ram_total - stats.free_pages * 4 : 0;
    u32 disk_used = disk.clusters > disk.free_clusters ? disk.clusters - disk.free_clusters : 0;
    int bar_width = w->width - 60;
    gfx_text(s, 14, y + 46, "RAM", GFX_BLACK, 0);
    draw_meter(s, 62, y + 44, bar_width, 16, ram_used, ram_total ? ram_total : 1, GFX_GREEN);
    gfx_text(s, 14, y + 70, "Disk", GFX_BLACK, 0);
    draw_meter(s, 62, y + 68, bar_width, 16, disk_used, disk.clusters ? disk.clusters : 1, GFX_BLUE);
    text_copy(text, sizeof(text), "Free ");
    n = text_length(text);
    n += number_text(text + n, sizeof(text) - n, stats.free_pages * 4);
    tail = " KiB of ";
    while (*tail && n + 1 < (int)sizeof(text)) {
        text[n++] = *tail++;
    }
    n += number_text(text + n, sizeof(text) - n, ram_total);
    tail = " KiB   FS: ";
    while (*tail && n + 1 < (int)sizeof(text)) {
        text[n++] = *tail++;
    }
    for (int c = 0; disk.fs[c] && n + 1 < (int)sizeof(text); ++c) {
        text[n++] = disk.fs[c];
    }
    text[n] = 0;
    gfx_text(s, 14, y + 92, text, GFX_SHADOW, 0);

    gfx_text(s, 14, y + 116, "PID     NAME                     TICKS", GFX_DARK, 0);
    /* Most active processes first: a small insertion sort over <=16 entries. */
    for (int i = 1; i < count; ++i) {
        kos_process_info current_entry = list[i];
        int j = i - 1;
        while (j >= 0 && list[j].ticks < current_entry.ticks) {
            list[j + 1] = list[j];
            --j;
        }
        list[j + 1] = current_entry;
    }
    int rows = (status_y - (y + 134)) / 16;
    for (int i = 0; i < count && i < rows && i < 8; ++i) {
        text_copy(text, sizeof(text), "");
        n = number_text(text, sizeof(text), list[i].pid);
        while (n < 8 && n + 1 < (int)sizeof(text)) {
            text[n++] = ' ';
        }
        for (int c = 0; list[i].name[c] && n + 1 < (int)sizeof(text); ++c) {
            text[n++] = list[i].name[c];
        }
        while (n < 32 && n + 1 < (int)sizeof(text)) {
            text[n++] = ' ';
        }
        number_text(text + n, sizeof(text) - n, list[i].ticks);
        gfx_text(s, 14, y + 134 + i * 16, text, i == 0 ? GFX_DARK : GFX_BLACK, 0);
    }
    gfx_text(
        s,
        10,
        status_y + 2,
        "KMonitor - F5-like automatic refresh, wheel to scroll windows",
        GUI_INK,
        GFX_FACE);
}

typedef struct {
    const char* name;
    const char* path;
    const char* description;
    int system;
} sys_service_t;

static const sys_service_t sys_services[] = {
    { "login",     "/bin/INIT.ELF",     "Session supervisor",  1 },
    { "shell",     "/bin/SHELL.ELF",    "Command interpreter", 0 },
    { "sysmon",    "/bin/KINFO.ELF",    "System monitor",      0 },
    { "mixer",     "/bin/SOUNDCTL.ELF", "Audio mixer",         0 },
    { "music",     "/bin/KMUSA.ELF",    "Music generator",     0 },
    { "terminal",  "/bin/KTERM.ELF",    "Terminal session",    0 },
    { "clockd",    "/bin/KSDAEMON.ELF", "Clock daemon",        1 },
    { "workspace", "/bin/KIWI.ELF",     "Window workspace",    0 }
};
#define SYS_SERVICE_COUNT ((int)(sizeof(sys_services) / sizeof(sys_services[0])))

static void sys_refresh(void) {
    if (++sys_refresh_frame % POLL_INTERVAL) {
        return;
    }
    sys_process_count = syscall(16, (u32)sys_processes, MAX_PROCESS_ROWS, 0, 0);
    if (sys_process_count < 0) {
        sys_process_count = 0;
    }
    for (int i = 0; i < SYS_SERVICE_COUNT; ++i) {
        if (sys_service_pids[i] <= 0) {
            continue;
        }
        int alive = 0;
        for (int j = 0; j < sys_process_count; ++j) {
            if (sys_processes[j].pid == sys_service_pids[i] && sys_processes[j].state != KOS_PROC_ZOMBIE) {
                alive = 1;
                break;
            }
        }
        if (!alive) {
            wait(sys_service_pids[i]);
            sys_service_pids[i] = 0;
        }
    }
}

static void draw_system(gui_window* w, gfx_surface* s, int content_y, int status_y) {
    sys_refresh();
    gfx_fill(s, 8, content_y, w->width - 16, status_y - content_y - 6, GFX_WHITE);
    gfx_bevel(s, 8, content_y, w->width - 16, status_y - content_y - 6, 0);
    int bar_y = content_y + 4;
    gfx_button(s, 14, bar_y, 116, 22, "Processes", w->sys_tab == 0);
    gfx_button(s, 136, bar_y, 104, 22, "Services", w->sys_tab == 1);
    gfx_button(s, w->width - 96, bar_y, 78, 22, "Refresh", 0);
    int list_y = bar_y + 30;
    int rows = (status_y - list_y - 36) / 18;
    if (rows < 1) {
        rows = 1;
    }
    if (w->sys_selected < 0) {
        w->sys_selected = 0;
    }
    char text[96];
    if (w->sys_tab == 0) {
        gfx_fill(s, 12, list_y, w->width - 28, 18, GFX_FACE);
        gfx_text(s, 16, list_y + 2, "PID   NAME              STATE  UID  TICKS", GFX_DARK, 0);
        if (w->sys_selected >= sys_process_count) {
            w->sys_selected = sys_process_count ? sys_process_count - 1 : 0;
        }
        for (int i = 0; i < sys_process_count && i < rows; ++i) {
            kos_process_info* p = &sys_processes[i];
            int y = list_y + 18 + i * 18;
            if (i == w->sys_selected) {
                gfx_fill(s, 12, y, w->width - 28, 18, GFX_DARK);
            }
            u32 color = i == w->sys_selected ? GFX_WHITE : GFX_BLACK;
            text_copy(text, sizeof(text), "");
            int n = number_text(text, sizeof(text), p->pid);
            while (n < 6 && n + 1 < (int)sizeof(text)) {
                text[n++] = ' ';
            }
            for (int c = 0; p->name[c] && n + 1 < (int)sizeof(text); ++c) {
                text[n++] = p->name[c];
            }
            while (n < 23 && n + 1 < (int)sizeof(text)) {
                text[n++] = ' ';
            }
            const char* state = kos_state_name(p->state);
            while (*state && n + 1 < (int)sizeof(text)) {
                text[n++] = *state++;
            }
            while (n < 32 && n + 1 < (int)sizeof(text)) {
                text[n++] = ' ';
            }
            n += number_text(text + n, sizeof(text) - n, p->uid);
            while (n < 39 && n + 1 < (int)sizeof(text)) {
                text[n++] = ' ';
            }
            n += number_text(text + n, sizeof(text) - n, p->ticks);
            gfx_text(s, 16, y + 2, text, color, 0);
        }
        gfx_button(s, 14, status_y - 32, 96, 24, "End task", 0);
        gfx_text(s, 122, status_y - 26, "Select a process, then End task", GFX_SHADOW, 0);
    } else {
        gfx_fill(s, 12, list_y, w->width - 28, 18, GFX_FACE);
        gfx_text(s, 16, list_y + 2, "NAME      SCOPE    STATUS   DESCRIPTION", GFX_DARK, 0);
        if (w->sys_selected >= SYS_SERVICE_COUNT) {
            w->sys_selected = SYS_SERVICE_COUNT - 1;
        }
        for (int i = 0; i < SYS_SERVICE_COUNT && i < rows; ++i) {
            const sys_service_t* svc = &sys_services[i];
            int y = list_y + 18 + i * 18;
            if (i == w->sys_selected) {
                gfx_fill(s, 12, y, w->width - 28, 18, GFX_DARK);
            }
            u32 color = i == w->sys_selected ? GFX_WHITE : GFX_BLACK;
            text_copy(text, sizeof(text), svc->name);
            int n = text_length(text);
            while (n < 11 && n + 1 < (int)sizeof(text)) {
                text[n++] = ' ';
            }
            const char* scope = svc->system ? "system" : "user";
            while (*scope && n + 1 < (int)sizeof(text)) {
                text[n++] = *scope++;
            }
            while (n < 21 && n + 1 < (int)sizeof(text)) {
                text[n++] = ' ';
            }
            const char* status = sys_service_pids[i] > 0 ? "running" : "stopped";
            while (*status && n + 1 < (int)sizeof(text)) {
                text[n++] = *status++;
            }
            while (n < 31 && n + 1 < (int)sizeof(text)) {
                text[n++] = ' ';
            }
            for (int c = 0; svc->description[c] && n + 1 < (int)sizeof(text); ++c) {
                text[n++] = svc->description[c];
            }
            text[n] = 0;
            gfx_text(s, 16, y + 2, text, color, 0);
        }
        gfx_button(s, 14, status_y - 32, 72, 24, "Start", 0);
        gfx_button(s, 92, status_y - 32, 72, 24, "Stop", 0);
        gfx_text(s, 176, status_y - 26, "System services need root rights", GFX_SHADOW, 0);
    }
    gfx_text(s, 12, status_y + 2, "KSystem - processes and services", GUI_INK, GFX_FACE);
}

/* NeXTSTEP style: the menu bar belongs to the screen, not to each window.
 * Client area therefore starts immediately below the title bar. */
static int window_title_height(void) {
    if (gui_theme.fluent) {
        return 32;
    }
    if (gui_theme.snow) {
        return 24;
    }
    return gui_theme.aqua ? 26 : 24;
}

/* Fluent caption buttons live on the right edge in three 46 px slots. */
static int fluent_caption_hit(gui_window* w, int lx, int ly) {
    if (!gui_theme.fluent || ly < 0 || ly >= 32) {
        return -1;
    }
    int slot = 46;
    int start = w->width - slot * 3;
    if (lx < start) {
        return -1;
    }
    int index = (lx - start) / slot;
    return index > 2 ? -1 : index;
}

static int window_corner_radius(void) {
    if (gui_theme.fluent) {
        return 8;
    }
    if (!gui_theme.aqua) {
        return 0;
    }
    return gui_theme.snow ? 6 : 8;
}

static int window_content_y(void) {
    return 2 + window_title_height() + 4;
}

/* Text geometry shared by the key handler, mouse clicks and redraws. */
static int editor_columns(gui_window* w) {
    int columns = w->kind == 10 ? (w->width - CODE_TEXT_X - 12) / 12 : note_columns(w);
    return columns < 8 ? 8 : columns;
}

static int editor_rows(gui_window* w) {
    int status_y = w->height - STATUS_HEIGHT;
    int content_y = window_content_y();
    int top = w->kind == 10 ? content_y + CODE_TOOLBAR_H : content_y;
    int rows = (status_y - top - 12) / 15;
    return rows < 1 ? 1 : rows;
}

static void text_scroll_into_view(gui_window* w, int columns, int rows) {
    int row, col;
    text_rowcol(w, columns, &row, &col);
    if (row < w->text_top) {
        w->text_top = row;
    }
    if (row >= w->text_top + rows) {
        w->text_top = row - rows + 1;
    }
    if (w->text_top < 0) {
        w->text_top = 0;
    }
}

/* KGED canvas == full client area. It is retained across resize/zoom, and the
 * old bitmap is copied into the new surface so drawings are never lost. */
static void kged_sync_canvas(gui_window* w) {
    if (!w || w->kind != 1) {
        return;
    }
    int canvas_y = window_content_y() + 28;
    int cw = w->width - 20;
    int ch = w->height - STATUS_HEIGHT - canvas_y - 10;
    if (cw < 40) {
        cw = 40;
    }
    if (ch < 40) {
        ch = 40;
    }
    if (w->canvas && w->canvas->width == cw && w->canvas->height == ch) {
        return;
    }
    gfx_surface* next = gfx_surface_create(cw, ch);
    if (!next) {
        return;
    }
    gfx_clear(next, GFX_WHITE);
    if (w->canvas) {
        int copy_w = w->canvas->width < cw ? w->canvas->width : cw;
        int copy_h = w->canvas->height < ch ? w->canvas->height : ch;
        gfx_blit(next, 0, 0, w->canvas, 0, 0, copy_w, copy_h);
        gfx_surface_destroy(w->canvas);
    }
    w->canvas = next;
}

static void window_surface_rebuilt(gui_window* w) {
    if (!w) {
        return;
    }
    if (w->surface) {
        gfx_surface_destroy(w->surface);
    }
    w->surface = gfx_surface_create(w->width, w->height);
    kged_sync_canvas(w);
}

/* Compact MM/DD display derived from the UNIX timestamp in kos_stat. */
static void fm_date(u32 stamp, char* out, u32 cap) {
    if (!stamp || cap < 6) {
        text_copy(out, cap, "--/--");
        return;
    }
    u32 days = stamp / 86400;
    u32 month = (days / 30) % 12 + 1;
    u32 day = days % 30 + 1;
    out[0] = '0' + month / 10;
    out[1] = '0' + month % 10;
    out[2] = '/';
    out[3] = '0' + day / 10;
    out[4] = '0' + day % 10;
    out[5] = 0;
}

static void fm_init_shelf(gui_window* w) {
    static const char* const paths[5] = { "/home/user", "/bin", "/etc", "/var/log", "/" };
    static const char* const labels[5] = { "Home", "Bin", "Etc", "Logs", "Root" };
    w->shelf_count = 5;
    w->shelf_selected = 0;
    for (int i = 0; i < 5; ++i) {
        text_copy(w->shelf[i], sizeof(w->shelf[i]), paths[i]);
        text_copy(w->shelf_label[i], sizeof(w->shelf_label[i]), labels[i]);
    }
}

/* ---- Settings document: theme, wallpaper, Dock, mixer, persistence ---- */

/* Pure pattern function: no allocations, no state, identical result for the
 * full-size wallpaper and for the small preview tiles in Settings. */
static int wallpaper_pattern(int kind, int x, int y, int scale) {
    if (scale < 4) {
        scale = 4;
    }
    switch (kind) {
        case 1:
            return (x % scale) < 2 || (y % scale) < 2;
        case 2:
            return ((x + y) % scale) < scale / 2;
        case 3:
            return ((x / scale) + (y / scale)) & 1;
        case 4:
            return (x % scale) < 3 && (y % scale) < 3;
        case 5:
            return (x / (scale / 2)) & 1;
        case 6:
            return (((x / scale) + (y / scale)) & 1) ^ (((x / (scale / 2)) + (y / (scale / 2))) & 1);
        case 7: {
            int dx = x - screen_width / 2;
            int dy = y - screen_height / 2;
            int ring = (dx * dx + dy * dy) / (scale * scale * 2);
            return (ring & 1) && (((x + y) % (scale * 2)) < scale);
        }
        default:
            return 0;
    }
}

static void wallpaper_generate(void) {
    if (!wallpaper_surface || wallpaper_surface->width != screen_width
        || wallpaper_surface->height != screen_height) {
        if (wallpaper_surface) {
            gfx_surface_destroy(wallpaper_surface);
        }
        wallpaper_surface = gfx_surface_create(screen_width, screen_height);
    }
    if (!wallpaper_surface) {
        return;
    }
    int scale = wallpaper_scale < 4 ? 4 : wallpaper_scale;
    for (int y = 0; y < screen_height; ++y) {
        u32* row = wallpaper_surface->pixels + y * screen_width;
        /* A gentle top-to-bottom shade keeps flat colours from looking like
         * an unfilled buffer and gives every pattern depth. */
        unsigned shade = (unsigned)(screen_height > 1 ? (y * 46) / (screen_height - 1) : 0);
        for (int x = 0; x < screen_width; ++x) {
            u32 base = wallpaper_pattern(wallpaper_kind, x, y, scale) ? (u32)wallpaper_color_b
                                                                      : (u32)wallpaper_color_a;
            row[x] = gfx_blend(base, GFX_BLACK, shade);
        }
    }
}

static void settings_apply(void) {
    gfx_theme_set(gfx_theme_id());
    desktop_color = gui_theme.desktop;
    if (!wallpaper_color_a) {
        wallpaper_color_a = gui_theme.desktop;
    }
    syscall(KOS_SYS_SOUND_MIXER, 0, 1, (u32)volume_master, 0);
    syscall(KOS_SYS_SOUND_MIXER, 1, 1, (u32)volume_music, 0);
    syscall(KOS_SYS_SOUND_MIXER, 2, 1, (u32)volume_effects, 0);
    wallpaper_generate();
}

static void settings_save(void) {
    char data[512];
    int n = 0;
    const char* head = "# KintsugiOS GUI settings\n";
    while (*head && n + 1 < (int)sizeof(data)) {
        data[n++] = *head++;
    }
    const char* keys[8] = {
        "theme", "wallpaper", "color_a", "color_b", "scale", "dock", "autohide", "volume"
    };
    int values[8] = { gfx_theme_id(),  wallpaper_kind, wallpaper_color_a, wallpaper_color_b,
                      wallpaper_scale, dock_size,      dock_autohide,     volume_master };
    for (int i = 0; i < 8; ++i) {
        const char* key = keys[i];
        while (*key && n + 1 < (int)sizeof(data)) {
            data[n++] = *key++;
        }
        data[n++] = '=';
        n += number_text(data + n, sizeof(data) - n, (unsigned)values[i]);
        data[n++] = '\n';
        data[n] = 0;
    }
    syscall(10, (u32) "/home/user/KGUI.CFG", (u32)data, (u32)n, 0);
}

static int config_value(const char* data, const char* key) {
    while (*data) {
        const char* line = data;
        while (*line && *line != '\n') {
            ++line;
        }
        const char* p = data;
        const char* k = key;
        while (*p && *k && *p == *k) {
            ++p;
            ++k;
        }
        if (!*k && *p == '=') {
            int value = 0;
            ++p;
            while (*p >= '0' && *p <= '9') {
                value = value * 10 + (*p++ - '0');
            }
            return value;
        }
        data = *line ? line + 1 : line;
    }
    return -1;
}

static void settings_load(void) {
    char data[512];
    int size = syscall(2, (u32) "/home/user/KGUI.CFG", 0, (u32)data, sizeof(data) - 1);
    if (size <= 0) {
        /* First boot: no configuration file yet. Apply the theme defaults,
         * including the wallpaper surface, or the desktop keeps the raw
         * desktop_color sentinel instead of the selected theme. */
        settings_apply();
        return;
    }
    data[size] = 0;
    int value;
    if ((value = config_value(data, "theme")) >= 0 && value < GUI_THEME_COUNT) {
        gfx_theme_set(value);
    }
    if ((value = config_value(data, "wallpaper")) >= 0 && value < WALLPAPER_COUNT) {
        wallpaper_kind = value;
    }
    if ((value = config_value(data, "color_a")) >= 0) {
        wallpaper_color_a = (u32)value;
    }
    if ((value = config_value(data, "color_b")) >= 0) {
        wallpaper_color_b = (u32)value;
    }
    if ((value = config_value(data, "scale")) >= 4) {
        wallpaper_scale = value;
    }
    if ((value = config_value(data, "dock")) >= 0) {
        dock_size = value > 44 ? 44 : value;
    }
    if ((value = config_value(data, "autohide")) >= 0) {
        dock_autohide = value;
    }
    if ((value = config_value(data, "volume")) >= 0) {
        volume_master = value > 100 ? 100 : value;
    }
    if (!wallpaper_color_a) {
        wallpaper_color_a = gui_theme.desktop;
    }
    if (!wallpaper_color_b) {
        wallpaper_color_b = gui_theme.accent;
    }
    settings_apply();
}

static const u32 settings_palette[10] = { GFX_RGB(0, 128, 128),  GFX_RGB(32, 38, 48),    GFX_RGB(10, 36, 106),
                                          GFX_RGB(122, 59, 46),  GFX_RGB(120, 160, 190), GFX_RGB(64, 64, 96),
                                          GFX_RGB(96, 64, 64),   GFX_RGB(48, 96, 48),    GFX_RGB(221, 72, 20),
                                          GFX_RGB(245, 240, 225) };

static int palette_index(u32 color) {
    for (int i = 0; i < 10; ++i) {
        if (settings_palette[i] == color) {
            return i;
        }
    }
    return -1;
}

/* Display mode and interface scale persist in /etc/VIDEO.CFG, which init
 * applies at boot; changing it live would resize every retained surface. */
static void apply_video_config(int mode, int font_scale) {
    unsigned char settings[5] = { 1, 5, 1, 0, 1 };
    int loaded = (int)syscall(2, (u32) "/etc/VIDEO.CFG", 0, (u32)settings, sizeof(settings));
    if (loaded < 5) {
        settings[0] = 1;
        settings[1] = 5;
        settings[2] = 1;
        settings[3] = 0;
        settings[4] = 1;
    }
    if (mode >= 0) {
        settings[0] = (unsigned char)mode;
    }
    if (font_scale >= 0) {
        settings[2] = (unsigned char)font_scale;
        settings[4] = (unsigned char)font_scale;
    }
    syscall(10, (u32) "/etc/VIDEO.CFG", (u32)settings, sizeof(settings), 0);
    toast("Display saved - applies at next start");
}

/* Shared geometry for the wallpaper chooser: the preview tile, palette
 * swatch and scale controls have exactly one definition for paint + hit-test. */

#define SET_THEME_ROW_H 22

static int settings_theme_height(void) {
    return 26 + ((GUI_THEME_COUNT + 1) / 2) * SET_THEME_ROW_H + 6;
}

static int settings_wallpaper_height(void) {
    return 26 + 2 * 74 + 4;
}

static int settings_colors_height(void) {
    return 26 + 2 * 30 + 6;
}

/* Two-column theme list: painter and hit-test share this rectangle. */
static void settings_theme_rect(int index, int panel_y, int window_width, int* x, int* y, int* w, int* h) {
    int col = index % 2, row = index / 2;
    int col_width = (window_width - 56) / 2;
    *x = 22 + col * (col_width + 12);
    *y = panel_y + 24 + row * SET_THEME_ROW_H;
    *w = col_width;
    *h = 20;
}

static void settings_wallpaper_rect(
    int index, int panel_y, int window_width, int* x, int* y, int* w, int* h) {
    int col = index % 4, row = index / 4;
    int tile_width = (window_width - 74) / 4;
    if (tile_width < 84) {
        tile_width = 84;
    }
    *x = 22 + col * (tile_width + 10);
    *y = panel_y + 24 + row * 74;
    *w = tile_width;
    *h = 56;
}

static void settings_swatch_rect(int row, int index, int panel_y, int* x, int* y, int* w, int* h) {
    *x = 104 + index * 26;
    *y = panel_y + 24 + row * 30;
    *w = 22;
    *h = 22;
}

static void settings_click(gui_window* w, int lx, int ly) {
    if (!w || w->kind != 5) {
        return;
    }
    int content_y = window_content_y();
    int panel_y = content_y + 32;
    if (ly >= content_y + 4 && ly < content_y + 26) {
        int tab_width = (w->width - 28 - 3 * 6) / 4;
        for (int i = 0; i < 4; ++i) {
            int tx = 14 + i * (tab_width + 6);
            if (lx >= tx && lx < tx + tab_width) {
                w->settings_tab = i;
                return;
            }
        }
    }
    if (w->settings_tab == 0) {
        int theme_height = settings_theme_height();
        for (int i = 0; i < GUI_THEME_COUNT; ++i) {
            int tx, ty, tw, th;
            settings_theme_rect(i, panel_y, w->width, &tx, &ty, &tw, &th);
            if (lx >= tx && lx < tx + tw && ly >= ty && ly < ty + th) {
                gfx_theme_set(i);
                gfx_font_set_smooth(gui_theme.aqua);
                wallpaper_color_a = gui_theme.desktop;
                wallpaper_color_b = gui_theme.accent;
                desktop_color = gui_theme.desktop;
                settings_apply();
                settings_save();
                toast("Theme applied");
                return;
            }
        }
        int wallpaper_y = panel_y + theme_height + 8;
        for (int i = 0; i < WALLPAPER_COUNT; ++i) {
            int px, py, pw, ph;
            settings_wallpaper_rect(i, wallpaper_y, w->width, &px, &py, &pw, &ph);
            if (lx >= px && lx < px + pw && ly >= py && ly < py + ph) {
                wallpaper_kind = i;
                wallpaper_generate();
                settings_save();
                return;
            }
        }
        int colors_y = wallpaper_y + settings_wallpaper_height() + 8;
        for (int row = 0; row < 2; ++row) {
            for (int i = 0; i < 10; ++i) {
                int px, py, pw, ph;
                settings_swatch_rect(row, i, colors_y, &px, &py, &pw, &ph);
                if (lx >= px && lx < px + pw && ly >= py && ly < py + ph) {
                    if (row == 0) {
                        wallpaper_color_a = settings_palette[i];
                    } else {
                        wallpaper_color_b = settings_palette[i];
                    }
                    wallpaper_generate();
                    settings_save();
                    return;
                }
            }
        }
        int scale_x = w->width - 168;
        if (ly >= colors_y + 46 && ly < colors_y + 68) {
            if (lx >= scale_x && lx < scale_x + 26) {
                wallpaper_scale -= 4;
                if (wallpaper_scale < 4) {
                    wallpaper_scale = 4;
                }
                wallpaper_generate();
                settings_save();
                return;
            }
            if (lx >= scale_x + 34 && lx < scale_x + 60) {
                wallpaper_scale += 4;
                if (wallpaper_scale > 128) {
                    wallpaper_scale = 128;
                }
                wallpaper_generate();
                settings_save();
                return;
            }
        }
    } else if (w->settings_tab == 1) {
        if (((lx >= 380 && lx < 404) || (lx >= 408 && lx < 432)) && ly >= panel_y + 20 && ly < panel_y + 44) {
            dock_size += lx < 400 ? -2 : 2;
            if (dock_size < 18) {
                dock_size = 18;
            }
            if (dock_size > 44) {
                dock_size = 44;
            }
            settings_save();
        } else if (lx >= 24 && lx < 174 && ly >= panel_y + 58 && ly < panel_y + 82) {
            dock_autohide = !dock_autohide;
            dock_size = dock_autohide ? 22 : 34;
            settings_save();
        } else if (lx >= 182 && lx < 312 && ly >= panel_y + 58 && ly < panel_y + 82) {
            dock_size = 34;
            dock_autohide = 0;
            settings_save();
            toast("Dock layout reset");
        }
    } else if (w->settings_tab == 2) {
        int* volumes[3] = { &volume_master, &volume_music, &volume_effects };
        for (int i = 0; i < 3; ++i) {
            int row_y = panel_y + 22 + i * 38;
            if (((lx >= 398 && lx < 422) || (lx >= 426 && lx < 450)) && ly >= row_y - 1 && ly < row_y + 23) {
                *volumes[i] += lx < 410 ? -5 : 5;
                if (*volumes[i] < 0) {
                    *volumes[i] = 0;
                }
                if (*volumes[i] > 100) {
                    *volumes[i] = 100;
                }
                settings_apply();
                settings_save();
                return;
            }
        }
        if (lx >= 24 && lx < 134 && ly >= panel_y + 140 && ly < panel_y + 164) {
            syscall(KOS_SYS_SOUND_TONE, 660, 120, 0, 0);
            toast("Test tone");
        }
    } else {
        if (ly >= panel_y + 50 && ly < panel_y + 72) {
            if (lx >= 272 && lx < 372) {
                apply_video_config(0, -1);
            } else if (lx >= 378 && lx < 478) {
                apply_video_config(1, -1);
            }
        } else if (ly >= panel_y + 78 && ly < panel_y + 100) {
            if (lx >= 272 && lx < 372) {
                apply_video_config(3, -1);
            } else if (lx >= 378 && lx < 478) {
                apply_video_config(5, -1);
            }
        } else if (ly >= panel_y + 104 && ly < panel_y + 126) {
            if (lx >= 356 && lx < 414) {
                apply_video_config(-1, 0);
            } else if (lx >= 420 && lx < 478) {
                apply_video_config(-1, 2);
            }
        } else if (lx >= 24 && lx < 124 && ly >= panel_y + 30 && ly < panel_y + 54) {
            gui_language = 0;
            syscall(KOS_SYS_LAYOUT, 0, 0, 0, 0);
        } else if (lx >= 132 && lx < 232 && ly >= panel_y + 30 && ly < panel_y + 54) {
            gui_language = 1;
            syscall(KOS_SYS_LAYOUT, 1, 0, 0, 0);
        } else if (lx >= 24 && lx < 164 && ly >= panel_y + 158 && ly < panel_y + 184) {
            settings_save();
            toast("Settings saved");
        }
    }
}

static void draw_window(gui_window* w) {
    gfx_surface* s = w->surface;
    int active = (w - windows) == focused;
    int content_y = window_content_y();
    int status_y = w->height - STATUS_HEIGHT;

    if (gui_theme.fluent) {
        /* Windows 11 window: Mica body, 8 px corners, one soft shadow and a
         * hairline that separates chrome from content. */
        int radius = 8;
        gfx_clear(s, GFX_FACE);
        gfx_round_frame(s, 0, 0, w->width, w->height, radius, GFX_RGB(202, 203, 205));
        gfx_round_rect(s, 1, 1, w->width - 2, w->height - 2, radius - 1, GFX_FACE);
        gfx_titlebar_next(s, 1, 1, w->width - 2, w->title, active);
    } else if (gui_theme.aqua) {
        /* Aqua window: pearl body inside a rounded hairline frame, with the
         * client area sunk one level below the chrome. */
        int radius = window_corner_radius();
        gfx_clear(s, GFX_FACE);
        gfx_round_frame(
            s,
            0,
            0,
            w->width,
            w->height,
            radius,
            gui_theme.snow ? GFX_RGB(128, 130, 136) : GFX_RGB(150, 154, 160));
        gfx_round_rect(s, 1, 1, w->width - 2, w->height - 2, radius - 1, GFX_FACE);
    } else {
        gfx_clear(s, GFX_FACE);
        gfx_bevel(s, 0, 0, w->width, w->height, 1);
    }
    if (gui_theme.snow) {
        /* Unified chrome: the title bar runs edge to edge inside the frame. */
        gfx_titlebar_next(s, 1, 1, w->width - 2, w->title, active);
    } else {
        gfx_titlebar_next(s, 2, 2, w->width - 4, w->title, active);
    }
    /* Status strips change (file name, counters, tabs): clear them before
     * writing so shorter strings cannot leave stale glyphs behind. */
    gfx_fill(s, 4, status_y + 1, w->width - 8, STATUS_HEIGHT - 2, GFX_FACE);

    if (w->kind == 0) {
        /* KGFM: toolbar, address bar, four-column list and a NeXTSTEP Shelf. */
        int shelf_x = w->width - 124;
        int snow = gui_theme.snow;
        if (snow) {
            gfx_gradient_v(s, 4, content_y, w->width - 8, 24, GFX_RGB(245, 245, 247), GFX_RGB(230, 231, 234));
        }
        gfx_hline(s, 4, content_y + 25, w->width - 8, snow ? GFX_RGB(191, 193, 198) : GFX_SHADOW);
        gfx_button(s, 10, content_y + 3, 52, 20, "Back", 0);
        gfx_button(s, 66, content_y + 3, 44, 20, "Up", 0);
        gfx_button(s, 114, content_y + 3, 52, 20, "New", 0);
        gfx_button(s, 170, content_y + 3, 52, 20, "View", 0);
        gfx_button(s, 226, content_y + 3, 52, 20, "Home", 0);
        int address_y = content_y + 29;
        int addr_x = 62;
        if (snow) {
            /* Finder path bar: a recessed white field with a folder token. */
            gfx_round_rect(s, addr_x, address_y, shelf_x - addr_x - 10, 20, 4, GFX_WHITE);
            gfx_round_frame(s, addr_x, address_y, shelf_x - addr_x - 10, 20, 4, GFX_RGB(186, 188, 193));
            draw_pictogram(s, addr_x + 4, address_y + 3, 14, 0, GFX_RGB(96, 156, 230));
            gfx_text_clipped(s, addr_x + 22, address_y + 3, shelf_x - addr_x - 34, w->path, GFX_BLACK, 0);
        } else {
            gfx_text(s, 12, address_y + 4, "Path", GFX_RGB(70, 74, 80), 0);
            if (gui_theme.aqua) {
                gfx_round_rect(s, addr_x, address_y, shelf_x - addr_x - 10, 20, 5, GFX_WHITE);
                gfx_round_frame(s, addr_x, address_y, shelf_x - addr_x - 10, 20, 5, GFX_RGB(182, 186, 192));
                gfx_tint(s, addr_x + 2, address_y + 1, shelf_x - addr_x - 14, 4, GFX_WHITE, 90);
            } else {
                gfx_fill(s, addr_x, address_y, shelf_x - addr_x - 10, 20, GFX_WHITE);
                gfx_bevel(s, addr_x, address_y, shelf_x - addr_x - 10, 20, 0);
            }
            gfx_text_clipped(s, addr_x + 6, address_y + 3, shelf_x - addr_x - 22, w->path, GFX_BLACK, 0);
        }
        int list_y = address_y + 28;
        int list_h = status_y - list_y - 6;
        int list_right = shelf_x - 8;
        int size_x = list_right - 196, type_x = list_right - 118, date_x = list_right - 52;
        if (size_x < 120) {
            size_x = 120;
            type_x = 190;
            date_x = 250;
        }
        if (snow) {
            gfx_gradient_v(s, 8, list_y, list_right - 4, 18, GFX_RGB(247, 248, 250), GFX_RGB(234, 235, 238));
            gfx_hline(s, 8, list_y, list_right - 4, GFX_RGB(255, 255, 255));
            gfx_hline(s, 8, list_y + 17, list_right - 4, GFX_RGB(199, 201, 206));
        } else {
            gfx_fill(s, 8, list_y, list_right - 4, 18, GFX_FACE);
            gfx_bevel(s, 8, list_y, list_right - 4, 18, 1);
        }
        gfx_text(s, 38, list_y + 3, "Name", GFX_BLACK, 0);
        gfx_text(s, size_x, list_y + 3, "Size", GFX_BLACK, 0);
        gfx_text(s, type_x, list_y + 3, "Type", GFX_BLACK, 0);
        gfx_text(s, date_x, list_y + 3, "Date", GFX_BLACK, 0);
        gfx_hline(s, 8, list_y + 18, list_right - 4, GFX_SHADOW);
        int rows_y = list_y + 20;
        int visible = (list_h - 18) / 20;
        if (visible < 1) {
            visible = 1;
        }
        if (w->top > w->entry_count - visible && w->top > 0) {
            w->top = w->entry_count - visible;
        }
        for (int i = 0; i < visible && i + w->top < w->entry_count; ++i) {
            int index = i + w->top;
            kos_long_dirent* entry = &w->entries[index];
            int y = rows_y + i * 20;
            u32 ink = index == w->selected ? GFX_WHITE : GFX_BLACK;
            if (index == w->selected) {
                if (snow) {
                    gfx_round_gradient(
                        s, 10, y, list_right - 12, 19, 3, GFX_RGB(108, 160, 232), GFX_RGB(44, 102, 198));
                    gfx_hline(s, 13, y + 1, list_right - 18, GFX_RGB(148, 188, 244));
                } else {
                    gfx_fill(s, 10, y, list_right - 12, 19, gui_theme.selection);
                }
            } else if (snow && (index & 1)) {
                gfx_fill(s, 10, y, list_right - 12, 19, GFX_RGB(246, 247, 249));
            }
            char size[16], date[8];
            number_text(size, sizeof(size), entry->stat.size);
            fm_date(entry->stat.mtime, date, sizeof(date));
            gfx_text_clipped(
                s,
                38,
                y + 2,
                size_x - 42,
                entry->name,
                ink,
                snow ? 0 : (index == w->selected ? gui_theme.selection : GFX_FACE));
            gfx_text(s, size_x, y + 2, size, ink, 0);
            gfx_text(s, type_x, y + 2, entry->stat.directory ? "DIR" : "FILE", ink, 0);
            gfx_text(s, date_x, y + 2, date, ink, 0);
            if (entry->stat.directory) {
                draw_list_folder(s, 15, y + 3, 15, snow ? GFX_RGB(84, 146, 224) : GFX_RGB(196, 160, 40));
            } else {
                draw_pictogram(s, 14, y, 18, 2, snow ? GFX_RGB(122, 130, 142) : GFX_RGB(60, 120, 180));
            }
        }
        gfx_scrollbar(
            s, list_right - (snow ? 11 : 8), list_y, list_h, w->top, w->entry_count ? w->entry_count : 1);
        if (snow) {
            gfx_round_rect(s, shelf_x, list_y, 116, list_h, 6, GFX_RGB(242, 243, 245));
            gfx_round_frame(s, shelf_x, list_y, 116, list_h, 6, GFX_RGB(198, 200, 205));
            gfx_text(s, shelf_x + 10, list_y + 5, "Shelf", GFX_RGB(70, 72, 78), 0);
        } else {
            gfx_groupbox(s, shelf_x, list_y, 116, list_h, "Shelf");
        }
        for (int i = 0; i < w->shelf_count; ++i) {
            int y = list_y + 22 + i * 30;
            if (y + 26 > list_y + list_h - 4) {
                break;
            }
            int selected = i == w->shelf_selected;
            if (selected) {
                gfx_round_gradient(
                    s, shelf_x + 6, y, 104, 25, 4, GFX_RGB(108, 160, 232), GFX_RGB(44, 102, 198));
            } else {
                gfx_fill(s, shelf_x + 6, y, 104, 25, GFX_RGB(255, 255, 255));
                gfx_bevel(s, shelf_x + 6, y, 104, 25, 0);
            }
            draw_list_folder(s, shelf_x + 10, y + 6, 13, selected ? GFX_WHITE : gui_theme.accent);
            gfx_text(s, shelf_x + 30, y + 6, w->shelf_label[i], selected ? GFX_WHITE : GFX_BLACK, 0);
        }
        char status[160];
        text_copy(status, sizeof(status), w->path);
        int n = text_length(status);
        if (snow) {
            const char* separator = "   ";
            while (*separator && n + 1 < (int)sizeof(status)) {
                status[n++] = *separator++;
            }
            n += number_text(status + n, sizeof(status) - n, (u32)w->entry_count);
            const char* items = " items";
            while (*items && n + 1 < (int)sizeof(status)) {
                status[n++] = *items++;
            }
        } else {
            const char* tail = "   [Name / Size / Type / Date]";
            while (*tail && n + 1 < (int)sizeof(status)) {
                status[n++] = *tail++;
            }
        }
        status[n] = 0;
        gfx_text(s, 12, status_y + 2, status, GUI_INK, GFX_FACE);
    } else if (w->kind == 1) {
        /* KGED: toolbar + canvas */
        int y = content_y;
        gfx_button(s, 10, y, 66, 20, "Pen", w->tool == 0);
        gfx_button(s, 82, y, 66, 20, "Erase", w->tool == 1);
        gfx_button(s, 154, y, 66, 20, "Clear", 0);
        const u32 palette[] = { GFX_BLACK, GFX_RED, GFX_RGB(0, 128, 0), gui_theme.title, GFX_RGB(255, 255, 0),
                                GFX_WHITE };
        for (int i = 0; i < 6; ++i) {
            gfx_fill(s, 228 + i * 22, y, 20, 20, palette[i]);
            gfx_bevel(s, 228 + i * 22, y, 20, 20, w->color == palette[i]);
        }
        int canvas_y = y + 28;
        gfx_fill(s, 8, canvas_y, w->width - 16, status_y - canvas_y - 6, GFX_WHITE);
        gfx_bevel(s, 8, canvas_y, w->width - 16, status_y - canvas_y - 6, 0);
        if (w->canvas) {
            gfx_blit(s, 10, canvas_y + 2, w->canvas, 0, 0, w->canvas->width, w->canvas->height);
        }
        gfx_text(s, 12, status_y + 2, "KGED - Kintsugi Graphic Editor", GUI_INK, GFX_FACE);
    } else if (w->kind == 2) {
        if (tui_window == w && tui_child_pid > 0) {
            /* TUI application presentation, drawn inside this window. */
            gfx_fill(s, 8, content_y, w->width - 16, status_y - content_y - 6, GFX_BLACK);
            int cols = 80, rows = 25;
            if (w->width - 20 < cols * 12) {
                cols = (w->width - 20) / 12;
            }
            if (status_y - content_y - 8 < rows * 15) {
                rows = (status_y - content_y - 8) / 15;
            }
            int offx = 10 + (w->width - 20 - cols * 12) / 2;
            int offy = content_y + 3 + (status_y - content_y - 8 - rows * 15) / 2;
            if (offx < 10) {
                offx = 10;
            }
            if (offy < content_y + 3) {
                offy = content_y + 3;
            }
            for (int row = 0; row < rows; ++row) {
                for (int col = 0; col < cols; ++col) {
                    gfx_cell(
                        s,
                        offx + col * 12,
                        offy + row * 15,
                        tui_cells[row][col].character,
                        tui_cells[row][col].color);
                }
            }
            gfx_text(s, 12, status_y + 2, "TUI session - q/Esc to exit", GUI_INK, GFX_FACE);
        } else {
            /* One contiguous terminal: output and the live prompt line. */
            gfx_fill(s, 8, content_y, w->width - 16, status_y - content_y - 6, GFX_BLACK);
            gfx_bevel(s, 8, content_y, w->width - 16, status_y - content_y - 6, 0);
            int line_height = 15;
            int room = (status_y - content_y - 8) / line_height;
            if (room < 2) {
                room = 2;
            }
            int visible = room - (active ? 1 : 0);
            if (w->out_top > w->out_count - visible && w->out_top > 0) {
                w->out_top = w->out_count - visible;
            }
            int drawn = 0;
            for (int i = 0; i < visible && i + w->out_top < w->out_count; ++i, ++drawn) {
                int row_y = content_y + 4 + i * line_height;
                /* Clear the whole cell row: gfx_text with a transparent
                 * background would otherwise leave tails of longer lines. */
                gfx_fill(s, 8, row_y - 1, w->width - 16, 16, GFX_BLACK);
                gfx_text(s, 14, row_y, w->output[i + w->out_top], w->output_color[i + w->out_top], 0);
            }
            if (active) {
                char line[200], typed[129];
                term_prompt_string(w, line, sizeof(line));
                text_copy(typed, sizeof(typed), w->input);
                int n = text_length(line);
                for (int i = 0; typed[i] && n + 1 < (int)sizeof(line); ++i) {
                    line[n++] = typed[i];
                }
                line[n] = 0;
                int py = content_y + 4 + drawn * line_height;
                gfx_fill(s, 8, py - 1, w->width - 16, 16, GFX_BLACK);
                gfx_text(s, 14, py, line, GFX_RGB(200, 255, 200), 0);
                gfx_fill(s, 14 + gfx_text_width(line), py, 2, 14, GFX_RGB(200, 255, 200));
            }
            gfx_text(s, 12, status_y + 2, "KGTERM - shell", GUI_INK, GFX_FACE);
        }
    } else if (w->kind == 3) {
        gfx_text(s, 20, content_y + 12, "KintsugiOS", GFX_DARK, 0);
        gfx_text(s, 20, content_y + 36, "NeXTSTEP-style workspace", GFX_BLACK, 0);
        gfx_text(s, 20, content_y + 60, "Surfaces + compositor", GFX_BLACK, 0);
        gfx_text(s, 20, content_y + 84, "KGFM KGED KGTERM KMonitor KSystem", GFX_BLACK, 0);
        gfx_text(s, 20, content_y + 108, "Drag title, resize corner", GFX_BLACK, 0);
        gfx_text(s, 12, status_y + 2, "About KGUI", GUI_INK, GFX_FACE);
    } else if (w->kind == 5) {
        static const char* const setting_tabs[4] = { "Appearance", "Dock", "Sound", "System" };
        int tab_width = (w->width - 28 - 3 * 6) / 4;
        for (int i = 0; i < 4; ++i) {
            gfx_tab(
                s,
                14 + i * (tab_width + 6),
                content_y + 4,
                tab_width,
                22,
                setting_tabs[i],
                w->settings_tab == i);
        }
        int panel_y = content_y + 32;
        if (w->settings_tab == 0) {
            int group_width = w->width - 28;
            int theme_height = settings_theme_height();
            gfx_groupbox(s, 14, panel_y, group_width, theme_height, "Theme");
            for (int i = 0; i < GUI_THEME_COUNT; ++i) {
                int tx, ty, tw, th;
                settings_theme_rect(i, panel_y, w->width, &tx, &ty, &tw, &th);
                const gui_theme_t* theme = gfx_theme_at(i);
                int selected = gfx_theme_id() == i;
                if (selected) {
                    gfx_round_gradient(
                        s, tx, ty, tw, th, 4, gui_theme.accent, gfx_blend(gui_theme.accent, GFX_BLACK, 30));
                } else {
                    gfx_round_rect(s, tx, ty, tw, th, 4, GFX_WHITE);
                    gfx_round_frame(s, tx, ty, tw, th, 4, GFX_RGB(204, 206, 212));
                }
                /* Miniature: chrome, title bar and the two accent chips. */
                gfx_round_rect(s, tx + 4, ty + 2, 18, 16, 3, theme->face);
                gfx_round_frame(s, tx + 4, ty + 2, 18, 16, 3, gfx_blend(theme->title, GFX_BLACK, 40));
                gfx_fill(s, tx + 6, ty + 4, 14, 4, theme->title);
                gfx_fill(s, tx + 6, ty + 10, 6, 3, theme->accent);
                gfx_fill(s, tx + 13, ty + 10, 7, 3, theme->selection);
                gfx_text_clipped(
                    s,
                    tx + 28,
                    ty + 3,
                    tw - 34,
                    gfx_theme_name(i),
                    selected ? GFX_WHITE : GFX_RGB(30, 30, 34),
                    0);
            }
            int wallpaper_y = panel_y + theme_height + 8;
            int wallpaper_height = settings_wallpaper_height();
            gfx_groupbox(s, 14, wallpaper_y, group_width, wallpaper_height, "Wallpaper");
            for (int i = 0; i < WALLPAPER_COUNT; ++i) {
                int px, py, pw, ph;
                settings_wallpaper_rect(i, wallpaper_y, w->width, &px, &py, &pw, &ph);
                int paint_height = ph - 15;
                for (int ty = 0; ty < paint_height; ++ty) {
                    unsigned shade = (unsigned)(paint_height > 1 ? ty * 46 / (paint_height - 1) : 0);
                    u32* row = s->pixels + (py + ty) * s->width + px;
                    for (int tx = 0; tx < pw; ++tx) {
                        u32 base = wallpaper_pattern(i, tx, ty, wallpaper_scale) ? (u32)wallpaper_color_b
                                                                                 : (u32)wallpaper_color_a;
                        row[tx] = gfx_blend(base, GFX_BLACK, shade);
                    }
                }
                gfx_fill(s, px, py + paint_height, pw, 15, GFX_FACE);
                gfx_text_clipped(
                    s, px + 3, py + paint_height + 1, pw - 6, wallpaper_names[i], GUI_INK, GFX_FACE);
                if (wallpaper_kind == i) {
                    gfx_round_frame(s, px - 1, py - 1, pw + 2, ph + 2, 5, gui_theme.accent);
                } else {
                    gfx_round_frame(s, px, py, pw, ph, 4, GFX_RGB(198, 200, 206));
                }
            }
            int colors_y = wallpaper_y + wallpaper_height + 8;
            int colors_height = settings_colors_height();
            gfx_groupbox(s, 14, colors_y, group_width, colors_height, "Colors and scale");
            static const char* const row_labels[2] = { "Top", "Bottom" };
            for (int row = 0; row < 2; ++row) {
                gfx_text(s, 22, colors_y + 28 + row * 30, row_labels[row], GFX_RGB(58, 62, 68), 0);
                for (int i = 0; i < 10; ++i) {
                    int px, py, pw, ph;
                    settings_swatch_rect(row, i, colors_y, &px, &py, &pw, &ph);
                    gfx_round_rect(s, px, py, pw, ph, 3, settings_palette[i]);
                    u32 current = row ? (u32)wallpaper_color_b : (u32)wallpaper_color_a;
                    if (palette_index(current) == i) {
                        gfx_round_frame(s, px - 2, py - 2, pw + 4, ph + 4, 5, gui_theme.accent);
                    } else {
                        gfx_round_frame(s, px, py, pw, ph, 3, gfx_blend(settings_palette[i], GFX_BLACK, 60));
                    }
                }
            }
            int scale_x = w->width - 168;
            gfx_text(s, scale_x, colors_y + 28, "Scale", GFX_RGB(58, 62, 68), 0);
            gfx_button(s, scale_x, colors_y + 46, 26, 22, "-", 0);
            gfx_button(s, scale_x + 34, colors_y + 46, 26, 22, "+", 0);
            char scale_text[16];
            number_text(scale_text, sizeof(scale_text), (unsigned)wallpaper_scale);
            gfx_text(s, scale_x + 70, colors_y + 50, scale_text, GUI_INK, 0);
        } else if (w->settings_tab == 1) {
            gfx_groupbox(s, 14, panel_y, w->width - 28, 120, "Dock");
            gfx_text(s, 24, panel_y + 26, "Icon size", GFX_BLACK, 0);
            gfx_slider(s, 110, panel_y + 22, 260, 24, dock_size, 44, 1);
            gfx_button(s, 380, panel_y + 20, 24, 24, "-", 0);
            gfx_button(s, 408, panel_y + 20, 24, 24, "+", 0);
            gfx_button(
                s, 24, panel_y + 58, 150, 24, dock_autohide ? "Compact: on" : "Compact: off", dock_autohide);
            gfx_button(s, 182, panel_y + 58, 130, 24, "Reset layout", 0);
            gfx_text(s, 24, panel_y + 94, "Pinned: KGFM, KGED, KGTERM, KMonitor, KSystem", GFX_SHADOW, 0);
            gfx_groupbox(s, 14, panel_y + 130, w->width - 28, 60, "Behavior");
            gfx_text(
                s,
                24,
                panel_y + 156,
                "Pinned tiles launch apps; running apps stay in the Dock.",
                GFX_BLACK,
                0);
        } else if (w->settings_tab == 2) {
            gfx_groupbox(s, 14, panel_y, w->width - 28, 164, "Sound mixer");
            static const char* const channels[3] = { "Master", "Music (FM)", "Effects" };
            int* volumes[3] = { &volume_master, &volume_music, &volume_effects };
            for (int i = 0; i < 3; ++i) {
                int row_y = panel_y + 22 + i * 38;
                gfx_text(s, 24, row_y + 4, channels[i], GFX_BLACK, 0);
                gfx_slider(s, 130, row_y, 260, 22, *volumes[i], 100, 1);
                gfx_button(s, 398, row_y - 1, 24, 24, "-", 0);
                gfx_button(s, 426, row_y - 1, 24, 24, "+", 0);
                char value[8];
                int vn = number_text(value, sizeof(value), (unsigned)*volumes[i]);
                while (vn < 3 && vn + 1 < (int)sizeof(value)) {
                    value[vn++] = ' ';
                }
                value[vn] = 0;
                gfx_text(s, 456, row_y + 4, value, GFX_BLACK, 0);
            }
            gfx_button(s, 24, panel_y + 140, 110, 24, "Test sound", 0);
            u32 audio[3] = { 0 };
            syscall(KOS_SYS_SOUND_INFO, (u32)audio, 0, 0, 0);
            gfx_text(
                s,
                184,
                panel_y + 146,
                audio[2] ? "OPL2 FM synthesizer" : "PC speaker fallback",
                GFX_SHADOW,
                0);
        } else {
            gfx_groupbox(s, 260, panel_y, 226, 154, "Display and scale");
            kos_desktop_info dinfo = { 0 };
            syscall(KOS_SYS_DESKTOP, (u32)&dinfo, 0, 0, 0);
            char mode_text[32];
            int mn = 0;
            const char* mhead = "Current: ";
            while (*mhead && mn + 1 < (int)sizeof(mode_text)) {
                mode_text[mn++] = *mhead++;
            }
            mn += number_text(mode_text + mn, sizeof(mode_text) - mn, dinfo.width);
            if (mn + 1 < (int)sizeof(mode_text)) {
                mode_text[mn++] = 'x';
            }
            mn += number_text(mode_text + mn, sizeof(mode_text) - mn, dinfo.height);
            mode_text[mn] = 0;
            gfx_text(s, 272, panel_y + 24, mode_text, GFX_BLACK, 0);
            gfx_button(s, 272, panel_y + 50, 100, 22, "1024x768", 0);
            gfx_button(s, 378, panel_y + 50, 100, 22, "1280x800", 0);
            gfx_button(s, 272, panel_y + 78, 100, 22, "1600x900", 0);
            gfx_button(s, 378, panel_y + 78, 100, 22, "1920x1080", 0);
            gfx_text(s, 272, panel_y + 108, "Font size", GFX_DARK, 0);
            gfx_button(s, 356, panel_y + 104, 58, 22, "Small", 0);
            gfx_button(s, 420, panel_y + 104, 58, 22, "Large", 0);
            gfx_text(s, 24, panel_y + 8, "Language", GFX_DARK, 0);
            gfx_button(s, 24, panel_y + 30, 100, 24, "English", !gui_language);
            gfx_button(s, 132, panel_y + 30, 100, 24, "Russian", gui_language);
            gfx_text(s, 24, panel_y + 68, "Accounts", GFX_DARK, 0);
            int shown = settings_user_count < 4 ? settings_user_count : 4;
            for (int i = 0; i < shown; ++i) {
                gfx_text(s, 24, panel_y + 92 + i * 16, settings_users[i], GFX_BLACK, 0);
            }
            gfx_button(s, 24, panel_y + 158, 140, 26, "Save settings", 0);
            gfx_text(s, 176, panel_y + 164, "KintsugiOS GUI framework v0.8", GFX_SHADOW, 0);
        }
        gfx_text(s, 12, status_y + 2, "Settings - appearance, Dock, mixer, system", GUI_INK, GFX_FACE);
    } else if (w->kind == 6) {
        gfx_text(s, 14, content_y + 6, "Root password:", GFX_BLACK, 0);
        gfx_fill(s, 14, content_y + 24, w->width - 28, 22, GFX_WHITE);
        gfx_bevel(s, 14, content_y + 24, w->width - 28, 22, 0);
        int n = 0;
        while (w->admin_password[n]) {
            gfx_text(s, 20 + n * 12, content_y + 28, "*", GFX_BLACK, 0);
            ++n;
        }
        gfx_text(s, 14, content_y + 56, "Command:", GFX_BLACK, 0);
        gfx_fill(s, 14, content_y + 74, w->width - 28, 22, GFX_WHITE);
        gfx_bevel(s, 14, content_y + 74, w->width - 28, 22, 0);
        gfx_text(s, 20, content_y + 78, w->admin_command, GFX_BLACK, 0);
        gfx_button(s, 14, content_y + 104, 80, 24, "Run", 0);
        gfx_text(s, 104, content_y + 110, "Tab switches fields, Enter runs", GFX_BLACK, 0);
        gfx_fill(s, 14, content_y + 136, w->width - 28, status_y - content_y - 142, GFX_WHITE);
        gfx_bevel(s, 14, content_y + 136, w->width - 28, status_y - content_y - 142, 0);
        gfx_text(s, 20, content_y + 142, w->admin_output, GFX_BLACK, 0);
        gfx_text(s, 12, status_y + 2, "kadms - Kintsugi Administration Service", GUI_INK, GFX_FACE);
    } else if (w->kind == 7) {
        gfx_fill(s, 8, content_y, w->width - 16, status_y - content_y - 6, GFX_WHITE);
        gfx_bevel(s, 8, content_y, w->width - 16, status_y - content_y - 6, 0);
        gfx_text(s, 20, content_y + 24, "Recycle Bin is empty.", GFX_BLACK, 0);
        gfx_text(s, 20, content_y + 48, "Deleted files would appear here.", GFX_SHADOW, 0);
        gfx_text(s, 12, status_y + 2, "Recycle Bin", GUI_INK, GFX_FACE);
    } else if (w->kind == 8) {
        draw_monitor(w, s, content_y, status_y);
    } else if (w->kind == 9) {
        draw_system(w, s, content_y, status_y);
    } else if (w->kind == 10) {
        code_draw(w, s, content_y, status_y);
    } else {
        gfx_fill(s, 8, content_y, w->width - 16, status_y - content_y - 6, GFX_WHITE);
        gfx_bevel(s, 8, content_y, w->width - 16, status_y - content_y - 6, 0);
        note_draw(w, s, content_y, status_y);
        char info[80];
        int n = 0;
        const char* head = w->file_path[0] ? w->file_path : "[unsaved]";
        while (*head && n + 1 < (int)sizeof(info)) {
            info[n++] = *head++;
        }
        const char* suffix = " - ";
        while (*suffix && n + 1 < (int)sizeof(info)) {
            info[n++] = *suffix++;
        }
        n += number_text(info + n, sizeof(info) - n, (unsigned)w->text_length);
        if (n + 6 < (int)sizeof(info)) {
            const char* tail = " chars";
            while (*tail && n + 1 < (int)sizeof(info)) {
                info[n++] = *tail++;
            }
        }
        info[n] = 0;
        int info_width = gfx_text_width(info);
        gfx_text(s, w->width - info_width - 14, status_y + 2, info, GUI_INK, GFX_FACE);
        gfx_text(s, 12, status_y + 2, "Notepad", GUI_INK, GFX_FACE);
    }
    gfx_hline(s, 4, status_y, w->width - 8, GFX_WHITE);
    /* resize grip */
    gfx_fill(s, w->width - 14, w->height - 14, 12, 12, GFX_FACE);
    gfx_hline(s, w->width - 12, w->height - 4, 8, GFX_SHADOW);
    gfx_hline(s, w->width - 10, w->height - 8, 6, GFX_SHADOW);
    gfx_hline(s, w->width - 8, w->height - 12, 4, GFX_SHADOW);
}

/* NeXTSTEP-style application menu bar. Menus describe the *active* document,
 * not the window that happens to own the pixels (AppKit responder principle). */
static const char* const global_menu_titles[4] = { "File", "Edit", "View", "Help" };

static int global_menu_count(int column) {
    if (column == 0) {
        return 5;
    }
    if (column == 3) {
        return 2;
    }
    return 4;
}

static int global_menu_enabled(gui_window* w, int column) {
    if (!w || !w->used) {
        return column == 3;
    }
    if (w->kind == 0) {
        return column != 1;
    }
    if (w->kind == 2) {
        return column != 2;
    }
    return 1;
}

/* Application name for the global menu bar, derived from the window kind.
 * Aqua shows the owning application, not the document title. */
static const char* window_app_name(const gui_window* w) {
    switch (w->kind) {
        case 0:
            return "Finder";
        case 1:
            return "Preview";
        case 2:
            return "Terminal";
        case 3:
            return "About";
        case 4:
            return "TextEdit";
        case 5:
            return "Settings";
        case 8:
            return "Monitor";
        case 9:
            return "System";
        case 10:
            return "KCED";
        default:
            return "KintsugiOS";
    }
}

/* Shared Aqua surface for menus, sheets and popovers: soft shadow under a
 * rounded pearl panel with a hairline border. The 4 px shadow margin matches
 * overlay_bounds(), so closing a panel never leaves a grey fringe. */
static void aqua_panel(gfx_surface* back, int x, int y, int width, int height, int radius) {
    gfx_soft_shadow(back, x, y, width, height, radius, 4);
    gfx_round_rect(back, x, y, width, height, radius, GFX_RGB(150, 154, 160));
    gfx_round_rect(back, x + 1, y + 1, width - 2, height - 2, radius - 1, GFX_RGB(250, 250, 251));
}

static void aqua_menu_row(
    gfx_surface* back, int x, int y, int width, int height, const char* label, int hovered, int enabled) {
    if (hovered) {
        gfx_round_gradient(
            back, x, y, width, height, 4, gui_theme.accent, gfx_blend(gui_theme.accent, GFX_BLACK, 28));
    }
    gfx_text_clipped(
        back,
        x + 8,
        y + (height - 15) / 2,
        width - 14,
        label,
        hovered ? GFX_WHITE : (enabled ? GFX_RGB(28, 28, 32) : GFX_RGB(158, 160, 164)),
        0);
}

/* System menu badge: a small dark tile with the letter K, matching the
 * Aqua "K" capsule in the other themes. */
static void draw_system_mark(gfx_surface* surface, int x, int y) {
    gfx_round_rect(surface, x, y, 20, 16, 4, GFX_RGB(72, 78, 90));
    gfx_round_frame(surface, x, y, 20, 16, 4, GFX_RGB(40, 44, 54));
    gfx_text_clipped(surface, x + 6, y + 1, 12, "K", GFX_WHITE, 0);
}

static void draw_menu_bar(gfx_surface* back) {
    gui_window* active = focused >= 0 && zvalid(focused) ? &windows[focused] : 0;
    if (gui_theme.snow) {
        /* Snow Leopard menu bar: one pearl gradient, a bright top edge, a
         * single dark rule and the system menu badge at the leading corner. */
        gfx_gradient_v(
            back, 0, 0, screen_width, MENUBAR_HEIGHT, GFX_RGB(251, 251, 252), GFX_RGB(224, 225, 228));
        gfx_hline(back, 0, 0, screen_width, GFX_RGB(255, 255, 255));
        gfx_hline(back, 0, MENUBAR_HEIGHT - 1, screen_width, GFX_RGB(146, 148, 154));
        draw_system_mark(back, 8, 4);
        const char* app = active ? window_app_name(active) : "KintsugiOS";
        int menu_x = 36;
        gfx_text_clipped(back, menu_x, 6, 132, app, GFX_RGB(18, 18, 20), 0);
        menu_x += gfx_text_width(app) + 18;
        for (int i = 0; i < 4; ++i) {
            int enabled = global_menu_enabled(active, i);
            int open = global_menu_column == i;
            int label_width = gfx_text_width(global_menu_titles[i]);
            if (open) {
                gfx_round_gradient(
                    back,
                    menu_x - 5,
                    2,
                    label_width + 12,
                    20,
                    4,
                    gui_theme.accent,
                    gfx_blend(gui_theme.accent, GFX_BLACK, 28));
                gfx_text(back, menu_x, 5, global_menu_titles[i], GFX_WHITE, 0);
            } else {
                gfx_text(
                    back,
                    menu_x,
                    6,
                    global_menu_titles[i],
                    enabled ? GFX_RGB(24, 24, 28) : GFX_RGB(156, 158, 162),
                    0);
            }
            menu_x += label_width + 18;
        }
    } else if (gui_theme.fluent) {
        /* Windows 11 menu bar: Mica strip, quiet labels, the open menu is an
         * accent underline rather than a dark capsule. */
        gfx_mica(back, 0, 0, screen_width, MENUBAR_HEIGHT, GFX_RGB(243, 243, 243), GFX_RGB(246, 246, 247), 4);
        gfx_hline(back, 0, MENUBAR_HEIGHT - 1, screen_width, GFX_RGB(228, 228, 229));
        gfx_round_rect(back, 8, 4, 24, 16, 4, gui_theme.accent);
        gfx_text_clipped(back, 14, 5, 16, "K", GFX_WHITE, 0);
        const char* app = active ? window_app_name(active) : "KintsugiOS";
        int menu_x = 40;
        gfx_text_clipped(back, menu_x, 7, 132, app, GFX_RGB(28, 28, 28), 0);
        menu_x += gfx_text_width(app) + 16;
        for (int i = 0; i < 4; ++i) {
            int enabled = global_menu_enabled(active, i);
            int open = global_menu_column == i;
            int label_width = gfx_text_width(global_menu_titles[i]);
            if (open) {
                gfx_fill(back, menu_x - 5, 1, label_width + 12, MENUBAR_HEIGHT - 2, GFX_RGB(233, 236, 240));
                gfx_fill(back, menu_x - 2, MENUBAR_HEIGHT - 3, label_width + 6, 2, gui_theme.accent);
                gfx_text(back, menu_x, 7, global_menu_titles[i], GFX_RGB(20, 20, 20), 0);
            } else {
                gfx_text(
                    back,
                    menu_x,
                    7,
                    global_menu_titles[i],
                    enabled ? GFX_RGB(34, 34, 34) : GFX_RGB(160, 160, 162),
                    0);
            }
            menu_x += label_width + 18;
        }
    } else if (gui_theme.aqua) {
        /* Aqua menu bar: light chrome, hairline, selected item capsule. */
        gfx_gradient_v(
            back, 0, 0, screen_width, MENUBAR_HEIGHT, GFX_RGB(248, 248, 249), GFX_RGB(233, 233, 235));
        gfx_hline(back, 0, 0, screen_width, GFX_RGB(255, 255, 255));
        gfx_hline(back, 0, MENUBAR_HEIGHT - 1, screen_width, GFX_RGB(176, 178, 182));
        /* Leading "K" badge: the system menu. */
        gfx_capsule(back, 6, 3, 26, 18, GFX_RGB(96, 150, 220), GFX_RGB(40, 96, 178), GFX_RGB(32, 78, 146));
        gfx_text_clipped(back, 13, 5, 16, "K", GFX_WHITE, 0);
        /* macOS order: application name first, then its menus. */
        const char* app = active ? window_app_name(active) : "KintsugiOS";
        int menu_x = 42;
        gfx_text_clipped(back, menu_x, 6, 132, app, GFX_RGB(20, 20, 24), 0);
        menu_x += gfx_text_width(app) + 18;
        for (int i = 0; i < 4; ++i) {
            int enabled = global_menu_enabled(active, i);
            int open = global_menu_column == i;
            int label_width = gfx_text_width(global_menu_titles[i]);
            if (open) {
                gfx_round_gradient(
                    back,
                    menu_x - 5,
                    2,
                    label_width + 12,
                    20,
                    4,
                    gui_theme.accent,
                    gfx_blend(gui_theme.accent, GFX_BLACK, 28));
                gfx_text(back, menu_x, 5, global_menu_titles[i], GFX_WHITE, 0);
            } else {
                gfx_text(
                    back,
                    menu_x,
                    6,
                    global_menu_titles[i],
                    enabled ? GFX_RGB(28, 28, 32) : GFX_RGB(158, 160, 164),
                    0);
            }
            menu_x += label_width + 18;
        }
    } else {
        gfx_fill(back, 0, 0, screen_width, MENUBAR_HEIGHT, GFX_FACE);
        gfx_hline(back, 0, MENUBAR_HEIGHT - 1, screen_width, GFX_SHADOW);
        /* NeXTSTEP menu bar: quiet text labels, inverted only while open. */
        gfx_fill(back, 4, 3, 28, 18, GFX_FACE);
        gfx_bevel(back, 4, 3, 28, 18, menu == 1 || menu == 2 || menu == 6 ? 0 : 1);
        gfx_text_clipped(back, 11, 5, 16, "K", GFX_DARK, GFX_FACE);
        for (int i = 0; i < 4; ++i) {
            int x = 42 + i * 64;
            int enabled = global_menu_enabled(active, i);
            int open = global_menu_column == i;
            if (open) {
                gfx_fill(back, x - 4, 2, 60, 20, gui_theme.selection);
                gfx_text_clipped(back, x, 5, 54, global_menu_titles[i], GFX_WHITE, gui_theme.selection);
            } else {
                gfx_text_clipped(
                    back, x, 5, 58, global_menu_titles[i], enabled ? GFX_BLACK : GFX_SHADOW, GFX_FACE);
            }
        }
        if (active && active->title[0]) {
            gfx_text_clipped(back, 300, 5, 420, active->title, GFX_DARK, GFX_FACE);
        }
    }
    const kos_desktop_info* info = desktop_info_snapshot();
    char status[48];
    text_copy(status, sizeof(status), gui_language ? "RU" : "EN");
    int n = text_length(status);
    const char* separator = "   RAM ";
    while (*separator && n + 1 < (int)sizeof(status)) {
        status[n++] = *separator++;
    }
    n += number_text(status + n, sizeof(status) - n, info->free_kib);
    const char* suffix = " KiB   ";
    while (*suffix && n + 1 < (int)sizeof(status)) {
        status[n++] = *suffix++;
    }
    unsigned seconds = info->uptime;
    n += number_text(status + n, sizeof(status) - n, seconds >= 60 ? seconds / 60 : seconds);
    if (n + 1 < (int)sizeof(status)) {
        status[n++] = seconds >= 60 ? 'm' : 's';
        status[n] = 0;
    }
    if (gui_theme.aqua) {
        gfx_text_small(back, screen_width - 8 - gfx_text_small_width(status), 9, status, GUI_INK, 0);
    } else {
        gfx_text(back, screen_width - 8 - gfx_text_width(status), 5, status, GUI_INK, 0);
    }

    if (global_menu_column >= 0) {
        static const char* const items[4][5] = {
            { "New",        "Open",          "Save",        "Save As...",  "Close" },
            { "Cut",        "Copy",          "Paste",       "Select All",  0       },
            { "Refresh",    "Status Bar",    "Large Icons", "Small Icons", 0       },
            { "About KGUI", "Keyboard help", 0,             0,             0       }
        };
        int count = global_menu_count(global_menu_column);
        int width = 152, height = count * 18 + 4;
        int x = 42 + global_menu_column * 64;
        int y = MENUBAR_HEIGHT;
        gfx_fill(back, x + 2, y + 2, width, height, GFX_SHADOW);
        gfx_fill(back, x, y, width, height, GFX_FACE);
        gfx_bevel(back, x, y, width, height, 1);
        for (int i = 0; i < count; ++i) {
            gfx_text_clipped(
                back, x + 8, y + 4 + i * 18, width - 16, items[global_menu_column][i], GUI_INK, GFX_FACE);
        }
    }
}

/* Bottom Dock: running applications as tiles, system tray on the right. */
/* Dock geometry is shared by the painter and the hit-test so icons never
 * drift away from their click targets. */
static void dock_layout(int* start_x, int* pinned_count, int* running_count) {
    int running = 0;
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (windows[i].used) {
            ++running;
        }
    }
    /* The tray owns the right edge. Capacity uses the same slot constant as
     * the painter and the hit-test, so no tile can slide under the tray. */
    int tray_x = screen_width - TRAY_WIDTH;
    int available = tray_x - 16;
    int capacity = available / DOCK_SLOT;
    if (capacity < 9) {
        capacity = 9;
    }
    if (running > capacity - 7) {
        running = capacity - 7;
    }
    int slots = 6 + 1 + running; /* separator owns one slot */
    int width = slots * DOCK_SLOT;
    int x = 8 + (available - width) / 2;
    if (x < 8) {
        x = 8;
    }
    *start_x = x;
    *pinned_count = 6;
    *running_count = running;
}

static int dock_icon_size(void) {
    return dock_size < 18 ? 18 : dock_size > 44 ? 44 : dock_size;
}

/* Floating slab: hugs the tiles instead of spanning the screen. */
static void dock_panel_rect(int* out_x, int* out_y, int* out_w, int* out_h) {
    int start_x, pinned_count, running_count;
    dock_layout(&start_x, &pinned_count, &running_count);
    int slots = pinned_count + 1 + running_count;
    *out_x = start_x - 10;
    *out_y = screen_height - DOCK_HEIGHT + 2;
    /* Auto-hide keeps a 6 px sliver visible; reaching the bottom edge brings
     * the slab back. Painter and hit-test share this exact Y. */
    if (dock_autohide && gui_mouse.y < screen_height - 8) {
        *out_y += DOCK_HEIGHT - 8;
    }
    *out_w = slots * DOCK_SLOT + 20;
    *out_h = DOCK_HEIGHT - 8;
}

static int dock_slot_size(int key, int icon) {
    int size = key == dock_mag_key ? icon + (icon / 2 * dock_mag) / 100 : icon;
    int maximum = DOCK_HEIGHT - DOCK_REFLECTION - 10;
    if (size > maximum) {
        size = maximum;
    }
    /* Even steps: a continuously changing size forced a fresh pictogram render
     * for every mouse packet, which is what made the Dock hover stutter. */
    return size & ~1;
}

/* NeXTSTEP dock behaviour: the tile under the pointer magnifies. Return a
 * stable key: 0..5 pinned, 100+index for a running window, -1 for none. */
static int dock_hovered_index(void) {
    int panel_x, panel_y, panel_w, panel_h;
    dock_panel_rect(&panel_x, &panel_y, &panel_w, &panel_h);
    int start_x, pinned_count, running_count;
    dock_layout(&start_x, &pinned_count, &running_count);
    if (gui_mouse.y < panel_y || gui_mouse.y >= panel_y + panel_h) {
        return -1;
    }
    int slot = (gui_mouse.x - start_x) / DOCK_SLOT;
    if (gui_mouse.x < start_x || slot < 0 || slot >= pinned_count + 1 + running_count) {
        return -1;
    }
    if (slot < pinned_count) {
        return slot;
    }
    if (slot == pinned_count) {
        return -1; /* separator */
    }
    int wanted = slot - pinned_count - 1;
    int drawn = 0;
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        int index = zorder[i];
        if (!zvalid(index) || !windows[index].used) {
            continue;
        }
        if (drawn == wanted) {
            return 100 + index;
        }
        ++drawn;
    }
    return -1;
}

/* One easing state for the magnified tile. Switching targets first retracts
 * the old one, which prevents two tiles from growing at once. Returns 1 while
 * the animation is still in progress. */
static int dock_tick(void) {
    int target = (menu || context_open) ? -1 : dock_hovered_index();
    int animating = 0;
    if (dock_bounce_frame < 10) {
        ++dock_bounce_frame;
        animating = 1;
        if (dock_bounce_frame >= 10) {
            dock_bounce_key = -1;
        }
    }
    dock_hover_key = target;
    if (dock_mag_key != target && dock_mag > 0) {
        dock_mag -= (dock_mag + 7) / 8;
        animating = 1;
        if (dock_mag == 0) {
            dock_mag_key = target;
        }
    } else if (dock_mag_key == target && target >= 0 && dock_mag < 100) {
        dock_mag += (100 - dock_mag + 7) / 8;
        animating = 1;
    } else if (target < 0) {
        dock_mag_key = -1;
    }
    return animating;
}

/* Desktop statistics and the RTC are both syscalls. The menu bar and the tray
 * repaint on almost every frame, so they read a snapshot refreshed 1-2 times
 * per second instead of crossing the kernel boundary each time. */
static kos_desktop_info desktop_info_cache;
static u32 desktop_info_stamp;
static int desktop_info_started;

static const kos_desktop_info* desktop_info_snapshot(void) {
    if (!desktop_info_started || gui_frame - desktop_info_stamp >= 30) {
        desktop_info_started = 1;
        desktop_info_stamp = gui_frame;
        memset(&desktop_info_cache, 0, sizeof(desktop_info_cache));
        syscall(KOS_SYS_DESKTOP, (u32)&desktop_info_cache, 0, 0, 0);
    }
    return &desktop_info_cache;
}

/* Real system time from the CMOS RTC, with an uptime-based fallback when the
 * RTC is not available (so the tray clock is never blank). */
static void system_clock_text(char* out, u32 cap) {
    if (cap < 9) {
        return;
    }
    u32 packed = (u32)syscall(KOS_SYS_RTC, 0, 0, 0, 0);
    unsigned hour = packed >> 16, minute = (packed >> 8) & 0xff, second = packed & 0xff;
    if (!packed) {
        kos_desktop_info info = { 0 };
        syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0);
        hour = info.uptime / 3600;
        minute = (info.uptime / 60) % 60;
        second = info.uptime % 60;
    }
    out[0] = '0' + (hour / 10) % 10;
    out[1] = '0' + hour % 10;
    out[2] = ':';
    out[3] = '0' + minute / 10;
    out[4] = '0' + minute % 10;
    out[5] = ':';
    out[6] = '0' + second / 10;
    out[7] = '0' + second % 10;
    out[8] = 0;
}

static char clock_cache[9];
static u32 clock_stamp;
static int clock_started;

static const char* system_clock_cached(void) {
    if (!clock_started || gui_frame - clock_stamp >= 25) {
        clock_started = 1;
        clock_stamp = gui_frame;
        system_clock_text(clock_cache, sizeof(clock_cache));
    }
    return clock_cache;
}

static int window_pictogram_kind(const gui_window* w) {
    switch (w->kind) {
        case 0:
            return 1;
        case 1:
        case 4:
            return 2;
        case 2:
            return 3;
        case 8:
            return 4;
        case 9:
            return 5;
        default:
            return 1;
    }
}

/* The Dock shelf (shadow, gradient, hairline, tray pill) only changes with the
 * theme, the wallpaper or the panel rectangle, but hover magnification used to
 * repaint it on every frame. Render it once into a cached surface and blit. */
#define DOCK_CACHE_MARGIN 5
static gfx_surface* dock_cache;
static int dock_cache_x, dock_cache_y, dock_cache_w, dock_cache_h;
static int dock_cache_theme = -1;
static gfx_surface* dock_cache_wallpaper;
static u32 dock_cache_desktop;

static void dock_chrome(
    gfx_surface* target, int ox, int oy, int width, int height, int base_y, int live_panel_y) {
    int base_rel = oy + (base_y - live_panel_y);
    if (gui_theme.fluent) {
        /* Windows 11 taskbar shelf: a light Mica slab with rounded corners,
         * a hairline and a single accent separator holding the clock. */
        gfx_round_rect(target, ox, oy, width, height, 12, GFX_RGB(243, 243, 244));
        gfx_mica(
            target, ox + 1, oy + 1, width - 2, height - 2, GFX_RGB(247, 247, 248), GFX_RGB(239, 239, 240), 4);
        gfx_round_frame(target, ox, oy, width, height, 12, GFX_RGB(222, 222, 224));
        gfx_hline(target, ox + 12, oy + 1, width - 24, GFX_RGB(255, 255, 255));
    } else if (gui_theme.snow) {
        /* Snow Leopard 3D Dock: a dark translucent shelf, a lit top edge and
         * a reflective floor that the icons appear to stand on. */
        gfx_round_gradient(target, ox, oy, width, height, 10, GFX_RGB(104, 108, 118), GFX_RGB(36, 38, 44));
        gfx_round_frame(target, ox, oy, width, height, 10, GFX_RGB(16, 18, 22));
        gfx_hline(target, ox + 12, oy + 1, width - 24, GFX_RGB(178, 184, 196));
        gfx_hline(target, ox + 2, base_rel, width - 4, GFX_RGB(96, 100, 110));
        gfx_tint(
            target,
            ox + 2,
            base_rel + 1,
            width - 4,
            height - (base_rel - oy) - 1,
            GFX_RGB(140, 146, 160),
            46);
    } else if (gui_theme.aqua) {
        gfx_round_gradient(target, ox, oy, width, height, 16, GFX_RGB(248, 249, 252), GFX_RGB(212, 216, 224));
        gfx_round_frame(target, ox, oy, width, height, 16, GFX_RGB(148, 152, 160));
        gfx_hline(target, ox + 16, oy + 1, width - 32, GFX_RGB(255, 255, 255));
        gfx_hline(target, ox + 16, oy + 2, width - 32, GFX_RGB(238, 240, 244));
    } else {
        gfx_fill(target, ox, oy, width, height, GFX_FACE);
        gfx_bevel(target, ox, oy, width, height, 1);
    }
}

static gfx_surface* dock_background(int panel_x, int panel_y, int panel_w, int panel_h, int base_y) {
    int margin = DOCK_CACHE_MARGIN;
    int width = panel_w + margin * 2, height = panel_h + margin * 2;
    if (dock_cache && dock_cache_x == panel_x && dock_cache_y == panel_y && dock_cache_w == panel_w
        && dock_cache_h == panel_h && dock_cache_theme == gfx_theme_id()
        && dock_cache_wallpaper == wallpaper_surface && dock_cache_desktop == desktop_color) {
        return dock_cache;
    }
    if (dock_cache) {
        gfx_surface_destroy(dock_cache);
        dock_cache = 0;
    }
    dock_cache = gfx_surface_create(width, height);
    if (!dock_cache) {
        return 0;
    }
    dock_cache_x = panel_x;
    dock_cache_y = panel_y;
    dock_cache_w = panel_w;
    dock_cache_h = panel_h;
    dock_cache_theme = gfx_theme_id();
    dock_cache_wallpaper = wallpaper_surface;
    dock_cache_desktop = desktop_color;
    if (wallpaper_surface) {
        gfx_blit(dock_cache, 0, 0, wallpaper_surface, panel_x - margin, panel_y - margin, width, height);
    } else {
        gfx_fill(dock_cache, 0, 0, width, height, desktop_color);
    }
    gfx_soft_shadow(dock_cache, margin, margin, panel_w, panel_h, 16, 4);
    dock_chrome(dock_cache, margin, margin, panel_w, panel_h, base_y, panel_y);
    return dock_cache;
}

static void draw_taskbar(gfx_surface* back) {
    int panel_x, panel_y, panel_w, panel_h;
    dock_panel_rect(&panel_x, &panel_y, &panel_w, &panel_h);
    int tray_x = screen_width - TRAY_WIDTH;
    int icon = dock_icon_size();
    int start_x, pinned_count, running_count;
    dock_layout(&start_x, &pinned_count, &running_count);
    int base_y = panel_y + panel_h - DOCK_REFLECTION - 4;

    gfx_surface* shelf = dock_background(panel_x, panel_y, panel_w, panel_h, base_y);
    if (shelf) {
        gfx_blit(
            back,
            panel_x - DOCK_CACHE_MARGIN,
            panel_y - DOCK_CACHE_MARGIN,
            shelf,
            0,
            0,
            shelf->width,
            shelf->height);
    }

    static const int pinned_kind[6] = { 0, 1, 2, 3, 4, 5 };
    u32 pinned_color[6] = { GFX_RGB(70, 120, 190), gui_theme.accent,      gui_theme.success,
                            GFX_RGB(50, 110, 180), GFX_RGB(120, 80, 170), GFX_RGB(120, 126, 136) };
    int x = start_x;
    for (int i = 0; i < pinned_count; ++i) {
        int size = dock_slot_size(i, icon);
        int ix = x + (DOCK_SLOT - size) / 2;
        int iy = base_y - size + dock_bounce_offset(pinned_kind[i]);
        u32 color = dock_hover_key == i ? gfx_blend(pinned_color[i], GFX_WHITE, 110) : pinned_color[i];
        gfx_surface* tile = icon_tile_get(pinned_kind[i], size, color);
        if (tile) {
            gfx_blit(back, ix, iy, tile, 0, 0, size, size);
            /* Mirror below the shelf, fading out toward the panel edge. */
            gfx_blit_flip_fade(back, ix, iy + size + 1, tile, DOCK_REFLECTION, gui_theme.snow ? 40 : 64);
        }
        if (gui_theme.aqua && dock_hover_key == i) {
            gfx_round_rect(back, ix + size / 3, iy + size - 4, size / 3, 2, 1, GFX_RGB(60, 64, 72));
        }
        x += DOCK_SLOT;
    }
    /* Separator between pinned applications and running windows. */
    if (running_count) {
        int sep_x = x + DOCK_SLOT / 2 - 4;
        gfx_vline(back, sep_x, panel_y + 10, panel_h - 20, GFX_RGB(180, 184, 192));
        gfx_vline(back, sep_x + 1, panel_y + 10, panel_h - 20, GFX_RGB(252, 252, 254));
    }
    x += DOCK_SLOT;

    int drawn = 0;
    for (int i = 0; i < MAX_WINDOWS && drawn < running_count; ++i) {
        int index = zorder[i];
        if (!zvalid(index) || !windows[index].used) {
            continue;
        }
        gui_window* w = &windows[index];
        int key = 100 + index;
        int size = dock_slot_size(key, icon);
        int ix = x + (DOCK_SLOT - size) / 2;
        int iy = base_y - size + dock_bounce_offset(window_pictogram_kind(w));
        int active = index == focused && !w->minimized;
        u32 color = active ? gui_theme.accent : (w->minimized ? gui_theme.shadow : gui_theme.face);
        gfx_surface* tile = icon_tile_get(window_pictogram_kind(w), size, color);
        if (tile) {
            gfx_blit(back, ix, iy, tile, 0, 0, size, size);
            if (!w->minimized) {
                gfx_blit_flip_fade(back, ix, iy + size + 1, tile, DOCK_REFLECTION, gui_theme.snow ? 40 : 64);
            }
        }
        if (!w->minimized) {
            gfx_disc(
                back,
                x + DOCK_SLOT / 2,
                panel_y + panel_h - 5,
                2,
                gui_theme.snow ? (active ? GFX_RGB(248, 249, 252) : GFX_RGB(178, 182, 192))
                               : (active ? GFX_RGB(52, 56, 64) : GFX_RGB(150, 154, 162)));
        }
        x += DOCK_SLOT;
        ++drawn;
    }

    /* Status tray: a separate glass pill on the right, like menu extras. */
    int pill_x = tray_x + 2;
    int pill_w = screen_width - pill_x - 6;
    if (gui_theme.fluent) {
        gfx_round_rect(back, pill_x, panel_y, pill_w, panel_h, 10, GFX_RGB(243, 243, 244));
        gfx_round_frame(back, pill_x, panel_y, pill_w, panel_h, 10, GFX_RGB(224, 224, 226));
        gfx_hline(back, pill_x + 14, panel_y + 1, pill_w - 28, GFX_RGB(255, 255, 255));
    } else if (gui_theme.aqua) {
        gfx_round_gradient(
            back, pill_x, panel_y, pill_w, panel_h, 15, GFX_RGB(247, 248, 251), GFX_RGB(219, 222, 229));
        gfx_round_frame(back, pill_x, panel_y, pill_w, panel_h, 15, GFX_RGB(154, 158, 166));
        gfx_hline(back, pill_x + 14, panel_y + 1, pill_w - 28, GFX_RGB(255, 255, 255));
    } else {
        gfx_bevel(back, pill_x, panel_y, pill_w, panel_h, 0);
    }
    int text_y = panel_y + (panel_h - 15) / 2;
    gfx_text(back, pill_x + 14, text_y, gui_language ? "RU" : "EN", GUI_INK, 0);
    gfx_vline(back, pill_x + 48, panel_y + 12, panel_h - 24, GFX_RGB(196, 200, 208));
    gfx_text(back, pill_x + 58, text_y, "RAM", GUI_INK, 0);
    const kos_desktop_info* info = desktop_info_snapshot();
    char memory[12];
    number_text(memory, sizeof(memory), info->free_kib);
    gfx_text(back, pill_x + 100, text_y, memory, GUI_INK, 0);
    gfx_vline(back, pill_x + 172, panel_y + 12, panel_h - 24, GFX_RGB(196, 200, 208));
    const char* clock = system_clock_cached();
    gfx_text(back, screen_width - 14 - gfx_text_width(clock), text_y, clock, GUI_INK, 0);

    if (gui_toast_until > 0) {
        int toast_width = gfx_text_width(gui_toast) + 24;
        if (toast_width > screen_width - 16) {
            toast_width = screen_width - 16;
        }
        if (toast_width < 96) {
            toast_width = 96;
        }
        if (gui_theme.aqua) {
            aqua_panel(back, 8, panel_y - 40, toast_width, 28, 9);
            gfx_text(back, 16, panel_y - 32, gui_toast, GFX_RGB(28, 28, 32), 0);
        } else {
            gfx_fill(back, 8, panel_y - 30, toast_width, 22, GFX_RGB(255, 255, 220));
            gfx_bevel(back, 8, panel_y - 30, toast_width, 22, 1);
            gfx_text(back, 14, panel_y - 25, gui_toast, GFX_BLACK, 0);
        }
    }
}

static void draw_start_menu(gfx_surface* back) {
    int y = MENUBAR_HEIGHT;
    int height = start_menu_height();
    int aqua = gui_theme.aqua;
    if (menu == 2) {
        if (aqua) {
            aqua_panel(back, 62, y, 200, 224, 9);
            gfx_text(back, 74, y + 8, "Programs", GFX_RGB(44, 44, 48), 0);
            gfx_hline(back, 63, y + 27, 198, GFX_RGB(224, 226, 230));
        } else {
            gfx_fill(back, 62, y, 200, 220, GFX_FACE);
            gfx_bevel(back, 62, y, 200, 220, 1);
            gfx_fill(back, 66, y + 4, 192, 22, GFX_DARK);
            gfx_text(back, 72, y + 8, "Programs", GFX_WHITE, 0);
        }
        const char* items[] = { "Accessories", "Graphics", "System", "Sound", "Games", "Back" };
        for (int i = 0; i < 6; ++i) {
            gfx_button(back, 68, y + 34 + i * 28, 188, 24, items[i], 0);
        }
        return;
    }
    if (menu == 6) {
        height = start_menu_height();
        if (aqua) {
            aqua_panel(back, 62, y, 230, height, 9);
            gfx_text(back, 74, y + 8, "Programs", GFX_RGB(44, 44, 48), 0);
            gfx_hline(back, 63, y + 27, 228, GFX_RGB(224, 226, 230));
        } else {
            gfx_fill(back, 62, y, 230, height, GFX_FACE);
            gfx_bevel(back, 62, y, 230, height, 1);
            gfx_fill(back, 66, y + 4, 222, 22, GFX_DARK);
            gfx_text(back, 72, y + 8, "Programs", GFX_WHITE, 0);
        }
        int count = program_count(program_category);
        for (int i = 0; i < count; ++i) {
            gfx_button(back, 68, y + 34 + i * 28, 218, 24, program_names[program_category][i], 0);
        }
        gfx_button(back, 68, y + 34 + count * 28, 218, 24, "Back", 0);
        return;
    }
    /* Base Start menu: height comes from the same helper as the hit-test. */
    if (aqua) {
        aqua_panel(back, 4, y, 216, height, 10);
        /* Header: the system badge and product name. */
        gfx_round_gradient(back, 5, y + 1, 214, 28, 9, GFX_RGB(246, 247, 250), GFX_RGB(230, 232, 236));
        gfx_hline(back, 5, y + 29, 214, GFX_RGB(216, 218, 222));
        draw_pictogram(back, 12, y + 5, 18, 0, GFX_RGB(70, 120, 190));
        gfx_text(back, 36, y + 8, "KintsugiOS", GFX_RGB(30, 30, 34), 0);
    } else {
        gfx_fill(back, 0, y, 220, height, GFX_FACE);
        gfx_bevel(back, 0, y, 220, height, 1);
        gfx_fill(back, 4, y + 4, 212, 24, GFX_DARK);
        gfx_text(back, 10, y + 9, "KintsugiOS OS", GFX_WHITE, 0);
    }
    const char* items[] = { "Programs  >", "Search...", "Run...",       "Settings",     "Find...",
                            "Help",        "",          "Shut Down...", "Exit to Shell" };
    for (int i = 0; i < 9; ++i) {
        int row_y = y + 34 + i * 24;
        if (!items[i][0]) {
            if (aqua) {
                gfx_hline(back, 10, row_y + 11, 204, GFX_RGB(220, 222, 226));
            } else {
                gfx_hline(back, 8, y + 36 + i * 24, 204, GFX_SHADOW);
            }
            continue;
        }
        if (aqua) {
            aqua_menu_row(back, 8, row_y, 208, 22, items[i], 0, 1);
        } else {
            gfx_button(back, 6, row_y, 208, 22, items[i], 0);
        }
    }
}

/* While the pointer holds inside a dialog button rectangle the control renders
 * in its pressed (sunken) state; release returns it to raised. */
static int dialog_button_pressed(int x, int y, int width, int height) {
    return (gui_mouse.buttons & 1) && gui_mouse.x >= x && gui_mouse.x < x + width && gui_mouse.y >= y
        && gui_mouse.y < y + height;
}

/* Single source of truth for modal geometry: painter, hit-test and overlay
 * invalidation must agree even on a small screen. */
static void dialog_rect(int* out_x, int* out_y, int* out_w, int* out_h) {
    int width = 480, height = menu == 3 ? 280 : 180;
    if (width > screen_width - 8) {
        width = screen_width - 8;
    }
    int work_height = screen_height - TASKBAR_HEIGHT - MENUBAR_HEIGHT - 8;
    if (height > work_height) {
        height = work_height;
    }
    if (height < 120) {
        height = 120;
    }
    *out_w = width;
    *out_h = height;
    *out_x = (screen_width - width) / 2;
    *out_y = MENUBAR_HEIGHT + (screen_height - TASKBAR_HEIGHT - MENUBAR_HEIGHT - height) / 2;
}

static void dialog_buttons(int x, int y, int width, int height, int* cancel_x, int* action_x, int* button_y) {
    *cancel_x = x + (width - 152) / 2;
    *action_x = *cancel_x + 80;
    *button_y = y + height - 42;
}

/* One text field, Aqua or beveled. Placeholder text is drawn dimmed only
 * when the buffer is empty, so it never masks real input. */
static void dialog_field(
    gfx_surface* back, int x, int y, int width, int height, const char* text, const char* placeholder) {
    if (gui_theme.aqua) {
        gfx_round_rect(back, x, y, width, height, 5, GFX_WHITE);
        gfx_round_frame(back, x, y, width, height, 5, GFX_RGB(180, 184, 190));
        gfx_hline(back, x + 3, y + 1, width - 6, GFX_RGB(236, 238, 242));
    } else {
        gfx_fill(back, x, y, width, height, GFX_WHITE);
        gfx_bevel(back, x, y, width, height, 0);
    }
    if (text[0]) {
        gfx_text_clipped(back, x + 6, y + (height - 15) / 2, width - 12, text, GFX_BLACK, 0);
    } else if (placeholder) {
        gfx_text_clipped(back, x + 6, y + (height - 15) / 2, width - 12, placeholder, GFX_SHADOW, 0);
    }
    /* Caret after the last character. */
    if (text[0]) {
        int caret = x + 7 + gfx_text_width(text);
        if (caret < x + width - 4) {
            gfx_fill(back, caret, y + height / 2 - 7, 1, 14, GFX_BLACK);
        }
    }
}

static void draw_dialog(gfx_surface* back) {
    int x, y, width, height;
    dialog_rect(&x, &y, &width, &height);
    int cancel_x, action_x, button_y;
    dialog_buttons(x, y, width, height, &cancel_x, &action_x, &button_y);
    const char* title = menu == 3 ? "Search for files or folders"
        : menu == 4               ? "Run"
        : menu == 7               ? (fm_action == 1       ? "New File"
                                         : fm_action == 2 ? "New Folder"
                                                          : "Rename")
        : menu == 8               ? "Save As"
                                  : "KintsugiOS Help";
    if (gui_theme.aqua) {
        aqua_panel(back, x, y, width, height, 10);
        int title_width = gfx_text_width(title);
        gfx_text(back, x + (width - title_width) / 2, y + 8, title, GFX_RGB(44, 44, 48), 0);
        gfx_hline(back, x + 1, y + 29, width - 2, GFX_RGB(224, 226, 230));
        /* Close control: the red traffic light, matching window chrome. */
        gfx_disc(back, x + 16, y + 14, 6, GFX_RGB(224, 92, 84));
        gfx_disc(back, x + 16, y + 13, 4, GFX_RGB(244, 120, 112));
    } else {
        gfx_fill(back, x, y, width, height, GFX_FACE);
        gfx_bevel(back, x, y, width, height, 1);
        gfx_fill(back, x + 2, y + 2, width - 4, 22, GFX_DARK);
        gfx_text(back, x + 8, y + 6, title, GFX_WHITE, 0);
        gfx_button(back, x + width - 26, y + 4, 18, 16, "x", 0);
    }
    if (menu == 3) {
        gfx_text(back, x + 14, y + 38, "Named:", GFX_BLACK, 0);
        dialog_field(back, x + 70, y + 32, width - 100, 24, dialog_input, 0);
        gfx_round_rect(back, x + 12, y + 66, width - 24, height - 120, gui_theme.aqua ? 5 : 0, GFX_WHITE);
        if (!gui_theme.aqua) {
            gfx_bevel(back, x + 12, y + 66, width - 24, height - 120, 0);
        } else {
            gfx_round_frame(back, x + 12, y + 66, width - 24, height - 120, 5, GFX_RGB(184, 188, 194));
        }
        for (int i = 0; i < search_count && i < 8; ++i) {
            gfx_text(back, x + 18, y + 72 + i * 16, search_results[i], GFX_BLACK, 0);
        }
        gfx_button(
            back, cancel_x, button_y, 72, 26, "Cancel", dialog_button_pressed(cancel_x, button_y, 72, 26));
        gfx_button(
            back, action_x, button_y, 72, 26, "Search", dialog_button_pressed(action_x, button_y, 72, 26));
    } else if (menu == 4) {
        gfx_text(back, x + 14, y + 44, "Type the name of a program:", GFX_BLACK, 0);
        dialog_field(back, x + 12, y + 66, width - 24, 26, dialog_input, 0);
        gfx_button(
            back, cancel_x, button_y, 72, 26, "Cancel", dialog_button_pressed(cancel_x, button_y, 72, 26));
        gfx_button(back, action_x, button_y, 72, 26, "OK", dialog_button_pressed(action_x, button_y, 72, 26));
    } else if (menu == 7 || menu == 8) {
        gfx_text(back, x + 14, y + 44, menu == 8 ? "Save as:" : "Name:", GFX_BLACK, 0);
        const char* hint = 0;
        if (menu == 8 && !dialog_input[0]) {
            hint = (dialog_window_index >= 0 && windows[dialog_window_index].kind == 10) ? "program.c"
                                                                                         : "note.txt";
        }
        dialog_field(back, x + 12, y + 66, width - 24, 26, dialog_input, hint);
        if (menu == 8) {
            gfx_text(back, x + 12, y + 104, "Saved in /home/user", GFX_SHADOW, 0);
        }
        gfx_button(
            back, cancel_x, button_y, 72, 26, "Cancel", dialog_button_pressed(cancel_x, button_y, 72, 26));
        gfx_button(back, action_x, button_y, 72, 26, "OK", dialog_button_pressed(action_x, button_y, 72, 26));
    } else {
        gfx_text(back, x + 16, y + 40, "KintsugiOS Pixel GUI", GFX_DARK, 0);
        gfx_text(back, x + 16, y + 66, "KGFM, KGED, KGTERM, KMonitor, KSystem, KServices", GUI_INK, GFX_FACE);
        gfx_text(back, x + 16, y + 90, "Tab focus, arrows move, R resize, N minimize", GUI_INK, GFX_FACE);
        gfx_text(back, x + 16, y + 114, "M maximize, Q exit, S Start, Ctrl+S save", GUI_INK, GFX_FACE);
        gfx_button(
            back,
            x + (width - 72) / 2,
            button_y,
            72,
            26,
            "OK",
            dialog_button_pressed(x + (width - 72) / 2, y + height - 42, 72, 26));
    }
}

static void fm_apply_name(void) {
    gui_window* w = context_window >= 0 ? &windows[context_window] : 0;
    if (!w || !w->used || w->kind != 0) {
        return;
    }
    char path[256];
    if (fm_action == 3) {
        fm_selected_path(w, path, sizeof(path));
        char target[256];
        fm_join(w, dialog_input, target, sizeof(target));
        syscall(12, (u32)path, (u32)target, 1, 0);
    } else {
        fm_join(w, dialog_input, path, sizeof(path));
        if (fm_action == 1) {
            int fd = open(path, KOS_O_WRITE | KOS_O_CREATE | KOS_O_EXCL);
            if (fd >= 0) {
                close(fd);
                open_document(path);
            }
        } else if (fm_action == 2) {
            syscall(11, (u32)path, 0, 0, 0);
        }
    }
    fm_refresh(w);
    toast("Done");
}

static void open_context_menu(int x, int y, int window, int kind) {
    static const char* const desktop[] = { "Open Terminal", "New Folder", "Display Settings", "About KGUI" };
    static const char* const files[] = { "New File", "New Folder", "Open", "Rename", "Delete", "Properties" };
    static const char* const system[] = { "Restore", "Minimize", "Maximize", "Close" };
    static const char* const header[] = { "Refresh", "New Folder", "Up", "Properties" };
    const char* const* source;
    int count;
    if (kind == 0) {
        source = desktop;
        count = 4;
    } else if (kind == 1) {
        source = files;
        count = 6;
    } else if (kind == 2) {
        source = system;
        count = 4;
    } else {
        source = header;
        count = 4;
    }
    context_kind = kind;
    context_window = window;
    context_count = count;
    for (int i = 0; i < count; ++i) {
        text_copy(context_items[i], sizeof(context_items[i]), source[i]);
    }
    context_x = x;
    context_y = y;
    context_hover = -1;
    context_open = 1;
}

static void open_save_dialog(gui_window* w) {
    if (!w || !w->used || w->kind != 4) {
        toast("No document to save");
        return;
    }
    dialog_window_index = (int)(w - windows);
    /* Empty field with a visible suggestion: typing replaces the suggestion
     * instead of appending to it, and Enter alone accepts "note.txt". */
    dialog_input[0] = 0;
    dialog_length = 0;
    menu = 8;
    context_open = 0;
    global_menu_column = -1;
}

static void system_action(gui_window* w, int action) {
    if (!w || !w->used || w->kind != 9) {
        return;
    }
    if (action == 3) {
        sys_refresh_frame = POLL_INTERVAL - 1;
        sys_refresh();
        toast("Refreshed");
        return;
    }
    if (w->sys_tab == 0) {
        if (action != 0 || w->sys_selected >= sys_process_count) {
            return;
        }
        unsigned pid = sys_processes[w->sys_selected].pid;
        if (pid <= 1 || (int)pid == getpid()) {
            toast("Cannot stop this process");
            return;
        }
        if (kill((int)pid) < 0) {
            toast("Cannot signal process");
        } else {
            wait((int)pid);
            toast("Process ended");
        }
        sys_refresh_frame = POLL_INTERVAL - 1;
        return;
    }
    if (w->sys_selected < 0 || w->sys_selected >= SYS_SERVICE_COUNT) {
        return;
    }
    const sys_service_t* svc = &sys_services[w->sys_selected];
    if (action == 2) {
        if (sys_service_pids[w->sys_selected] <= 0) {
            toast("Service is not running");
            return;
        }
        kill((int)sys_service_pids[w->sys_selected]);
        wait((int)sys_service_pids[w->sys_selected]);
        sys_service_pids[w->sys_selected] = 0;
        toast("Service stopped");
        return;
    }
    if (sys_service_pids[w->sys_selected] > 0) {
        toast("Service already running");
        return;
    }
    if (svc->system && syscall(KOS_SYS_GETUID, 0, 0, 0, 0) != 0) {
        toast("Root rights required");
        return;
    }
    int log = open("/var/log/kgui-service.log", KOS_O_WRITE | KOS_O_CREATE | KOS_O_APPEND);
    if (log >= 0) {
        dup2(log, 1);
        dup2(log, 2);
    }
    char* args[] = { (char*)svc->name, 0 };
    int pid = spawn(svc->path, 1, args);
    if (log >= 0) {
        int tty = open("/dev/tty", KOS_O_WRITE);
        if (tty >= 0) {
            dup2(tty, 1);
            dup2(tty, 2);
            close(tty);
        }
        close(log);
    }
    if (pid < 0) {
        toast(kos_error(pid));
    } else {
        sys_service_pids[w->sys_selected] = pid;
        toast("Service started");
    }
}

static void notepad_save(gui_window* w, const char* name) {
    char path[160];
    if (name[0] == '/') {
        text_copy(path, sizeof(path), name);
    } else {
        text_copy(path, sizeof(path), "/home/user/");
        int n = text_length(path), i = 0;
        while (name[i] && n + i + 1 < (int)sizeof(path)) {
            path[n + i] = name[i];
            ++i;
        }
        path[n + i] = 0;
    }
    int result = syscall(10, (u32)path, (u32)w->text, (u32)w->text_length, 0);
    if (result < 0) {
        toast(kos_error(result));
        return;
    }
    text_copy(w->file_path, sizeof(w->file_path), path);
    document_title(w, path);
    draw_window(w);
    toast("Saved");
}

static void window_menu_action(gui_window* w, int column, int item) {
    if (column == 0) {
        if (item == 0) {
            /* New creates the same kind of document the user is already in. */
            if (w && w->kind == 10) {
                gui_window* editor = create_window("KCED - Untitled", 200, 80, 660, 440, 10);
                if (editor) {
                    draw_window(editor);
                }
            } else {
                gui_window* text = create_window("TextEdit - Untitled", 220, 90, 520, 360, 4);
                if (text) {
                    draw_window(text);
                }
            }
        } else if (item == 1) {
            create_window("KGFM - Files", 80, 50, 520, 320, 0);
        } else if (item == 2) {
            if (w && (w->kind == 4 || w->kind == 10)) {
                if (w->file_path[0]) {
                    notepad_save(w, w->file_path);
                } else {
                    open_save_dialog(w);
                }
            } else {
                toast("No document to save");
            }
        } else if (item == 3) {
            open_save_dialog(w && (w->kind == 4 || w->kind == 10) ? w : 0);
        } else if (item == 4) {
            close_window(w);
        }
    } else if (column == 1) {
        static const char* const notes[] = { "Cut", "Copy", "Paste", "Select All" };
        char text[48];
        text_copy(text, sizeof(text), notes[item]);
        int n = text_length(text);
        text[n++] = ':';
        text[n++] = ' ';
        const char* suffix = " clipboard not shared";
        while (*suffix && n + 1 < (int)sizeof(text)) {
            text[n++] = *suffix++;
        }
        text[n] = 0;
        toast(text);
    } else if (column == 2) {
        if (item == 0) {
            if (w && w->kind == 0) {
                fm_refresh(w);
                toast("Refreshed");
            } else {
                toast("Nothing to refresh");
            }
        } else if (item == 1) {
            toast("Status bar is always visible");
        } else {
            toast("View mode changed");
        }
    } else {
        if (item == 0) {
            create_window("Welcome", 680, 400, 520, 320, 3);
        } else {
            open_help_document();
        }
    }
    global_menu_column = -1;
}

static void context_action(int item) {
    if (context_kind == 2) {
        gui_window* w = context_window >= 0 ? &windows[context_window] : 0;
        if (w && w->used) {
            if (item == 0 && w->maximized) {
                toggle_maximize(w);
            } else if (item == 1) {
                w->minimized = 1;
                if (focused == context_window) {
                    focused = -1;
                }
            } else if (item == 2 && !w->maximized) {
                toggle_maximize(w);
            } else if (item == 3) {
                close_window(w);
            }
        }
        context_open = 0;
        return;
    }
    if (context_kind == 3) {
        gui_window* w = context_window >= 0 ? &windows[context_window] : 0;
        if (w && w->used && w->kind == 0) {
            if (item == 0) {
                fm_refresh(w);
                toast("Refreshed");
            } else if (item == 1) {
                fm_action = 2;
                dialog_input[0] = 0;
                dialog_length = 0;
                menu = 7;
            } else if (item == 2) {
                fm_up(w);
            } else {
                toast(w->path);
            }
        }
        context_open = 0;
        return;
    }
    if (context_kind == 0) {
        if (item == 0) {
            create_window("KGTERM", 80, 400, 520, 320, 2);
        } else if (item == 1) {
            int result = syscall(11, (u32) "/home/user/New Folder", 0, 0, 0);
            toast(result < 0 ? kos_error(result) : "Folder created");
        } else if (item == 2) {
            if (!activate_window_kind(5, "Settings")) {
                create_window("Settings", 140, 36, 700, 570, 5);
            }
        } else {
            create_window("Welcome", 680, 400, 520, 320, 3);
        }
    } else {
        gui_window* w = context_window >= 0 ? &windows[context_window] : 0;
        if (!w || !w->used || w->kind != 0) {
            context_open = 0;
            return;
        }
        if (item == 0 || item == 1) {
            fm_action = item == 0 ? 1 : 2;
            dialog_input[0] = 0;
            dialog_length = 0;
            menu = 7;
        } else if (item == 2) {
            fm_open(w);
        } else if (item == 3) {
            if (w->selected < w->entry_count) {
                text_copy(dialog_input, sizeof(dialog_input), w->entries[w->selected].name);
                dialog_length = text_length(dialog_input);
                fm_action = 3;
                menu = 7;
            }
        } else if (item == 4) {
            if (w->selected < w->entry_count) {
                char path[256];
                fm_selected_path(w, path, sizeof(path));
                int result = syscall(11, (u32)path, w->entries[w->selected].stat.directory ? 2 : 1, 0, 0);
                if (result < 0) {
                    toast(kos_error(result));
                }
                fm_refresh(w);
            }
        } else if (item == 5) {
            char text[96];
            text_copy(text, sizeof(text), w->entries[w->selected].name);
            toast(text);
        }
    }
    context_open = 0;
}

/* The menu is clamped/flipped for drawing; hit testing must use the very same
 * rectangle, never the raw click position. */
static void context_menu_rect(int* out_x, int* out_y, int* out_width, int* out_height) {
    int width = 156, height = context_count * 22 + 4;
    int x = context_x, y = context_y;
    if (x + width > screen_width) {
        x = screen_width - width;
    }
    if (x < 0) {
        x = 0;
    }
    /* Flip above the pointer when the menu would cross the taskbar. */
    if (y + height > screen_height - TASKBAR_HEIGHT && y - height >= 0) {
        y -= height;
    } else if (y + height > screen_height - TASKBAR_HEIGHT) {
        y = screen_height - TASKBAR_HEIGHT - height;
    }
    if (y < 0) {
        y = 0;
    }
    *out_x = x;
    *out_y = y;
    *out_width = width;
    *out_height = height;
}

/* Bounding box of every currently visible overlay (Start, dialog, menu bar
 * dropdown, context menu), including its 2 px drop shadow. */
static void overlay_bounds(gfx_dirty* out) {
    out->valid = 0;
    if (menu == 1) {
        gfx_dirty_add(out, 0, MENUBAR_HEIGHT - 4, 224, start_menu_height() + 8);
    } else if (menu == 2) {
        gfx_dirty_add(out, 58, MENUBAR_HEIGHT - 4, 208, 232);
    } else if (menu == 6) {
        gfx_dirty_add(out, 58, MENUBAR_HEIGHT - 4, 240, start_menu_height() + 8);
    }
    if (menu >= 3 && menu != 6) {
        int x, y, width, height;
        dialog_rect(&x, &y, &width, &height);
        gfx_dirty_add(out, x, y, width + 4, height + 4);
    }
    if (global_menu_column >= 0) {
        int count = global_menu_count(global_menu_column);
        gfx_dirty_add(out, 42 + global_menu_column * 64, MENUBAR_HEIGHT, 160, count * 18 + 10);
    }
    if (context_open) {
        int x, y, width, height;
        context_menu_rect(&x, &y, &width, &height);
        gfx_dirty_add(out, x, y, width + 4, height + 4);
    }
}

static void draw_context_menu(gfx_surface* back) {
    if (!context_open) {
        return;
    }
    int x, y, width, height;
    context_menu_rect(&x, &y, &width, &height);
    if (gui_theme.aqua) {
        aqua_panel(back, x, y, width, height, 8);
        for (int i = 0; i < context_count; ++i) {
            aqua_menu_row(
                back, x + 3, y + 3 + i * 22, width - 6, 20, context_items[i], i == context_hover, 1);
        }
        return;
    }
    gfx_fill(back, x + 2, y + 2, width, height, GFX_SHADOW);
    gfx_fill(back, x, y, width, height, GFX_FACE);
    gfx_bevel(back, x, y, width, height, 1);
    for (int i = 0; i < context_count; ++i) {
        int hovered = i == context_hover;
        u32 ink = hovered ? GFX_WHITE : GFX_BLACK;
        if (hovered) {
            gfx_fill(back, x + 3, y + 3 + i * 22, width - 6, 20, gui_theme.selection);
        } else {
            gfx_fill(back, x + 3, y + 3 + i * 22, width - 6, 20, GFX_FACE);
        }
        gfx_text_clipped(
            back,
            x + 10,
            y + 7 + i * 22,
            width - 20,
            context_items[i],
            ink,
            hovered ? gui_theme.selection : GFX_FACE);
    }
}

/* Pointer sprite: 'X' black outline, 'B' white body, space transparent.
 * Only the visible pixels are painted, so the background is never covered
 * by a solid block. */
#define CURSOR_WIDTH 12
#define CURSOR_HEIGHT 16
static const char* const cursor_art[CURSOR_HEIGHT] = {
    "X           ", "XX          ", "XBX         ", "XBBX        ", "XBBBX       ", "XBBBBX      ",
    "XBBBBBX     ", "XBBBBBBX    ", "XBBBBBBBX   ", "XBBBBBBBBX  ", "XBBXBBBBBBX ", "XBX XBBBBBX ",
    "X    XBBBX  ", "S    XBBX   ", " SS   XX    ", "  SSS       "
};
static u32 cursor_save[CURSOR_WIDTH * CURSOR_HEIGHT];
static int cursor_drawn, cursor_x, cursor_y;

static void cursor_bounds(int x, int y, int* left, int* top, int* width, int* height) {
    *left = x;
    *top = y;
    *width = CURSOR_WIDTH;
    *height = CURSOR_HEIGHT;
    if (*left < 0) {
        *width += *left;
        *left = 0;
    }
    if (*top < 0) {
        *height += *top;
        *top = 0;
    }
    if (*left + *width > screen_width) {
        *width = screen_width - *left;
    }
    if (*top + *height > screen_height) {
        *height = screen_height - *top;
    }
}

static void cursor_capture(int x, int y) {
    for (int row = 0; row < CURSOR_HEIGHT; ++row) {
        for (int col = 0; col < CURSOR_WIDTH; ++col) {
            int px = x + col, py = y + row;
            int index = row * CURSOR_WIDTH + col;
            cursor_save[index] = (px >= 0 && py >= 0 && px < screen_width && py < screen_height)
                ? desktop->pixels[py * screen_width + px]
                : desktop_color;
        }
    }
}

static void cursor_paint(int x, int y) {
    for (int row = 0; row < CURSOR_HEIGHT; ++row) {
        for (int col = 0; col < CURSOR_WIDTH; ++col) {
            char pixel = cursor_art[row][col];
            if (pixel != 'X' && pixel != 'B' && pixel != 'S') {
                continue;
            }
            int px = x + col, py = y + row;
            if (px < 0 || py < 0 || px >= screen_width || py >= screen_height) {
                continue;
            }
            u32 under = desktop->pixels[py * screen_width + px];
            /* Soft graphite rim and a translucent drop shadow read better on
             * both light chrome and the dark wallpaper than pure black. */
            u32 value = pixel == 'X' ? GFX_RGB(38, 40, 46)
                : pixel == 'S'       ? gfx_blend(under, GFX_RGB(0, 0, 0), 70)
                                     : GFX_WHITE;
            desktop->pixels[py * screen_width + px] = value;
        }
    }
}

static void cursor_restore(int x, int y) {
    for (int row = 0; row < CURSOR_HEIGHT; ++row) {
        for (int col = 0; col < CURSOR_WIDTH; ++col) {
            int px = x + col, py = y + row;
            if (px >= 0 && py >= 0 && px < screen_width && py < screen_height) {
                desktop->pixels[py * screen_width + px] = cursor_save[row * CURSOR_WIDTH + col];
            }
        }
    }
}

/* Remove the pointer before a full repaint so stale pixels can never be
 * restored over a freshly drawn window. */
static void cursor_erase(void) {
    if (!cursor_drawn) {
        return;
    }
    cursor_restore(cursor_x, cursor_y);
    cursor_drawn = 0;
}

/* Перемещение указателя без перерисовки содержимого: достаточно вернуть
 * пиксели, которые были под прежним курсором, и наложить спрайт на новом
 * месте. Оба прямоугольника обводятся одной областью ущерба, а сам кадр
 * рабочий стол собирает методом исключения (экранное изображение минус
 * пиксели курсора), поэтому двойной шов не появляется. */
static void cursor_glide(int old_x, int old_y, int x, int y) {
    gfx_dirty dirty = { 0, 0, 0, 0, 0 };
    int left = old_x < x ? old_x : x;
    int top = old_y < y ? old_y : y;
    int right = (old_x > x ? old_x : x) + CURSOR_WIDTH;
    int bottom = (old_y > y ? old_y : y) + CURSOR_HEIGHT;
    gfx_dirty_add(&dirty, left, top, right - left, bottom - top);
    cursor_restore(old_x, old_y);
    cursor_x = x;
    cursor_y = y;
    cursor_capture(x, y);
    cursor_paint(x, y);
    cursor_drawn = 1;
    cursor_bounds(x, y, &left, &top, &right, &bottom);
    if (right > 0 && bottom > 0) {
        gfx_dirty_add(&dirty, left, top, right, bottom);
    }
    gfx_present_dirty(desktop, 0, 0, &dirty);
}

static void cursor_move(int x, int y, gfx_dirty* extra) {
    if (!extra && cursor_drawn && x == cursor_x && y == cursor_y) {
        return; /* no motion: do not touch the framebuffer at all */
    }
    gfx_dirty dirty = { 0, 0, 0, 0, 0 };
    if (extra && extra->valid) {
        dirty.left = extra->left;
        dirty.top = extra->top;
        dirty.right = extra->right;
        dirty.bottom = extra->bottom;
        dirty.valid = 1;
    }
    if (cursor_drawn) {
        int left, top, width, height;
        cursor_bounds(cursor_x, cursor_y, &left, &top, &width, &height);
        if (width > 0 && height > 0) {
            gfx_dirty_add(&dirty, left, top, width, height);
        }
        cursor_restore(cursor_x, cursor_y);
    }
    cursor_x = x;
    cursor_y = y;
    cursor_capture(x, y);
    cursor_paint(x, y);
    cursor_drawn = 1;
    int left, top, width, height;
    cursor_bounds(x, y, &left, &top, &width, &height);
    if (width > 0 && height > 0) {
        gfx_dirty_add(&dirty, left, top, width, height);
    }
    if (gui_defer_present && extra) {
        /* Drag path: the frame loop owns the single Present for this frame. */
        gfx_dirty_add(
            &gui_deferred_dirty, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top);
        return;
    }
    gfx_present_dirty(desktop, 0, 0, &dirty);
}

static void compose(gfx_dirty* dirty) {
    if (!dirty || !dirty->valid) {
        if (dirty) {
            dirty_full(dirty);
        }
    }
    if (dirty && dirty->valid) {
        int left = dirty->left < 0 ? 0 : dirty->left;
        int top = dirty->top < 0 ? 0 : dirty->top;
        int right = dirty->right > screen_width ? screen_width : dirty->right;
        int bottom = dirty->bottom > screen_height ? screen_height : dirty->bottom;
        if (right > left && bottom > top) {
            /* Copy only the damaged rectangle from the retained wallpaper:
             * a keystroke must never push a full-screen blit through TCG. */
            if (wallpaper_surface) {
                gfx_blit(desktop, left, top, wallpaper_surface, left, top, right - left, bottom - top);
            } else {
                gfx_fill(desktop, left, top, right - left, bottom - top, desktop_color);
            }
        }
    } else {
        if (wallpaper_surface) {
            gfx_blit(desktop, 0, 0, wallpaper_surface, 0, 0, screen_width, screen_height);
        } else {
            gfx_fill(desktop, 0, 0, screen_width, screen_height, desktop_color);
        }
    }
    /* Desktop icons and windows outside the presented region are skipped:
     * a single keystroke must not push another megabyte through the VGA
     * aperture just to redraw pixels the user cannot see changing. */
    for (int i = 0; i < DESKTOP_ICON_COUNT; ++i) {
        const desktop_icon* icon = &desktop_icons[i];
        int ix, iy, iw, ih;
        desktop_icon_rect(icon, &ix, &iy, &iw, &ih);
        if (dirty_rect_hit(dirty, ix, iy, iw, ih)) {
            draw_desktop_icon(desktop, icon, selected_icon == i);
        }
    }
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        int index = zorder[i];
        if (!zvalid(index)) {
            continue;
        }
        gui_window* w = &windows[index];
        if (!w->used || w->minimized || !dirty_rect_hit(dirty, w->x, w->y, w->width, w->height)) {
            continue;
        }
        if (w->anim_open) {
            /* Ease-out scale: fast at first, settling gently at 1.0. */
            static const int num[11] = { 30, 32, 34, 36, 37, 38, 39, 39, 40, 40, 40 };
            gfx_blit_scale(
                desktop,
                w->x,
                w->y,
                w->surface,
                0,
                0,
                w->width,
                w->height,
                num[w->anim_progress < 10 ? w->anim_progress : 10],
                40);
            ++w->anim_progress;
            if (w->anim_progress > 10) {
                w->anim_open = 0;
            }
            continue;
        }
        if (w->anim_close) {
            /* Animations are off: retire the slot on the next composite, after
             * the walk over zorder, and let the deferred teardown run. */
            w->anim_close = 0;
            w->used = 0;
            if (pending_close_count < MAX_WINDOWS) {
                pending_close[pending_close_count++] = (int)(w - windows);
            }
            continue;
        }
        /* The drop shadow lives outside the window rectangle. When the damage
         * is strictly inside the frame (typing, scrolling) it cannot have
         * changed, so skip the layered rounded-rect fill entirely. */
        int content_only = dirty_within_rect(dirty, w->x, w->y, w->width, w->height);
        int drag_fast = dragging && drag_index >= 0 && index == drag_index;
        if ((w - windows) == focused && !content_only) {
            if ((gui_theme.aqua || gui_theme.fluent) && !drag_fast) {
                gfx_soft_shadow(desktop, w->x, w->y, w->width, w->height, window_corner_radius(), 3);
            } else {
                gfx_fill(desktop, w->x + 3, w->y + 3, w->width, w->height, GFX_RGB(140, 145, 152));
            }
        }
        /* Copy only the damaged part of the (retained) window surface. A full
         * window still uses the rounded blit so the corner AA stays exact.
         * While dragging, a plain rectangular blit and a solid shadow keep the
         * frame budget low; the rounded corners return on the next idle frame. */
        int bx0 = dirty->left > w->x ? dirty->left : w->x;
        int by0 = dirty->top > w->y ? dirty->top : w->y;
        int bx1 = dirty->right < w->x + w->width ? dirty->right : w->x + w->width;
        int by1 = dirty->bottom < w->y + w->height ? dirty->bottom : w->y + w->height;
        if (bx1 > bx0 && by1 > by0) {
            int full = bx0 == w->x && by0 == w->y && bx1 == w->x + w->width && by1 == w->y + w->height;
            if ((gui_theme.aqua || gui_theme.fluent) && full && !drag_fast && window_corner_radius() > 0) {
                gfx_blit_round(desktop, w->x, w->y, w->surface, window_corner_radius());
            } else {
                gfx_blit(desktop, bx0, by0, w->surface, bx0 - w->x, by0 - w->y, bx1 - bx0, by1 - by0);
            }
        }
    }
    /* External GUI clients own their own window buffers in the kernel. */
    kos_gui_window_info* external = external_cache;
    int external_count = external_sync();
    for (int i = 0; i < external_count; ++i) {
        if (external[i].minimized
            || !dirty_rect_hit(dirty, external[i].x, external[i].y, external[i].width, external[i].height)) {
            continue;
        }
        int id = external[i].id;
        gfx_surface* surface = external_surface[i];
        if (!surface || surface->width != (int)external[i].width
            || surface->height != (int)external[i].height) {
            if (surface) {
                gfx_surface_destroy(surface);
            }
            surface = gfx_surface_create((int)external[i].width, (int)external[i].height);
            external_surface[i] = surface;
        }
        if (!surface) {
            continue;
        }
        if (!gfx_window_read(id, surface->pixels, 0, 0, external[i].width, external[i].height)) {
            gfx_blit(
                desktop, external[i].x, external[i].y, surface, 0, 0, external[i].width, external[i].height);
        }
    }
    /* Skip full-width chrome when the damage rectangle does not touch it.
     * Both strips issue syscalls, so this is a measurable win during typing. */
    int menu_dirty = dirty_rect_hit(dirty, 0, 0, screen_width, MENUBAR_HEIGHT);
    if (global_menu_column >= 0) {
        int count = global_menu_count(global_menu_column);
        if (dirty_rect_hit(dirty, 42 + global_menu_column * 64, MENUBAR_HEIGHT, 160, count * 18 + 10)) {
            menu_dirty = 1;
        }
    }
    if (menu_dirty) {
        draw_menu_bar(desktop);
    }
    if (dirty_rect_hit(dirty, 0, screen_height - TASKBAR_HEIGHT - 8, screen_width, TASKBAR_HEIGHT + 8)) {
        draw_taskbar(desktop);
    }
    if (menu == 1 || menu == 2 || menu == 6) {
        draw_start_menu(desktop);
    }
    if (menu >= 3 && menu != 6) {
        draw_dialog(desktop);
    }
    draw_context_menu(desktop);
    /* Remember what was painted on top so the next partial frame can clean it
     * up even after the overlay itself has closed. */
    overlay_bounds(&overlay_prev);
    if (!compose_hold_present) {
        gfx_present_dirty(desktop, 0, 0, dirty);
    }
    for (int i = 0; i < pending_close_count; ++i) {
        window_finish(&windows[pending_close[i]]);
    }
    pending_close_count = 0;
}

static void drag_begin(gui_window* w);
static void drag_move(gui_window* w, int old_x, int old_y);
static void drag_end(void);

/* Every window origin/size passes through this clamp. Order matters: clamp
 * the size first, then the origin, or the origin can become negative. */
static void fit_window_rect(int* x, int* y, int* width, int* height) {
    int max_width = screen_width - 8;
    int max_height = screen_height - TASKBAR_HEIGHT - MENUBAR_HEIGHT - 8;
    if (*width > max_width) {
        *width = max_width;
    }
    if (*width < 200) {
        *width = 200;
    }
    if (*height > max_height) {
        *height = max_height;
    }
    if (*height < 120) {
        *height = 120;
    }
    int min_y = MENUBAR_HEIGHT + 2;
    int max_y = screen_height - TASKBAR_HEIGHT - *height;
    if (max_y < min_y) {
        max_y = min_y;
    }
    if (*y < min_y) {
        *y = min_y;
    }
    if (*y > max_y) {
        *y = max_y;
    }
    int max_x = screen_width - 4 - *width;
    if (max_x < 4) {
        max_x = 4;
    }
    if (*x < 4) {
        *x = 4;
    }
    if (*x > max_x) {
        *x = max_x;
    }
}

static gui_window* create_window(const char* title, int x, int y, int width, int height, int kind) {
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (windows[i].used) {
            continue;
        }
        gui_window* w = &windows[i];
        unsigned char* bytes = (unsigned char*)w;
        for (unsigned n = 0; n < sizeof(*w); ++n) {
            bytes[n] = 0;
        }
        /* Keep every window inside the work area: menu bar on top, task bar
         * on bottom. Nothing may be placed out of bounds. */
        fit_window_rect(&x, &y, &width, &height);
        w->used = 1;
        w->x = x;
        w->y = y;
        w->width = width;
        w->height = height;
        w->anim_open = 0;
        w->anim_progress = 0;
        w->saved_x = x;
        w->saved_y = y;
        w->saved_width = width;
        w->saved_height = height;
        w->kind = kind;
        w->pending_ink = TERM_DEFAULT_INK;
        text_copy(w->title, sizeof(w->title), title);
        w->surface = gfx_surface_create(width, height);
        if (!w->surface) {
            w->used = 0;
            return 0;
        }
        if (kind == 0) {
            text_copy(w->path, sizeof(w->path), "/home/user");
            fm_init_shelf(w);
            fm_refresh(w);
        } else if (kind == 1) {
            kged_sync_canvas(w);
            w->color = GFX_BLACK;
        } else if (kind == 2) {
            term_shell_banner(w);
        } else if (kind == 10) {
            /* A runnable first program: Build produces an ELF, Run prints the
             * line through the KCC syscall libc so the loop is visible. */
            static const char code_template[] =
                "int main() {\n"
                "    putchar('H');\n"
                "    putchar('i');\n"
                "    putchar('\\n');\n"
                "    return 0;\n"
                "}\n";
            text_copy(w->text, sizeof(w->text), code_template);
            w->text_length = text_length(w->text);
        }
        if (kind == 9) {
            sys_refresh_frame = POLL_INTERVAL - 1;
            sys_refresh();
        }
        ++window_count;
        raise_window(i);
        draw_window(w);
        /* Kick the Dock launch bounce for this window's icon. */
        dock_bounce_key = window_pictogram_kind(w);
        dock_bounce_frame = 0;
        return w;
    }
    return 0;
}

/* Bring an already running application forward instead of stacking duplicate
 * windows — the launchers for TUI, terminal and GUI apps share this path. */
static gui_window* activate_window_kind(int kind, const char* title) {
    for (int i = MAX_WINDOWS - 1; i >= 0; --i) {
        int index = zorder[i];
        if (!zvalid(index) || !windows[index].used || windows[index].kind != kind) {
            continue;
        }
        if (title && !text_equal(windows[index].title, title)) {
            continue;
        }
        windows[index].minimized = 0;
        raise_window(index);
        return &windows[index];
    }
    return 0;
}

/* Documentation opens as a real document window (title bar, text canvas,
 * status bar, scroll), not as a flat modal panel. */
static void open_help_document(void) {
    gui_window* existing = activate_window_kind(4, "KintsugiOS Documentation");
    if (existing) {
        menu = 0;
        return;
    }
    gui_window* w = create_window("KintsugiOS Documentation", 220, 90, 600, 420, 4);
    if (!w) {
        toast("Cannot open documentation");
        menu = 0;
        return;
    }
    text_copy(w->text, sizeof(w->text),
        "KintsugiOS Documentation\n"
        "\n"
        "WORKSPACE\n"
        "Menu bar: File, Edit, View, Help. K opens Start.\n"
        "Drag a title bar to move a window; drag its lower-right corner to resize.\n"
        "Arrows / W A S D move the focused window; M maximizes, N minimizes.\n"
        "Ctrl+S saves a document, Esc closes a menu or dialog.\n"
        "\n"
        "APPLICATIONS\n"
        "KGFM  - file manager: Home, Bin, Etc, Logs, Root.\n"
        "KGED  - graphic editor: Pen, Erase, Clear.\n"
        "KGTERM - shell with history, ANSI colors and live output.\n"
        "KMonitor / KSystem - processes, services and resources.\n"
        "Settings - theme, wallpaper, Dock, mixer and system.\n"
        "\n"
        "TUI APPLICATIONS\n"
        "Launch from Programs or KGTERM. TUI programs share the 12x15\n"
        "console grid, CP866 box drawing and keyboard shortcuts.\n"
        "\n"
        "TIME AND SETTINGS\n"
        "The tray clock shows real system time from the CMOS RTC.\n"
        "Appearance and Dock layout persist in /home/user/KGUI.CFG.\n"
        "Reopen this document from Help or the Start menu.\n");
    w->text_length = text_length(w->text);
    w->text_top = 0;
    draw_window(w);
    menu = 0;
}

static void drag_begin(gui_window* w) {
    drag_index = (int)(w - windows);
}

/* Dragging repaints the scene from the retained wallpaper and window surfaces
 * instead of pasting a window-sized snapshot. The old code restored the patch
 * captured under the original position, which corrupted whatever was actually
 * beneath the new position (other windows, shadows) and left visible trails. */
static void drag_move(gui_window* w, int old_x, int old_y) {
    if (drag_index != (int)(w - windows)) {
        return;
    }
    gfx_dirty dirty = { 0, 0, 0, 0, 0 };
    gfx_dirty_add(&dirty, old_x - 4, old_y - 4, w->width + 8, w->height + 8);
    gfx_dirty_add(&dirty, w->x - 4, w->y - 4, w->width + 8, w->height + 8);
    cursor_erase();
    compose_hold_present = 1;
    compose(&dirty);
    compose_hold_present = 0;
    /* compose() already painted the shadow and the window for the union of
     * the old and new rectangles; repainting the whole window here doubled
     * the work of every drag frame. */
    cursor_move(gui_mouse.x, gui_mouse.y, &dirty);
}

static void drag_end(void) {
    drag_index = -1;
}

static void gui_shutdown(void) {
    if (cli_child_pid > 0) {
        cli_finish(1);
    }
    if (tui_child_pid > 0) {
        kill(tui_child_pid);
        tui_finish();
    }
    if (gui_child_pid > 0) {
        kill(gui_child_pid);
        wait(gui_child_pid);
    }
    syscall(KOS_SYS_TUI_ATTACH, 0, 0, 0, 0);
    for (int i = 0; i < 8; ++i) {
        if (external_surface[i]) {
            gfx_surface_destroy(external_surface[i]);
            external_surface[i] = 0;
        }
    }
    gfx_exit_to_terminal();
}

static void activate_icon(int index) {
    gui_window* w = 0;
    if (index == 0) {
        w = create_window("My Computer", 60, 40, 520, 320, 0);
        if (w) {
            text_copy(w->path, sizeof(w->path), "/");
            fm_refresh(w);
        }
    } else if (index == 1) {
        create_window("KGTERM", 80, 400, 680, 320, 2);
    } else if (index == 2) {
        create_window("KGED - Editor", 680, 50, 520, 320, 1);
    } else if (index == 3) {
        create_window("Recycle Bin", 360, 200, 420, 220, 7);
    }
}

static void toggle_maximize(gui_window* w) {
    if (!w->maximized) {
        w->saved_x = w->x;
        w->saved_y = w->y;
        w->saved_width = w->width;
        w->saved_height = w->height;
        /* Start below the menu bar: at y=2 the title bar (and every window
         * button) sat under the 24 px system bar and could not be clicked. */
        w->x = 4;
        w->y = MENUBAR_HEIGHT + 2;
        w->width = screen_width - 8;
        w->height = screen_height - MENUBAR_HEIGHT - TASKBAR_HEIGHT - 6;
        w->maximized = 1;
    } else {
        w->x = w->saved_x;
        w->y = w->saved_y;
        w->width = w->saved_width;
        w->height = w->saved_height;
        w->maximized = 0;
    }
    window_surface_rebuilt(w);
    draw_window(w);
}

static void window_finish(gui_window* w) {
    int index = (int)(w - windows);
    gfx_surface_destroy(w->surface);
    if (w->canvas) {
        gfx_surface_destroy(w->canvas);
    }
    unsigned char* bytes = (unsigned char*)w;
    for (unsigned i = 0; i < sizeof(*w); ++i) {
        bytes[i] = 0;
    }
    int position = 0;
    while (position < MAX_WINDOWS && zorder[position] != index) {
        ++position;
    }
    if (position < MAX_WINDOWS) {
        for (int i = position; i < MAX_WINDOWS - 1; ++i) {
            zorder[i] = zorder[i + 1];
        }
        zorder[MAX_WINDOWS - 1] = -1;
    }
    --window_count;
    focused = -1;
    for (int i = MAX_WINDOWS - 1; i >= 0; --i) {
        int index = zorder[i];
        if (zvalid(index) && windows[index].used && !windows[index].minimized) {
            focused = index;
            break;
        }
    }
}

static void close_window(gui_window* w) {
    if (!w) {
        return;
    }
    /* Closing animates out: the slot stays in the z-order until the fade
     * completes, then the real teardown runs through window_finish(). */
    w->anim_close = 1;
    w->anim_progress = 0;
    w->used = 1;
    int index = (int)(w - windows);
    int position = 0;
    while (position < MAX_WINDOWS && zorder[position] != index) {
        ++position;
    }
    if (position < MAX_WINDOWS) {
        for (int i = position; i < MAX_WINDOWS - 1; ++i) {
            zorder[i] = zorder[i + 1];
        }
        zorder[MAX_WINDOWS - 1] = index;
    }
    focused = -1;
    for (int i = MAX_WINDOWS - 1; i >= 0; --i) {
        int idx = zorder[i];
        if (zvalid(idx) && windows[idx].used && !windows[idx].minimized) {
            focused = idx;
            break;
        }
    }
}

static void run_program(const char* name);
static void gui_shutdown(void);

static void dock_launch_index(int index) {
    static const int map[5][2] = {
        { 2, 0 },
        { 1, 1 },
        { 2, 1 },
        { 2, 2 },
        { 2, 3 }
    };
    if (index >= 0 && index < 5) {
        launch_category_item(map[index][0], map[index][1]);
    }
}

static void launch_category_item(int category, int item) {
    if (category < 0 || category > 4 || item < 0 || item >= program_count(category)) {
        return;
    }
    const char* name = program_names[category][item];
    if (text_equal(name, "KGFM")) {
        if (!activate_window_kind(0, "KGFM - Files")) {
            create_window("KGFM - Files", 80, 50, 560, 340, 0);
        }
    } else if (text_equal(name, "KGED")) {
        if (!activate_window_kind(1, "KGED - Editor")) {
            create_window("KGED - Editor", 700, 50, 520, 320, 1);
        }
    } else if (text_equal(name, "KGTERM")) {
        if (!activate_window_kind(2, "KGTERM")) {
            create_window("KGTERM", 80, 400, 680, 320, 2);
        }
    } else if (text_equal(name, "Notepad")) {
        if (!activate_window_kind(4, "Notepad")) {
            create_window("Notepad", 700, 400, 520, 320, 4);
        }
    } else if (text_equal(name, "KCED")) {
        /* create_window() installs the runnable Build/Run template. */
        gui_window* editor = activate_window_kind(10, "KCED - Code Editor");
        if (!editor) {
            create_window("KCED - Code Editor", 120, 60, 720, 460, 10);
        }
    } else if (text_equal(name, "KMonitor")) {
        if (!activate_window_kind(8, "KMonitor")) {
            create_window("KMonitor", 380, 120, 560, 400, 8);
        }
    } else if (text_equal(name, "KSystem")) {
        if (!activate_window_kind(9, "KSystem")) {
            create_window("KSystem", 400, 180, 600, 400, 9);
        }
    } else {
        run_program(name);
    }
}

static void run_program(const char* name) {
    /* KCED is a native GUI document, not a terminal program: launching it by
     * name must open its editor window, otherwise Build/Run never appears. */
    if (text_equal_ci(name, "KCED")) {
        gui_window* editor = activate_window_kind(10, "KCED - Code Editor");
        if (!editor) {
            editor = create_window("KCED - Code Editor", 120, 60, 720, 460, 10);
        }
        if (editor) {
            raise_window((int)(editor - windows));
        }
        return;
    }
    /* An external GUI client with the same name is already running: raise it
     * instead of spawning a second copy in the terminal. */
    kos_gui_window_info* external = external_cache;
    int external_count = external_sync();
    for (int i = 0; i < external_count; ++i) {
        if (text_equal_ci(external[i].title, name)) {
            gfx_window_raise(external[i].id);
            external_focus = external[i].id;
            focused = -1;
            toast("Activated");
            return;
        }
    }
    gui_window* term = 0;
    for (int i = 0; i < MAX_WINDOWS; ++i) {
        if (windows[i].used && windows[i].kind == 2 && !windows[i].minimized) {
            term = &windows[i];
            break;
        }
    }
    if (!term) {
        term = create_window("KGTERM", 80, 400, 680, 320, 2);
    }
    if (!term) {
        toast("Cannot open terminal");
        return;
    }
    raise_window((int)(term - windows));
    char command[128];
    text_copy(command, sizeof(command), name);
    char* argv[8];
    int argc;
    split_command(command, argv, &argc);
    if (argc) {
        term_launch(term, argv[0], argv, argc);
    }
}

/* Shared by the Build/Run toolbar and the ^B/^R shortcuts. */
static void code_build_action(gui_window* w, int run) {
    char source[160], binary[160], command[384];
    code_build_paths(source, sizeof(source), binary, sizeof(binary));
    /* Save first: KCC reads exactly the file the editor just wrote. */
    notepad_save(w, source);
    /* .asm sources go through KASM, everything else through KCC. */
    u32 length = text_length(source);
    int is_asm = length >= 4 && text_equal(source + length - 4, ".asm");
    if (run) {
        run_program(binary);
        toast("Running in KGTERM");
    } else {
        snprintf(command, sizeof(command), "%s %s -o %s", is_asm ? "kasm" : "kcc", source, binary);
        run_program(command);
        toast(is_asm ? "Assembling in KGTERM" : "Building in KGTERM");
    }
}

int main(int argc, char** argv) {
    int open_settings =
        argc > 1 && (text_equal_ci(argv[1], "settings") || text_equal_ci(argv[1], "--settings"));
    syscall(KOS_SYS_GFX_MODE, 1, 0, 0, 0);
    kos_gfx_info info;
    if (gfx_screen_info(&info)) {
        return 1;
    }
    screen_width = (int)info.width;
    screen_height = (int)info.height;
    desktop = gfx_surface_create(screen_width, screen_height);
    if (!desktop) {
        return 1;
    }
    wallpaper_color_a = gui_theme.desktop;
    wallpaper_color_b = gui_theme.accent;
    settings_load();
    /* Aqua uses the smoothed face; legacy themes keep the crisp pixel look. */
    gfx_font_set_smooth(gui_theme.aqua);
    gfx_font_set_bold(0);
    settings_user_count = 0;
    /* Read /etc/passwd into a small table for the Settings window. */
    {
        char data[1024];
        int size = syscall(2, (u32) "/etc/passwd", 0, (u32)data, sizeof(data) - 1);
        if (size > 0) {
            data[size] = 0;
            char* line = data;
            while (*line && settings_user_count < 8) {
                char* end = line;
                while (*end && *end != '\n' && *end != '\r') {
                    ++end;
                }
                char saved = *end;
                *end = 0;
                char* colon = line;
                while (*colon && *colon != ':') {
                    ++colon;
                }
                if (*colon) {
                    *colon = 0;
                    text_copy(settings_users[settings_user_count++], 32, line);
                    *colon = ':';
                }
                if (!saved) {
                    break;
                }
                line = end + 1;
            }
        }
    }

    /* Leave the left column clear for desktop shortcuts: a window must never
     * open on top of an icon label. */
    create_window("KGFM - Files", 150, 50, 540, 330, 0);
    create_window("KGED - Editor", 720, 50, 520, 310, 1);
    create_window("KGTERM", 150, 402, 650, 316, 2);
    create_window("Welcome", 830, 402, 400, 316, 3);
    if (open_settings) {
        create_window("Settings", 140, 36, 700, 570, 5);
    }

    gfx_dirty dirty = { 0, 0, 0, 0, 0 };
    syscall(KOS_SYS_MOUSE, (u32)&gui_mouse, 0, 0, 0);
    compose(&dirty);
    cursor_move(gui_mouse.x, gui_mouse.y, 0);

    for (;;) {
        ++gui_frame;
        kos_mouse mouse;
        int changed = 0;
        /* Toast lifetime belongs to the event pump, not to a painter: a
         * one-off notification must expire even when nothing else changes. */
        if (gui_toast_until > 0) {
            --gui_toast_until;
            if (!gui_toast_until) {
                changed = 1;
            }
        }
        /* One cheap frame per second keeps the tray clock honest while idle.
         * Typing no longer has to redraw the whole Dock for the clock. */
        int clock_tick = (gui_frame % 100) == 0;
        if (clock_tick) {
            changed = 1;
        }
        syscall(KOS_SYS_MOUSE, (u32)&mouse, 0, 0, 0);
        int old_x = gui_mouse.x, old_y = gui_mouse.y;
        /* Sampled only when something real changed: sequence grows on every
         * poll, so it can schedule a frame but must not decide content. */
        int mouse_changed = mouse.x != gui_mouse.x || mouse.y != gui_mouse.y
            || mouse.buttons != gui_mouse.buttons || mouse.wheel != gui_mouse.wheel;
        gui_mouse = mouse;
        /* The pointer hit area extends a couple of pixels past the visible
         * sprite so thin NeXTSTEP-style controls stay easy to grab. */
        mouse.x += GUI_CURSOR_HIT_MARGIN;
        mouse.y += GUI_CURSOR_HIT_MARGIN;
        if (mouse_changed) {
            int only_motion =
                (mouse.buttons == previous_buttons && !mouse.wheel && (mouse.x != old_x || mouse.y != old_y));
            if (only_motion) {
                if (dragging) {
                    /* drag_move() owns the frame: it recomposes the scene,
                     * paints the moving window and presents once. */
                } else if (changed || gui_defer_present || context_open || menu || global_menu_column >= 0) {
                    cursor_move(mouse.x, mouse.y, 0);
                } else {
                    /* Чистое перемещение: два маленьких прямоугольника
                     * вместо пересборки всего экрана. */
                    cursor_glide(old_x, old_y, mouse.x, mouse.y);
                }
                if (context_open) {
                    int mx, my, mw, mh;
                    context_menu_rect(&mx, &my, &mw, &mh);
                    int item = -1;
                    if (mouse.x >= mx && mouse.x < mx + mw && mouse.y >= my && mouse.y < my + mh) {
                        item = (mouse.y - my - 3) / 22;
                        if (item < 0 || item >= context_count) {
                            item = -1;
                        }
                    }
                    if (item != context_hover) {
                        context_hover = item;
                        changed = 1;
                    }
                }
            } else {
                changed = 1;
            }
        }
        unsigned pressed = mouse.buttons & ~previous_buttons;
        unsigned released = previous_buttons & ~mouse.buttons;
        previous_buttons = mouse.buttons;
        int key = syscall(8, 0, 0, 0, 0);
        /* Editor build shortcuts must be handled before the `!typing` gate.
         * After a build the terminal takes focus, so fall back to the open
         * code editor instead of dropping ^R just because KGTERM is active. */
        if (key == 2 || key == 18) {
            int editor = focused >= 0 && windows[focused].used && windows[focused].kind == 10 ? focused : -1;
            if (editor < 0) {
                for (int i = 0; i < MAX_WINDOWS; ++i) {
                    if (windows[i].used && windows[i].kind == 10) {
                        editor = i;
                        break;
                    }
                }
            }
            if (editor >= 0) {
                code_build_action(&windows[editor], key == 18);
                key = 0;
                changed = 1;
            }
        }
        if (key == 5) { /* Ctrl+E opens (or raises) the GUI code editor. */
            run_program("KCED");
            key = 0;
            changed = 1;
        }
        if (cli_child_pid > 0) {
            ++cli_frames;
            if (cli_poll(cli_window)) {
                changed = 1;
            }
            int alive = 1;
            if (cli_frames % POLL_INTERVAL == 0) {
                kos_process_info list[16];
                int count = syscall(16, (u32)list, 16, 0, 0);
                alive = 0;
                for (int i = 0; i < count && i < 16; ++i) {
                    if (list[i].pid == (u32)cli_child_pid && list[i].state != KOS_PROC_ZOMBIE) {
                        alive = 1;
                        break;
                    }
                }
            }
            if (!alive) {
                cli_finish(0);
                changed = 1;
            } else if (key == 3) { /* Ctrl+C cancels a running command. */
                cli_finish(1);
                key = 0;
                changed = 1;
            } else {
                key = 0;
            }
        }
        if (tui_child_pid > 0) {
            int tui_changed = syscall(KOS_SYS_TUI_READ, (u32)tui_cells, 0, 0, 0);
            int alive = 1;
            if (gui_frame % POLL_INTERVAL == 0) {
                kos_process_info list[16];
                int count = syscall(16, (u32)list, 16, 0, 0);
                alive = 0;
                for (int i = 0; i < count && i < 16; ++i) {
                    if (list[i].pid == (u32)tui_child_pid && list[i].state != KOS_PROC_ZOMBIE) {
                        alive = 1;
                        break;
                    }
                }
            }
            if (!alive) {
                tui_finish();
                changed = 1;
            } else {
                /* The compositor owns the console: forward keys to the child,
                 * keeping Escape for itself so a TUI can always be closed. */
                if (key == 27) {
                    kill(tui_child_pid);
                    tui_finish();
                    changed = 1;
                } else if (key) {
                    syscall(KOS_SYS_KEY_INJECT, (u32)tui_child_pid, (u32)key, 0, 0);
                }
                if (tui_changed) {
                    changed = 1;
                }
            }
            key = 0;
        }
        if (gui_child_pid > 0 && gui_frame % 20 == 0) {
            kos_process_info list[16];
            int count = syscall(16, (u32)list, 16, 0, 0);
            int alive = 0;
            for (int i = 0; i < count && i < 16; ++i) {
                if (list[i].pid == (u32)gui_child_pid && list[i].state != KOS_PROC_ZOMBIE) {
                    alive = 1;
                    break;
                }
            }
            if (!alive) {
                wait(gui_child_pid);
                gui_child_pid = -1;
                changed = 1;
            }
        }

        /* Forward pointer and key input to the active external client in its
         * own window coordinates. Without the release/move events a client
         * cannot tell a completed click from a held button. */
        if (external_focus > 0) {
            kos_gui_window_info info;
            if (external_locate(external_focus, &info)) {
                if (mouse.x != old_x || mouse.y != old_y) {
                    kos_gui_event event = {
                        KOS_GUI_EV_MOVE, mouse.x - info.x, mouse.y - info.y, mouse.buttons & 7, 0
                    };
                    gfx_window_post(external_focus, &event);
                    changed = 1;
                }
                if (released) {
                    kos_gui_event event = {
                        KOS_GUI_EV_RELEASE, mouse.x - info.x, mouse.y - info.y, released & 7, 0
                    };
                    gfx_window_post(external_focus, &event);
                    if (!mouse.buttons) {
                        external_focus = -1;
                    }
                    changed = 1;
                }
                if (key) {
                    kos_gui_event event = { KOS_GUI_EV_KEY, 0, 0, 0, key };
                    gfx_window_post(external_focus, &event);
                    key = 0;
                }
            } else {
                external_focus = -1;
            }
        }

        gui_window* focused_window = focused >= 0 ? &windows[focused] : 0;

        gui_defer_present = 0;
        if (dragging && (mouse.buttons & 1) && focused_window && !focused_window->maximized) {
            int nx = mouse.x - drag_dx, ny = mouse.y - drag_dy;
            if (nx < 0) {
                nx = 0;
            }
            if (ny < MENUBAR_HEIGHT + 2) {
                ny = MENUBAR_HEIGHT + 2;
            }
            if (nx + focused_window->width > screen_width) {
                nx = screen_width - focused_window->width;
            }
            if (ny + focused_window->height > screen_height - TASKBAR_HEIGHT) {
                ny = screen_height - TASKBAR_HEIGHT - focused_window->height;
            }
            if (nx != focused_window->x || ny != focused_window->y) {
                int old_x = focused_window->x, old_y = focused_window->y;
                focused_window->x = nx;
                focused_window->y = ny;
                if (drag_index == (int)(focused_window - windows)) {
                    cursor_erase();
                    drag_move(focused_window, old_x, old_y);
                } else {
                    changed = 1;
                }
            }
        } else {
            if (dragging) {
                drag_end();
                changed = 1;
            }
            dragging = 0;
        }
        if (resizing && (mouse.buttons & 1) && focused_window && !focused_window->maximized) {
            int nw = mouse.x - focused_window->x + 8;
            int nh = mouse.y - focused_window->y + 8;
            int max_w = screen_width - 4 - focused_window->x;
            int max_h = screen_height - TASKBAR_HEIGHT - focused_window->y;
            if (nw > max_w) {
                nw = max_w;
            }
            if (nh > max_h) {
                nh = max_h;
            }
            if (nw < 200) {
                nw = 200;
            }
            if (nh < 120) {
                nh = 120;
            }
            if (nw != focused_window->width || nh != focused_window->height) {
                focused_window->width = nw;
                focused_window->height = nh;
                window_surface_rebuilt(focused_window);
                draw_window(focused_window);
                changed = 1;
            }
        } else {
            resizing = 0;
        }

        if (menu >= 3 && menu != 6) {
            int dx, dy, dw, dh;
            dialog_rect(&dx, &dy, &dw, &dh);
            int cancel_x, action_x, button_y;
            dialog_buttons(dx, dy, dw, dh, &cancel_x, &action_x, &button_y);
            if (pressed & 1) {
                if (mouse.x >= dx + dw - 26 && mouse.x < dx + dw - 8 && mouse.y >= dy + 4
                    && mouse.y < dy + 20) {
                    menu = 0;
                    changed = 1;
                } else if (mouse.y >= button_y) {
                    /* Cancel occupies the left slot, the action (OK / Search /
                     * Run / Save) the right one: identical size and top edge, so
                     * the pair is symmetric and both ends are clickable. */
                    if (mouse.x >= cancel_x && mouse.x < cancel_x + 72) {
                        menu = 0; /* Cancel */
                        changed = 1;
                    } else if (mouse.x >= action_x && mouse.x < action_x + 72) {
                        if (menu == 3) {
                            search_count = 0;
                            search_directory("/bin", dialog_input, 0);
                            search_directory("/etc", dialog_input, 0);
                        } else if (menu == 4) {
                            run_program(dialog_input);
                        } else if (menu == 7) {
                            fm_apply_name();
                        } else if (menu == 8 && dialog_window_index >= 0) {
                            notepad_save(
                                &windows[dialog_window_index], dialog_input[0] ? dialog_input : "note.txt");
                        }
                        menu = 0;
                        changed = 1;
                    } else {
                        menu = 0;
                        changed = 1;
                    }
                }
            }
            if (key == 27) {
                menu = 0;
                changed = 1;
            } else if (key) {
                char encoded[4];
                unsigned added = text_key(key, encoded);
                if (added && dialog_length + (int)added < (int)sizeof(dialog_input) - 1) {
                    for (unsigned i = 0; i < added; ++i) {
                        dialog_input[dialog_length++] = encoded[i];
                    }
                    dialog_input[dialog_length] = 0;
                    changed = 1;
                } else if (key == 8 && dialog_length) {
                    dialog_input[--dialog_length] = 0;
                    changed = 1;
                } else if (key == '\n') {
                    if (menu == 3) {
                        search_count = 0;
                        search_directory("/bin", dialog_input, 0);
                        search_directory("/etc", dialog_input, 0);
                    } else if (menu == 4) {
                        run_program(dialog_input);
                    } else if (menu == 7) {
                        fm_apply_name();
                        menu = 0;
                    } else if (menu == 8 && dialog_window_index >= 0) {
                        notepad_save(
                            &windows[dialog_window_index], dialog_input[0] ? dialog_input : "note.txt");
                        menu = 0;
                    }
                    changed = 1;
                }
            }
            if (changed) {
                cursor_erase();
                compose(&dirty);
                cursor_move(mouse.x, mouse.y, 0);
            }
            syscall(KOS_SYS_SLEEP, 10, 0, 0, 0);
            continue;
        }

        int context_handled = 0;
        if (context_open && (pressed & 1)) {
            int mx, my, mw, mh;
            context_menu_rect(&mx, &my, &mw, &mh);
            int item = (mouse.y - my - 3) / 22;
            if (mouse.x >= mx && mouse.x < mx + mw && item >= 0 && item < context_count) {
                context_action(item);
            } else {
                context_open = 0;
            }
            changed = 1;
            context_handled = 1;
        } else if (pressed & 2) {
            if (!menu && mouse.y < screen_height - TASKBAR_HEIGHT) {
                int target = window_at(mouse.x, mouse.y);
                if (target >= 0) {
                    gui_window* w = &windows[target];
                    int ly = mouse.y - w->y;
                    if (ly < TITLE_HEIGHT) {
                        open_context_menu(mouse.x, mouse.y, target, 2); /* system menu */
                    } else if (w->kind == 0) {
                        int content_y = window_content_y();
                        int list_y = content_y + 29 + 28 + 20;
                        if (ly >= list_y) {
                            open_context_menu(mouse.x, mouse.y, target, 1);
                        } else {
                            open_context_menu(mouse.x, mouse.y, target, 3);
                        }
                    } else {
                        open_context_menu(mouse.x, mouse.y, target, 2);
                    }
                } else {
                    open_context_menu(mouse.x, mouse.y, -1, 0);
                }
            }
            changed = 1;
            context_handled = 1;
        }
        if (mouse.wheel && !menu && !context_open) {
            /* Wheel is delivered without a button edge, so it cannot live
             * inside the click branch. Hit-test the pointer instead. */
            int target = window_at(mouse.x, mouse.y);
            if (target >= 0) {
                gui_window* ww = &windows[target];
                int up = mouse.wheel > 0;
                if (ww->kind == 0) {
                    ww->top += up ? -1 : 1;
                    if (ww->top < 0) {
                        ww->top = 0;
                    }
                } else if (ww->kind == 2) {
                    ww->out_top += up ? -2 : 2;
                    if (ww->out_top < 0) {
                        ww->out_top = 0;
                    }
                } else if (ww->kind == 4 || ww->kind == 10) {
                    ww->text_top += up ? -3 : 3;
                    if (ww->text_top < 0) {
                        ww->text_top = 0;
                    }
                }
                changed = 1;
            }
        }
        if ((pressed & 1) && !context_handled) {
            int icon_hit = -1;
            /* Windows sit above the desktop. A click that lands on a window
             * (its close button included) must never reach an icon hidden
             * underneath it. */
            int over_window = window_at(mouse.x, mouse.y) >= 0;
            if (!over_window && mouse.y < screen_height - TASKBAR_HEIGHT) {
                kos_gui_window_info probe[8];
                int probes = external_sync();
                for (int i = 0; i < probes; ++i) {
                    if (probe[i].minimized) {
                        continue;
                    }
                    if (mouse.x >= probe[i].x && mouse.x < probe[i].x + probe[i].width
                        && mouse.y >= probe[i].y && mouse.y < probe[i].y + probe[i].height) {
                        over_window = 1;
                        break;
                    }
                }
            }
            if (!menu && !over_window && mouse.y < screen_height - TASKBAR_HEIGHT) {
                for (int i = 0; i < DESKTOP_ICON_COUNT; ++i) {
                    const desktop_icon* icon = &desktop_icons[i];
                    int lx, ly, lw, lh;
                    desktop_icon_rect(icon, &lx, &ly, &lw, &lh);
                    if (mouse.x >= lx && mouse.x < lx + lw && mouse.y >= ly && mouse.y < ly + lh) {
                        icon_hit = i;
                        break;
                    }
                }
            }
            if (global_menu_column >= 0) {
                int count = global_menu_count(global_menu_column);
                int mx = 42 + global_menu_column * 64;
                if (mouse.y >= MENUBAR_HEIGHT && mouse.y < MENUBAR_HEIGHT + count * 18 + 4 && mouse.x >= mx
                    && mouse.x < mx + 152) {
                    int item = (mouse.y - MENUBAR_HEIGHT - 4) / 18;
                    gui_window* active = focused >= 0 && zvalid(focused) ? &windows[focused] : 0;
                    window_menu_action(active, global_menu_column, item);
                }
                global_menu_column = -1;
                changed = 1;
            } else if (mouse.y < MENUBAR_HEIGHT) {
                if (mouse.x >= 4 && mouse.x < 34) {
                    menu = menu == 1 ? 0 : 1;
                } else {
                    int column = (mouse.x - 42) / 64;
                    gui_window* active = focused >= 0 && zvalid(focused) ? &windows[focused] : 0;
                    if (column >= 0 && column < 4 && global_menu_enabled(active, column)) {
                        global_menu_column = column;
                        menu = 0;
                    }
                }
                changed = 1;
            } else if (icon_hit >= 0) {
                int double_click = icon_hit == last_icon_click && gui_frame - last_icon_tick < 40;
                selected_icon = icon_hit;
                last_icon_click = icon_hit;
                last_icon_tick = gui_frame;
                if (double_click) {
                    activate_icon(icon_hit);
                }
                changed = 1;
            } else {
                int task_y = screen_height - TASKBAR_HEIGHT;
                int start_y = MENUBAR_HEIGHT;
                int dock_x, dock_pinned, dock_running;
                dock_layout(&dock_x, &dock_pinned, &dock_running);
                if (mouse.y >= task_y && mouse.x >= dock_x && mouse.x < dock_x + DOCK_TILE) {
                    menu = menu == 1 ? 0 : 1; /* K launcher is the first Dock tile */
                    changed = 1;
                } else if (
                    menu == 1 && mouse.x >= 6 && mouse.x < 214 && mouse.y >= start_y + 34
                    && mouse.y < start_y + 250) {
                    int item = (mouse.y - start_y - 34) / 24;
                    if (item == 0) {
                        menu = 2;
                    } else if (item == 1 || item == 4) {
                        menu = 3;
                        dialog_input[0] = 0;
                        dialog_length = 0;
                        search_count = 0;
                    } else if (item == 2) {
                        menu = 4;
                        dialog_input[0] = 0;
                        dialog_length = 0;
                    } else if (item == 3) {
                        if (!activate_window_kind(5, "Settings")) {
                            create_window("Settings", 140, 36, 700, 570, 5);
                        }
                        menu = 0;
                    } else if (item == 5) {
                        open_help_document();
                    } else if (item == 7) {
                        syscall(KOS_SYS_SHUTDOWN, 0, 0, 0, 0);
                        return 0;
                    } else if (item == 8) {
                        gui_shutdown();
                        return 0;
                    } else if (item >= 0 && item <= 5) {
                        toast("Command started");
                    } else {
                        menu = 0;
                    }
                    changed = 1;
                } else if (
                    menu == 2 && mouse.x >= 68 && mouse.x < 256 && mouse.y >= start_y + 34
                    && mouse.y < start_y + 220) {
                    int item = (mouse.y - start_y - 34) / 28;
                    if (item >= 0 && item <= 4) {
                        program_category = item;
                        menu = 6;
                    } else {
                        menu = 1;
                    }
                    changed = 1;
                } else if (
                    menu == 6 && mouse.x >= 68 && mouse.x < 286 && mouse.y >= start_y + 34
                    && mouse.y < start_y + start_menu_height() - 4) {
                    int item = (mouse.y - start_y - 34) / 28;
                    if (item >= 0 && item < program_count(program_category)) {
                        launch_category_item(program_category, item);
                        menu = 0;
                    } else {
                        menu = 2; /* "Back" */
                    }
                    changed = 1;
                } else if (mouse.y >= screen_height - DOCK_HEIGHT) {
                    /* One geometry function for hover, painting and clicks. */
                    int hit = dock_hovered_index();
                    if (hit == 0) {
                        menu = menu == 1 ? 0 : 1;
                    } else if (hit > 0 && hit < 100) {
                        dock_launch_index(hit - 1);
                    } else if (hit >= 100) {
                        int index = hit - 100;
                        gui_window* w = &windows[index];
                        w->minimized = !w->minimized;
                        if (!w->minimized) {
                            raise_window(index);
                        } else if (focused == index) {
                            focused = -1;
                        }
                    }
                    changed = 1;
                } else {
                    kos_gui_window_info* external = external_cache;
                    int external_count = external_sync();
                    int external_target = -1, external_index = -1;
                    for (int i = 0; i < external_count; ++i) {
                        if (external[i].minimized) {
                            continue;
                        }
                        if (mouse.x >= external[i].x && mouse.x < external[i].x + external[i].width
                            && mouse.y >= external[i].y && mouse.y < external[i].y + external[i].height) {
                            external_target = external[i].id;
                            external_index = i;
                            break;
                        }
                    }
                    if (external_target > 0) {
                        gfx_window_raise(external_target);
                        external_focus = external_target;
                        focused = -1;
                        kos_gui_event event = { KOS_GUI_EV_PRESS,
                                                mouse.x - external[external_index].x,
                                                mouse.y - external[external_index].y,
                                                mouse.buttons & 7,
                                                0 };
                        gfx_window_post(external_target, &event);
                        changed = 1;
                    } else {
                        int target = window_at(mouse.x, mouse.y);
                        if (target >= 0) {
                            gui_window* w = &windows[target];
                            int lx = mouse.x - w->x, ly = mouse.y - w->y;
                            int caption = fluent_caption_hit(w, lx, ly);
                            if (gui_theme.fluent && caption >= 0) {
                                if (caption == 2) {
                                    close_window(w);
                                } else if (caption == 0) {
                                    w->minimized = 1;
                                    if (focused == target) {
                                        focused = -1;
                                    }
                                } else {
                                    toggle_maximize(w);
                                }
                                changed = 1;
                            } else if (
                                !gui_theme.fluent && ly >= TITLE_BUTTON_Y
                                && ly < TITLE_BUTTON_Y + TITLE_BUTTON_SIZE && lx >= TITLE_CLOSE_X
                                && lx < TITLE_ZOOM_X + TITLE_BUTTON_SIZE) {
                                if (lx < TITLE_CLOSE_X + TITLE_BUTTON_SIZE) {
                                    close_window(w);
                                } else if (lx < TITLE_MIN_X + TITLE_BUTTON_SIZE) {
                                    w->minimized = 1;
                                    if (focused == target) {
                                        focused = -1;
                                    }
                                } else {
                                    toggle_maximize(w);
                                }
                                changed = 1;
                            } else if (lx >= w->width - 14 && ly >= w->height - 14) {
                                raise_window(target);
                                resizing = 1;
                            } else if (ly < window_title_height()) {
                                int wi = (int)(w - windows);
                                int double_click = wi == last_title_click && gui_frame - last_title_tick < 40;
                                last_title_click = wi;
                                last_title_tick = gui_frame;
                                raise_window(target);
                                if (double_click) {
                                    toggle_maximize(w);
                                } else {
                                    cursor_erase();
                                    dragging = 1;
                                    drag_dx = lx;
                                    drag_dy = ly;
                                    drag_begin(w);
                                }
                                changed = 1;
                            } else {
                                raise_window(target);
                                int content_y = window_content_y();
                                int status_y = w->height - STATUS_HEIGHT;
                                if (w->kind == 10 && ly >= content_y + CODE_TOOLBAR_Y
                                    && ly < content_y + CODE_TOOLBAR_Y + 20) {
                                    if (lx >= CODE_NEW_X && lx < CODE_NEW_X + CODE_NEW_W) {
                                        w->text_length = 0;
                                        w->text[0] = 0;
                                        w->text_cursor = 0;
                                        w->file_path[0] = 0;
                                        document_title(w, 0);
                                        toast("New file - Save As to name it");
                                    } else if (lx >= CODE_OPEN_X && lx < CODE_OPEN_X + CODE_OPEN_W) {
                                        activate_window_kind(0, "KGFM - Files");
                                        toast("Open a file from Finder");
                                    } else if (lx >= CODE_SAVE_X && lx < CODE_SAVE_X + CODE_SAVE_W) {
                                        if (w->file_path[0]) {
                                            notepad_save(w, w->file_path);
                                        } else {
                                            open_save_dialog(w);
                                        }
                                    } else if (lx >= CODE_BUILD_X && lx < CODE_BUILD_X + CODE_BUILD_W) {
                                        code_build_action(w, 0);
                                    } else if (lx >= CODE_RUN_X && lx < CODE_RUN_X + CODE_RUN_W) {
                                        code_build_action(w, 1);
                                    }
                                    changed = 1;
                                    goto content_done;
                                }
                                if (mouse.wheel) {
                                    if (w->kind == 0) {
                                        w->top += mouse.wheel > 0 ? -1 : 1;
                                        if (w->top < 0) {
                                            w->top = 0;
                                        }
                                    } else if (w->kind == 2) {
                                        w->out_top += mouse.wheel > 0 ? -1 : 1;
                                        if (w->out_top < 0) {
                                            w->out_top = 0;
                                        }
                                    }
                                }
                                if (w->kind == 4 || w->kind == 10) {
                                    /* Click places the caret, exactly like a real
                                     * editor. The geometry matches the painters. */
                                    int columns = editor_columns(w);
                                    int text_y = content_y + (w->kind == 10 ? CODE_TOOLBAR_H : 0) + 6;
                                    if (ly >= text_y) {
                                        int row = (ly - text_y) / 15 + w->text_top;
                                        int column = (lx - (w->kind == 10 ? CODE_TEXT_X : 14)) / 12;
                                        if (column < 0) {
                                            column = 0;
                                        }
                                        w->text_cursor = text_index_at(w, columns, row, column);
                                        text_scroll_into_view(w, columns, editor_rows(w));
                                        changed = 1;
                                    }
                                }
                                if (w->kind == 9) {
                                    int bar_y = content_y + 4;
                                    int list_y = bar_y + 30;
                                    if (ly >= bar_y && ly < bar_y + 22) {
                                        if (lx >= 14 && lx < 130) {
                                            w->sys_tab = 0;
                                            w->sys_selected = 0;
                                        } else if (lx >= 136 && lx < 240) {
                                            w->sys_tab = 1;
                                            w->sys_selected = 0;
                                        } else if (lx >= w->width - 96 && lx < w->width - 18) {
                                            system_action(w, 3);
                                        }
                                    } else if (ly >= status_y - 32 && ly < status_y - 8) {
                                        if (w->sys_tab == 0 && lx >= 14 && lx < 110) {
                                            system_action(w, 0);
                                        } else if (w->sys_tab == 1 && lx >= 14 && lx < 86) {
                                            system_action(w, 1);
                                        } else if (w->sys_tab == 1 && lx >= 92 && lx < 164) {
                                            system_action(w, 2);
                                        }
                                    } else if (ly >= list_y + 18) {
                                        int row = (ly - list_y - 18) / 18;
                                        int limit = w->sys_tab == 0 ? sys_process_count : SYS_SERVICE_COUNT;
                                        if (row >= 0 && row < limit) {
                                            w->sys_selected = row;
                                        }
                                    }
                                } else if (w->kind == 5) {
                                    settings_click(w, lx, ly);
                                    changed = 1;
                                } else if (w->kind == 0) {
                                    int address_y = content_y + 29;
                                    int list_y = address_y + 28;
                                    int list_h = status_y - list_y - 6;
                                    int rows_y = list_y + 20;
                                    int shelf_x = w->width - 124;
                                    int list_right = shelf_x - 8;
                                    if (ly >= content_y + 3 && ly < content_y + 23) {
                                        if (lx >= 10 && lx < 62) {
                                            fm_up(w); /* Back */
                                        } else if (lx >= 66 && lx < 110) {
                                            fm_up(w); /* Up */
                                        } else if (lx >= 114 && lx < 166) {
                                            fm_action = 1;
                                            dialog_input[0] = 0;
                                            dialog_length = 0;
                                            menu = 7;
                                        } else if (lx >= 170 && lx < 222) {
                                            toast("Explorer view");
                                        } else if (lx >= 226 && lx < 278) {
                                            text_copy(w->path, sizeof(w->path), "/home/user");
                                            w->selected = w->top = 0;
                                            fm_refresh(w);
                                        }
                                    } else if (lx >= shelf_x && ly >= list_y && ly < status_y - 6) {
                                        int item = (ly - list_y - 22) / 30;
                                        if (item >= 0 && item < w->shelf_count) {
                                            w->shelf_selected = item;
                                            text_copy(w->path, sizeof(w->path), w->shelf[item]);
                                            w->selected = w->top = 0;
                                            fm_refresh(w);
                                        }
                                    } else if (ly >= list_y && ly < status_y - 6) {
                                        int index = w->top + (ly - rows_y) / 20;
                                        if (lx < list_right - 8 && index >= 0 && index < w->entry_count) {
                                            int same = index == last_click_index
                                                && (int)(w - windows) == last_click_window
                                                && gui_frame - last_click_tick < 40;
                                            w->selected = index;
                                            last_click_index = index;
                                            last_click_window = (int)(w - windows);
                                            last_click_tick = gui_frame;
                                            if (same) {
                                                fm_open(w);
                                            }
                                        } else if (lx >= list_right - 8 && lx < list_right + 4) {
                                            int visible = (list_h - 18) / 20;
                                            int max_top =
                                                w->entry_count > visible ? w->entry_count - visible : 0;
                                            int rel = ly - rows_y;
                                            if (rel < 0) {
                                                w->top -= visible;
                                            } else if (rel >= list_h - 28) {
                                                w->top += visible;
                                            } else if (max_top && list_h > 28) {
                                                w->top = rel * max_top / (list_h - 28);
                                            }
                                            if (w->top < 0) {
                                                w->top = 0;
                                            }
                                            if (w->top > max_top) {
                                                w->top = max_top;
                                            }
                                        }
                                    }
                                } else if (w->kind == 1 && w->canvas) {
                                    int canvas_y = content_y + 28;
                                    if (ly >= content_y && ly < content_y + 20) {
                                        const u32 palette[] = { GFX_BLACK,
                                                                GFX_RED,
                                                                GFX_RGB(0, 128, 0),
                                                                gui_theme.title,
                                                                GFX_RGB(255, 255, 0),
                                                                GFX_WHITE };
                                        if (lx >= 10 && lx < 76) {
                                            w->tool = 0;
                                        } else if (lx >= 82 && lx < 148) {
                                            w->tool = 1;
                                        } else if (lx >= 154 && lx < 220) {
                                            gfx_clear(w->canvas, GFX_WHITE);
                                        } else {
                                            for (int i = 0; i < 6; ++i) {
                                                if (lx >= 228 + i * 22 && lx < 248 + i * 22) {
                                                    w->color = palette[i];
                                                }
                                            }
                                        }
                                        changed = 1;
                                    }
                                    int cx = lx - 10, cy = ly - canvas_y - 2;
                                    if (cx >= 0 && cy >= 0 && cx < w->canvas->width
                                        && cy < w->canvas->height) {
                                        int size = w->tool == 1 ? 6 : 3;
                                        gfx_fill(
                                            w->canvas,
                                            cx - size / 2,
                                            cy - size / 2,
                                            size,
                                            size,
                                            w->tool == 1 ? GFX_WHITE : w->color);
                                        w->last_paint_x = cx;
                                        w->last_paint_y = cy;
                                        w->drawing = 1;
                                    }
                                } else if (w->kind == 4) {
                                    if (mouse.wheel) {
                                        w->text_top -= mouse.wheel > 0 ? 2 : -2;
                                        if (w->text_top < 0) {
                                            w->text_top = 0;
                                        }
                                    }
                                }
                                changed = 1;
                            }
                        } else if (menu) {
                            menu = 0;
                            changed = 1;
                        }
                    content_done:;
                    }
                }
            }
        }

        /* Keyboard handling must run every frame, not only on mouse clicks. */
        if (focused_window && focused_window->drawing && (mouse.buttons & 1) && focused_window->kind == 1
            && focused_window->canvas) {
            int cx = mouse.x - focused_window->x - 10;
            int cy = mouse.y - focused_window->y - (window_content_y() + 28) - 2;
            if (cx >= 0 && cy >= 0 && cx < focused_window->canvas->width
                && cy < focused_window->canvas->height) {
                int size = focused_window->tool == 1 ? 6 : 3;
                u32 color = focused_window->tool == 1 ? GFX_WHITE : focused_window->color;
                /* Interpolate so fast pointer moves leave a continuous stroke. */
                gfx_line(
                    focused_window->canvas,
                    focused_window->last_paint_x,
                    focused_window->last_paint_y,
                    cx,
                    cy,
                    size,
                    color);
                focused_window->last_paint_x = cx;
                focused_window->last_paint_y = cy;
                paint_window = focused_window;
                paint_dirty = 1;
            }
        } else if (!(mouse.buttons & 1)) {
            if (focused_window) {
                focused_window->drawing = 0;
            }
        }

        if (key) {
            int menu_at_key = menu;
            changed = 1;
            focused_window = focused >= 0 ? &windows[focused] : 0;
            /* With no text window focused the terminal still owns typing, so
             * the Start shortcut never swallows ordinary characters. */
            if (!menu
                && !(
                    focused_window && focused_window->used
                    && (focused_window->kind == 2 || focused_window->kind == 4 || focused_window->kind == 6
                        || focused_window->kind == 8 || focused_window->kind == 9
                        || focused_window->kind == 10))) {
                for (int i = 0; i < MAX_WINDOWS; ++i) {
                    if (windows[i].used && windows[i].kind == 2 && !windows[i].minimized) {
                        raise_window(i);
                        focused_window = &windows[i];
                        break;
                    }
                }
            }
            int typing = focused_window && focused_window->used
                && (focused_window->kind == 2 || focused_window->kind == 4 || focused_window->kind == 6
                    || focused_window->kind == 8 || focused_window->kind == 9 || focused_window->kind == 10);
            if (key == 27) {
                menu = 0;
                global_menu_column = -1;
                context_open = 0;
            } else if (key == 9 && !(focused_window && focused_window->kind == 6)) {
                for (int step = 1; step <= MAX_WINDOWS; ++step) {
                    int candidate = (focused + step + MAX_WINDOWS) % MAX_WINDOWS;
                    if (windows[candidate].used && !windows[candidate].minimized) {
                        raise_window(candidate);
                        break;
                    }
                }
                changed = 1;
            } else if ((key == 's' || key == 'S') && !typing) {
                menu = menu == 1 ? 0 : 1;
                changed = 1;
            } else if (menu == 1 && key >= '1' && key <= '9') {
                int item = key - '1';
                if (item == 0) {
                    menu = 2;
                } else if (item == 1 || item == 4) {
                    menu = 3;
                    dialog_input[0] = 0;
                    dialog_length = 0;
                    search_count = 0;
                } else if (item == 2) {
                    menu = 4;
                    dialog_input[0] = 0;
                    dialog_length = 0;
                } else if (item == 3) {
                    if (!activate_window_kind(5, "Settings")) {
                        create_window("Settings", 140, 36, 700, 570, 5);
                    }
                    menu = 0;
                } else if (item == 5) {
                    open_help_document();
                } else if (item == 7) {
                    syscall(KOS_SYS_SHUTDOWN, 0, 0, 0, 0);
                    return 0;
                } else if (item == 8) {
                    gui_shutdown();
                    return 0;
                } else {
                    menu = 0;
                }
                changed = 1;
            } else if (menu == 2 && key >= '1' && key <= '6') {
                int category = key - '1';
                if (category < 5) {
                    program_category = category;
                    menu = 6;
                } else {
                    menu = 1;
                }
                changed = 1;
            } else if (menu == 6 && key >= '1' && key <= '9') {
                int item = key - '1';
                if (item < program_count(program_category)) {
                    launch_category_item(program_category, item);
                    menu = 0;
                } else if (item == program_count(program_category)) {
                    menu = 2; /* Back */
                }
                changed = 1;
            } else if ((menu == 2 || menu == 6) && (key == '0' || key == 27)) {
                menu = menu == 6 ? 2 : 1;
                changed = 1;
            } else if ((key == 'q' || key == 'Q') && !typing && menu == 0) {
                gui_shutdown();
                return 0;
            }
            /* A menu shortcut must not also be typed into the window it opens. */
            if (menu_at_key) {
                key = 0;
            }
            /* Documented window shortcuts (only when no text field owns input). */
            if (key && !typing && menu == 0 && focused_window && focused_window->used) {
                gui_window* fw = focused_window;
                if (keyboard_resize && !fw->maximized) {
                    if (key == 256) {
                        fw->height -= 16;
                        key = 0;
                    } else if (key == 257) {
                        fw->height += 16;
                        key = 0;
                    } else if (key == 258) {
                        fw->width -= 16;
                        key = 0;
                    } else if (key == 259) {
                        fw->width += 16;
                        key = 0;
                    } else if (key == 'r') {
                        keyboard_resize = 0;
                        key = 0;
                    }
                    if (fw->width < 200) {
                        fw->width = 200;
                    }
                    if (fw->height < 160) {
                        fw->height = 160;
                    }
                    if (fw->x + fw->width > screen_width) {
                        fw->width = screen_width - fw->x;
                    }
                    if (fw->y + fw->height > screen_height - TASKBAR_HEIGHT) {
                        fw->height = screen_height - TASKBAR_HEIGHT - fw->y;
                    }
                    window_surface_rebuilt(fw);
                    changed = 1;
                } else if (!fw->maximized) {
                    if (key == 'w') {
                        fw->y -= 8;
                        gui_keyboard_move = 1;
                        changed = 1;
                        key = 0;
                    } else if (key == 'x') {
                        fw->y += 8;
                        gui_keyboard_move = 1;
                        changed = 1;
                        key = 0;
                    } else if (key == 'a') {
                        fw->x -= 8;
                        gui_keyboard_move = 1;
                        changed = 1;
                        key = 0;
                    } else if (key == 'd') {
                        fw->x += 8;
                        gui_keyboard_move = 1;
                        changed = 1;
                        key = 0;
                    } else if (key == 'n') {
                        fw->minimized = 1;
                        focused = -1;
                        changed = 1;
                        key = 0;
                    } else if (key == 'm') {
                        toggle_maximize(fw);
                        changed = 1;
                        key = 0;
                    } else if (key == 'r') {
                        keyboard_resize = 1;
                        toast("Resize: arrows, R to finish");
                        key = 0;
                    }
                    if (fw->x < 0) {
                        fw->x = 0;
                    }
                    if (fw->y < MENUBAR_HEIGHT + 2) {
                        fw->y = MENUBAR_HEIGHT + 2;
                    }
                    if (fw->x + fw->width > screen_width) {
                        fw->x = screen_width - fw->width;
                    }
                    if (fw->y + fw->height > screen_height - TASKBAR_HEIGHT) {
                        fw->y = screen_height - TASKBAR_HEIGHT - fw->height;
                    }
                } else if (key == 'm') {
                    toggle_maximize(fw);
                    changed = 1;
                    key = 0;
                }
            }
            focused_window = focused >= 0 ? &windows[focused] : 0;
            if (focused_window && focused_window->used && focused_window->kind == 9) {
                int limit = focused_window->sys_tab == 0 ? sys_process_count : SYS_SERVICE_COUNT;
                if (key == 256) {
                    if (focused_window->sys_selected > 0) {
                        --focused_window->sys_selected;
                    }
                    changed = 1;
                } else if (key == 257) {
                    if (focused_window->sys_selected + 1 < limit) {
                        ++focused_window->sys_selected;
                    }
                    changed = 1;
                } else if (key == '\n' || key == 'k') {
                    system_action(focused_window, focused_window->sys_tab == 0 ? 0 : 1);
                    changed = 1;
                } else if (key == 'f' || key == 'r') {
                    system_action(focused_window, 3);
                    changed = 1;
                } else if (key == '\t' || key == 'p' || key == 's') {
                    focused_window->sys_tab = focused_window->sys_tab ? 0 : 1;
                    focused_window->sys_selected = 0;
                    changed = 1;
                }
            } else if (focused_window && focused_window->used && focused_window->kind == 2) {
                char encoded[4];
                unsigned added = text_key(key, encoded);
                if (added && focused_window->input_length + (int)added < 120) {
                    for (unsigned i = 0; i < added; ++i) {
                        focused_window->input[focused_window->input_length++] = encoded[i];
                    }
                    focused_window->input[focused_window->input_length] = 0;
                    changed = 1;
                } else if (key == 8 && focused_window->input_length) {
                    focused_window->input[--focused_window->input_length] = 0;
                    changed = 1;
                } else if (key == 256 && focused_window->history_pos > 0) {
                    --focused_window->history_pos;
                    text_copy(
                        focused_window->input,
                        sizeof(focused_window->input),
                        focused_window->history[focused_window->history_pos]);
                    focused_window->input_length = text_length(focused_window->input);
                    changed = 1;
                } else if (key == 257 && focused_window->history_pos < focused_window->history_count) {
                    ++focused_window->history_pos;
                    if (focused_window->history_pos == focused_window->history_count) {
                        focused_window->input[0] = 0;
                        focused_window->input_length = 0;
                    } else {
                        text_copy(
                            focused_window->input,
                            sizeof(focused_window->input),
                            focused_window->history[focused_window->history_pos]);
                        focused_window->input_length = text_length(focused_window->input);
                    }
                    changed = 1;
                } else if (key == '\n') {
                    term_execute(focused_window);
                    focused_window->input[0] = 0;
                    focused_window->input_length = 0;
                    changed = 1;
                }
            } else if (
                focused_window && focused_window->used
                && (focused_window->kind == 4 || focused_window->kind == 10)) {
                gui_window* ed = focused_window;
                if (ed->kind == 10 && (key == 2 || key == 18)) {
                    /* ^B build, ^R run — same actions as the toolbar. */
                    code_build_action(ed, key == 18);
                    key = 0;
                    changed = 1;
                } else if (key == 19 || key == 1) { /* Ctrl+S / Ctrl+A: save and save as */
                    if (key == 1 || !ed->file_path[0]) {
                        open_save_dialog(ed);
                    } else {
                        notepad_save(ed, ed->file_path);
                    }
                    key = 0;
                    changed = 1;
                } else {
                    int columns = editor_columns(ed);
                    int rows = editor_rows(ed);
                    if (ed->text_cursor > ed->text_length) {
                        ed->text_cursor = ed->text_length;
                    }
                    if (key == 258 || key == 259) { /* Left / Right */
                        if (key == 258) {
                            if (ed->text_cursor > 0) {
                                --ed->text_cursor;
                                while (ed->text_cursor > 0
                                       && ((unsigned char)ed->text[ed->text_cursor] & 0xc0) == 0x80) {
                                    --ed->text_cursor;
                                }
                            }
                        } else if (ed->text_cursor < ed->text_length) {
                            ++ed->text_cursor;
                            while (ed->text_cursor < ed->text_length
                                   && ((unsigned char)ed->text[ed->text_cursor] & 0xc0) == 0x80) {
                                ++ed->text_cursor;
                            }
                        }
                        changed = 1;
                    } else if (key == 256 || key == 257) { /* Up / Down: keep the column */
                        int row, col;
                        text_rowcol(ed, columns, &row, &col);
                        int target = key == 256 ? row - 1 : row + 1;
                        if (target < 0) {
                            target = 0;
                        }
                        ed->text_cursor = text_index_at(ed, columns, target, col);
                        changed = 1;
                    } else if (key == 260 || key == 261) { /* Home / End */
                        int row, col;
                        text_rowcol(ed, columns, &row, &col);
                        if (key == 260) {
                            ed->text_cursor = text_index_at(ed, columns, row, 0);
                        } else {
                            int next = text_index_at(ed, columns, row + 1, 0);
                            if (next > 0 && next <= ed->text_length && ed->text[next - 1] == '\n') {
                                --next;
                            }
                            ed->text_cursor = next;
                        }
                        changed = 1;
                    } else if (key == 265 || key == 266) { /* Page Up / Page Down */
                        int row, col;
                        text_rowcol(ed, columns, &row, &col);
                        int target = row + (key == 265 ? -rows : rows);
                        if (target < 0) {
                            target = 0;
                        }
                        ed->text_cursor = text_index_at(ed, columns, target, col);
                        changed = 1;
                    } else if (key == 262) { /* Delete at the caret */
                        text_remove(ed, ed->text_cursor, 1);
                        changed = 1;
                    } else if (key == 8) { /* Backspace */
                        if (ed->text_cursor > 0) {
                            int start = ed->text_cursor - 1;
                            while (start > 0 && ((unsigned char)ed->text[start] & 0xc0) == 0x80) {
                                --start;
                            }
                            text_remove(ed, start, ed->text_cursor - start);
                            ed->text_cursor = start;
                            changed = 1;
                        }
                    } else {
                        char encoded[4];
                        unsigned added = text_key(key, encoded);
                        if (!added && key == '\n') {
                            encoded[0] = '\n';
                            added = 1;
                        }
                        if (!added && key == 9) {
                            for (int i = 0; i < 4; ++i) {
                                encoded[i] = ' ';
                            }
                            added = 4;
                        }
                        if (added && ed->text_length + (int)added < NOTE_CAPACITY - 1) {
                            for (int i = ed->text_length; i >= ed->text_cursor; --i) {
                                ed->text[i + (int)added] = ed->text[i];
                            }
                            for (unsigned i = 0; i < added; ++i) {
                                ed->text[ed->text_cursor + (int)i] = encoded[i];
                            }
                            ed->text_cursor += (int)added;
                            ed->text_length += (int)added;
                            changed = 1;
                        }
                    }
                    if (changed) {
                        text_scroll_into_view(ed, columns, rows);
                    }
                }
            } else if (focused_window && focused_window->used && focused_window->kind == 0) {
                if (key == 256 || key == 'w') {
                    focused_window->selected -= focused_window->selected > 0;
                    changed = 1;
                } else if (key == 257 || key == 'x') {
                    if (focused_window->selected + 1 < focused_window->entry_count) {
                        ++focused_window->selected;
                    }
                    changed = 1;
                } else if (key == '\n' || key == ' ') {
                    fm_open(focused_window);
                    changed = 1;
                } else if (key == 258 || key == 'a') {
                    fm_up(focused_window);
                    changed = 1;
                }
            } else if (focused_window && focused_window->used && focused_window->kind == 6) {
                char encoded[4];
                unsigned added = text_key(key, encoded);
                char* field = focused_window->admin_field ? focused_window->admin_command
                                                          : focused_window->admin_password;
                int length = focused_window->admin_field ? text_length(focused_window->admin_command)
                                                         : text_length(focused_window->admin_password);
                if (added && length + (int)added < 120) {
                    for (unsigned i = 0; i < added; ++i) {
                        field[length++] = encoded[i];
                    }
                    field[length] = 0;
                    changed = 1;
                } else if (key == 8 && length) {
                    field[--length] = 0;
                    changed = 1;
                } else if (key == '\t') {
                    focused_window->admin_field = !focused_window->admin_field;
                    changed = 1;
                } else if (key == '\n') {
                    if (!syscall(KOS_SYS_AUTH, (u32) "root", (u32)focused_window->admin_password, 0, 0)) {
                        if (syscall(KOS_SYS_ELEVATE, (u32) "root", (u32)focused_window->admin_password, 0, 0)
                            == 0) {
                            /* Launch the requested program with one-shot root. */
                            char path[160];
                            if (focused_window->admin_command[0] == '/') {
                                text_copy(path, sizeof(path), focused_window->admin_command);
                            } else {
                                text_copy(path, sizeof(path), "/bin/");
                                int n = text_length(path), i = 0;
                                while (focused_window->admin_command[i] && n + i + 4 < (int)sizeof(path)) {
                                    path[n + i] = focused_window->admin_command[i];
                                    ++i;
                                }
                                path[n + i] = '.';
                                path[n + i + 1] = 'E';
                                path[n + i + 2] = 'L';
                                path[n + i + 3] = 'F';
                                path[n + i + 4] = 0;
                            }
                            char* args[] = { focused_window->admin_command, 0 };
                            int pid = spawn(path, 1, args);
                            if (pid >= 0) {
                                wait(pid);
                            }
                            syscall(KOS_SYS_CANCEL_ELEVATE, 0, 0, 0, 0);
                            text_copy(
                                focused_window->admin_output,
                                sizeof(focused_window->admin_output),
                                "launched");
                        } else {
                            text_copy(
                                focused_window->admin_output,
                                sizeof(focused_window->admin_output),
                                "elevation failed");
                        }
                    } else {
                        text_copy(
                            focused_window->admin_output,
                            sizeof(focused_window->admin_output),
                            "wrong password");
                    }
                    changed = 1;
                }
            } else if (focused_window && focused_window->used && focused_window->kind == 1) {
                if (key == '1') {
                    focused_window->tool = 0;
                    changed = 1;
                } else if (key == '2') {
                    focused_window->tool = 1;
                    changed = 1;
                } else if (key == 'c' && focused_window->canvas) {
                    gfx_clear(focused_window->canvas, GFX_WHITE);
                    changed = 1;
                }
            }
        }

        /* Dock magnification is an animation: keep the pump alive while it
         * grows or retracts, and cleanly retract it under modal overlays. */
        int dock_animating = dock_tick();
        if (dock_animating) {
            changed = 1;
        }

        int external_only = 0;
        int animating = 0;
        for (int i = 0; i < MAX_WINDOWS; ++i) {
            if (windows[i].used && (windows[i].anim_open || windows[i].anim_close)) {
                animating = 1;
                break;
            }
        }
        if (animating) {
            /* Keep open/close animations alive frame by frame. */
            changed = 1;
        }
        gui_window* live_window = 0;
        {
            /* External clients change their windows through the kernel WM;
             * only recompose when their generation actually changes. */
            static u32 last_external_gen;
            u32 gen = (u32)syscall(KOS_SYS_GFX_WINDOW_GEN, 0, 0, 0, 0);
            if (gen != last_external_gen) {
                last_external_gen = gen;
                if (!changed) {
                    external_only = 1;
                }
                changed = 1;
            }
            /* Keep live monitors fresh (five updates per second). */
            if (gui_frame % POLL_INTERVAL == 0) {
                for (int i = 0; i < MAX_WINDOWS; ++i) {
                    if (windows[i].used && !windows[i].minimized
                        && (windows[i].kind == 8 || windows[i].kind == 9)) {
                        if (!changed) {
                            live_window = &windows[i];
                        }
                        changed = 1;
                        break;
                    }
                }
            }
        }
        if (paint_window && paint_dirty && !changed && !overlay_prev.valid && menu == 0 && !context_open
            && global_menu_column < 0) {
            /* Painting only touches one window surface: repaint that
             * rectangle instead of the whole 1280x800 frame. */
            gui_mouse = mouse;
            gfx_dirty partial = { 0, 0, 0, 0, 0 };
            gfx_dirty_add(
                &partial, paint_window->x, paint_window->y, paint_window->width, paint_window->height);
            cursor_erase();
            draw_window(paint_window);
            gfx_blit(
                desktop,
                paint_window->x,
                paint_window->y,
                paint_window->surface,
                0,
                0,
                paint_window->width,
                paint_window->height);
            cursor_move(gui_mouse.x, gui_mouse.y, &partial);
        } else if (changed) {
            gui_mouse = mouse;
            cursor_erase();
            gfx_dirty frame = { 0, 0, 0, 0, 0 };
            int full_frame = 0;
            int animation_only = animating && !external_only && !live_window && !key && !menu && !context_open
                && !dragging && !resizing && !keyboard_resize;
            /* Dock-only easing touches nothing but the Dock strip. It must not
             * swallow a click, a wheel notch or a keystroke in the same frame:
             * that made the UI look unresponsive. */
            int dock_only = dock_animating && !animation_only && !external_only && !live_window && !key
                && !menu && !context_open && !dragging && !resizing && !keyboard_resize && !(pressed & 3)
                && !mouse.wheel;
            if (animation_only) {
                /* Animation and dock easing touch only window rectangles and
                 * the taskbar strip: no need to copy the whole framebuffer. */
                for (int i = 0; i < MAX_WINDOWS; ++i) {
                    gui_window* aw = &windows[i];
                    if (aw->used && (aw->anim_open || aw->anim_close)) {
                        gfx_dirty_add(&frame, aw->x - 4, aw->y - 4, aw->width + 8, aw->height + 8);
                    }
                }
                gfx_dirty_add(
                    &frame, 0, screen_height - TASKBAR_HEIGHT - 8, screen_width, TASKBAR_HEIGHT + 8);
            } else if (dock_only) {
                gfx_dirty_add(
                    &frame, 0, screen_height - TASKBAR_HEIGHT - 8, screen_width, TASKBAR_HEIGHT + 8);
            } else if (external_only) {
                kos_gui_window_info* external = external_cache;
                int count = external_sync();
                for (int i = 0; i < count; ++i) {
                    if (!external[i].minimized) {
                        gfx_dirty_add(
                            &frame, external[i].x, external[i].y, external[i].width, external[i].height);
                    }
                }
                if (!frame.valid) {
                    dirty_full(&frame);
                }
            } else if (live_window) {
                dirty_window_content(&frame, live_window);
                gfx_dirty_add(&frame, 0, screen_height - TASKBAR_HEIGHT, screen_width, TASKBAR_HEIGHT);
            } else if (
                key && !menu && !context_open && focused_window && focused_window->used && !gui_keyboard_move
                && zorder[MAX_WINDOWS - 1] == (int)(focused_window - windows)
                && (focused_window->kind == 0 || focused_window->kind == 2 || focused_window->kind == 4
                    || focused_window->kind == 6 || focused_window->kind == 8 || focused_window->kind == 9
                    || focused_window->kind == 10)) {
                dirty_window_content(&frame, focused_window);
            } else if (
                focused_window && focused_window->used && !focused_window->minimized && !dragging && !resizing
                && !keyboard_resize && !gui_keyboard_move && !menu && !context_open
                && zorder[MAX_WINDOWS - 1] == (int)(focused_window - windows)
                && (focused_window->kind == 2 || focused_window->kind == 4 || focused_window->kind == 6
                    || focused_window->kind == 8 || focused_window->kind == 9
                    || focused_window->kind == 10)) {
                /* Mouse-driven content changes (scroll, list moves) repaint the
                 * focused document window instead of the whole frame. */
                dirty_window_content(&frame, focused_window);
            } else {
                dirty_full(&frame);
                full_frame = 1;
            }
            if (clock_tick) {
                gfx_dirty_add(&frame, 0, screen_height - TASKBAR_HEIGHT, screen_width, TASKBAR_HEIGHT);
            }
            /* An overlay (Start, dialog, menu dropdown, context menu) paints
             * above every window. Both its last rectangle and its new one must
             * be repainted: otherwise closing or moving it leaves fragments. */
            if (overlay_prev.valid) {
                gfx_dirty_add(
                    &frame,
                    overlay_prev.left,
                    overlay_prev.top,
                    overlay_prev.right - overlay_prev.left,
                    overlay_prev.bottom - overlay_prev.top);
            }
            gfx_dirty overlay_now = { 0, 0, 0, 0, 0 };
            overlay_bounds(&overlay_now);
            if (overlay_now.valid) {
                gfx_dirty_add(
                    &frame,
                    overlay_now.left,
                    overlay_now.top,
                    overlay_now.right - overlay_now.left,
                    overlay_now.bottom - overlay_now.top);
            }
            if (dock_mag > 0 || dock_animating) {
                /* A magnified tile grows a few pixels above the dock strip,
                 * and the frame that snaps it back to rest must repaint the
                 * strip too, or the enlarged tile stays on screen. */
                gfx_dirty_add(
                    &frame, 0, screen_height - TASKBAR_HEIGHT - 8, screen_width, TASKBAR_HEIGHT + 8);
            }
            if (gui_deferred_dirty.valid) {
                gfx_dirty_add(
                    &frame,
                    gui_deferred_dirty.left,
                    gui_deferred_dirty.top,
                    gui_deferred_dirty.right - gui_deferred_dirty.left,
                    gui_deferred_dirty.bottom - gui_deferred_dirty.top);
                gui_deferred_dirty.valid = 0;
            }
            gui_keyboard_move = 0;
            /* A full frame caused only by a menu/overlay does not change any
             * window content: their retained surfaces are still valid, so
             * rebuilding every window (and re-rendering all its text) is
             * wasted work. */
            int overlay_frame = (menu || context_open || global_menu_column >= 0 || overlay_prev.valid);
            if (!(full_frame && overlay_frame)) {
                for (int i = 0; i < MAX_WINDOWS; ++i) {
                    if (windows[i].used && !windows[i].minimized
                        && dirty_rect_hit(
                            &frame, windows[i].x, windows[i].y, windows[i].width, windows[i].height)) {
                        draw_window(&windows[i]);
                    }
                }
            }
            compose(&frame);
            gui_defer_present = 0;
            cursor_move(gui_mouse.x, gui_mouse.y, 0);
        }
        paint_window = 0;
        paint_dirty = 0;
        /* Process an input burst back to back; only an idle desktop waits for
         * the timer. Sleeping after every key or pointer event added a whole
         * quantum of latency, which is what made the cursor feel sticky. */
        /* Only real pointer motion or a button/key edge shortens the wait.
         * mouse.sequence changes on every poll, so using mouse_changed here
         * spun the loop at 100% CPU and starved every other task. */
        int input_burst = key || (pressed & 3) || mouse.wheel || mouse.x != old_x || mouse.y != old_y;
        if (!input_burst) {
            syscall(KOS_SYS_SLEEP, 10, 0, 0, 0);
        }
    }
}
