#ifndef USER_GFX_H
#define USER_GFX_H
#include "desktopabi.h"
#include "runtime.h"

/* Per-process pixel surface. The surface is allocated in the calling
 * process's heap; the kernel only sees it during a validated blit syscall. */
typedef struct {
    int width, height;
    u32* pixels;
} gfx_surface;

typedef struct {
    int left, top, right, bottom;
    int valid;
} gfx_dirty;

#define GFX_RGB(r, g, b) ((u32)(((r) << 16) | ((g) << 8) | (b)))
#define GFX_WHITE GFX_RGB(255, 255, 255)
#define GFX_BLACK GFX_RGB(0, 0, 0)

/* Shared look: every GUI application and every primitive reads this theme. */
typedef struct {
    const char* name;
    u32 face, shadow, light, title, title_text, text, accent;
    u32 desktop, selection, success, warning, error;
    int flat;
    int bright_icons;
    /* 1 = Aqua style: capsules, gloss, rounded window corners. 0 = legacy
     * beveled rectangles. Primitives branch on this flag only, so every
     * application picks up the new look without touching its layout. */
    int aqua;
    /* 1 = Mac OS X 10.6 "Snow Leopard" details on top of Aqua: unified light
     * chrome, glossy traffic lights, blue scroll bars with arrow buttons and
     * the 3D Dock shelf. Apps never test this; primitives do. */
    int snow;
    /* 1 = Windows 11 Fluent: Mica-style tinted backdrop drawn from a
     * precomputed noise tile plus banded gradients, pill-shaped controls,
     * soft rounded window corners and a single-pixel hairline. Primitives
     * branch on this flag only, like aqua/snow. */
    int fluent;
} gui_theme_t;

extern gui_theme_t gui_theme;

enum {
    GUI_THEME_CLASSIC = 0,
    GUI_THEME_NEXTSTEP,
    GUI_THEME_MILLENNIUM,
    GUI_THEME_HUMANITY,
    GUI_THEME_FRUIT,
    GUI_THEME_GRAPHITE,
    GUI_THEME_OCEAN,
    GUI_THEME_SOLAR,
    GUI_THEME_LIGHT,
    GUI_THEME_DARK,
    GUI_THEME_BORLAND,
    GUI_THEME_AQUA,
    GUI_THEME_GRAPHITE_AQUA,
    GUI_THEME_SNOW_LEO,
    GUI_THEME_LION,
    GUI_THEME_FLUENT,
    GUI_THEME_COUNT
};

void gfx_theme_set(int id);
int gfx_theme_id(void);
/* Canonical display name of a theme id (never NULL). */
const char* gfx_theme_name(int id);
/* Read-only access to a theme's palette without switching the active one. */
const gui_theme_t* gfx_theme_at(int id);
/* Font face weight: synthesized bold from the 5x7 bitmaps when enabled. */
void gfx_font_set_bold(int enabled);
int gfx_font_bold(void);
/* Bilinear smoothing for the 2x face: softer edges, same 12 px grid. */
void gfx_font_set_smooth(int enabled);
int gfx_font_smooth(void);

#define GFX_FACE (gui_theme.face)
#define GFX_SHADOW (gui_theme.shadow)
#define GFX_LIGHT (gui_theme.light)
#define GFX_DARK (gui_theme.title)
#define GFX_TEAL (gui_theme.desktop)
#define GFX_RED GFX_RGB(180, 40, 40)
#define GFX_GREEN GFX_RGB(40, 180, 40)
#define GFX_BLUE GFX_RGB(40, 40, 180)

gfx_surface* gfx_surface_create(int width, int height);
void gfx_surface_destroy(gfx_surface* surface);
void gfx_clear(gfx_surface* surface, u32 color);
void gfx_fill(gfx_surface* surface, int x, int y, int width, int height, u32 color);
void gfx_hline(gfx_surface* surface, int x, int y, int width, u32 color);
void gfx_vline(gfx_surface* surface, int x, int y, int height, u32 color);
void gfx_line(gfx_surface* surface, int x0, int y0, int x1, int y1, int size, u32 color);
void gfx_blit(
    gfx_surface* destination, int x, int y, const gfx_surface* source, int sx, int sy, int width, int height);
/* Source-over alpha compositing. Source pixels are 0xAARRGGBB. */
void gfx_blit_rgba(
    gfx_surface* destination, int x, int y, const gfx_surface* source, int sx, int sy, int width, int height);
/* Blit a window surface with anti-aliased rounded corners: corner pixels are
 * blended over whatever the desktop already shows. */
void gfx_blit_round(gfx_surface* destination, int x, int y, const gfx_surface* source, int radius);
/* Mirrored, fading copy of the bottom `height` rows: the Dock reflection. */
void gfx_blit_flip_fade(
    gfx_surface* destination, int x, int y, const gfx_surface* source, int height, unsigned strength);
void gfx_blit_scale(
    gfx_surface* destination,
    int x,
    int y,
    const gfx_surface* source,
    int sx,
    int sy,
    int width,
    int height,
    int num,
    int den);
void gfx_text(gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 background);
/* Compact 1x face (6 px advance, 8 px cell) for dense chrome: status bars,
 * tray readouts and list meta columns. */
void gfx_text_small(gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 background);
int gfx_text_small_width(const char* text);
void gfx_text_scaled(
    gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 background, int num, int den);
void gfx_text_clipped(
    gfx_surface* surface, int x, int y, int max_width, const char* text, u32 foreground, u32 background);
void gfx_text_wrapped(
    gfx_surface* surface,
    int x,
    int y,
    int width,
    int line_height,
    const char* text,
    u32 foreground,
    u32 background);
/* One 80x25 TUI cell (12x15 pixels, scaled 2x font) for window terminals. */
void gfx_cell(gfx_surface* surface, int x, int y, unsigned char character, unsigned char attribute);
int gfx_text_width(const char* text);
void gfx_bevel(gfx_surface* surface, int x, int y, int width, int height, int raised);
/* Integer-only vertical gradient (no FPU in the GUI build). */
void gfx_gradient_v(gfx_surface* surface, int x, int y, int width, int height, u32 top, u32 bottom);
/* Anti-aliased rounded rectangle (filled / 1px frame / gradient fill).
 * Radius is clamped to half of the shorter side; corners use 4x4 coverage. */
void gfx_round_rect(gfx_surface* surface, int x, int y, int width, int height, int radius, u32 color);
void gfx_round_frame(gfx_surface* surface, int x, int y, int width, int height, int radius, u32 color);
void gfx_round_gradient(
    gfx_surface* surface, int x, int y, int width, int height, int radius, u32 top, u32 bottom);
/* Same gradient with only the top corners rounded: a window title bar. */
void gfx_round_top_gradient(
    gfx_surface* surface, int x, int y, int width, int height, int radius, u32 top, u32 bottom);
/* Capsule (fully rounded) control body with the Aqua gloss band. */
void gfx_capsule(gfx_surface* surface, int x, int y, int width, int height, u32 top, u32 bottom, u32 border);
/* Soft drop shadow blended into an opaque destination surface. */
/* Fluent material: tinted banded gradient plus a 16x16 noise tile, drawn
 * once per surface region (never per frame). */
void gfx_mica(gfx_surface* surface, int x, int y, int width, int height, u32 top, u32 bottom, unsigned noise);
/* Fluent control: capsule fill with a hairline border and a lit top edge. */
void gfx_fluent_pill(gfx_surface* surface, int x, int y, int width, int height, u32 fill, u32 border);
void gfx_soft_shadow(gfx_surface* surface, int x, int y, int width, int height, int radius, int depth);
/* Text with a one-pixel drop shadow: the embossed Aqua label. */
void gfx_text_shadow(
    gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 shadow, int offset);
/* Integer source-over blend of two opaque colours (alpha 0..255). */
u32 gfx_blend(u32 destination, u32 source, unsigned alpha);
/* Tint a rectangle toward `color` by `alpha` (used for gloss and reflections). */
void gfx_tint(gfx_surface* surface, int x, int y, int width, int height, u32 color, unsigned alpha);
/* Anti-aliased disk and ring: icon bodies, radio buttons, status lamps. */
void gfx_disc(gfx_surface* surface, int cx, int cy, int radius, u32 color);
void gfx_ring(gfx_surface* surface, int cx, int cy, int radius, int thickness, u32 color);
void gfx_groupbox(gfx_surface* surface, int x, int y, int width, int height, const char* label);
void gfx_slider(
    gfx_surface* surface, int x, int y, int width, int height, int value, int maximum, int active);
void gfx_tab(gfx_surface* surface, int x, int y, int width, int height, const char* label, int active);
void gfx_progress(
    gfx_surface* surface, int x, int y, int width, int height, int value, int maximum, u32 color);
void gfx_button(gfx_surface* surface, int x, int y, int width, int height, const char* label, int pressed);
void gfx_titlebar(gfx_surface* surface, int x, int y, int width, const char* title, int active);
/* NeXTSTEP/macOS style titlebar: sunken title plate, leading traffic lights. */
void gfx_titlebar_next(gfx_surface* surface, int x, int y, int width, const char* title, int active);
void gfx_scrollbar(gfx_surface* surface, int x, int y, int height, int position, int total);

void gfx_dirty_add(gfx_dirty* dirty, int x, int y, int width, int height);
void gfx_present(gfx_surface* surface, int x, int y);
void gfx_present_dirty(gfx_surface* surface, int x, int y, gfx_dirty* dirty);
void gfx_screen_fill(int x, int y, int width, int height, u32 color);
int gfx_screen_info(kos_gfx_info* info);
void gfx_exit_to_terminal(void);

/* External GUI client protocol. Windows are owned by the kernel; a process
 * may draw into its own window and the compositor (kgui) reads/blits them. */
gfx_surface* gfx_image_load_bmp(const char* path);
gfx_surface* gfx_image_load_ppm(const char* path);
/* Decode by extension: .ppm/.pnm -> P6, everything else -> BMP. */
gfx_surface* gfx_image_load(const char* path);

int gfx_window_create(int width, int height);
int gfx_window_close(int id);
int gfx_window_fill(int id, int x, int y, int width, int height, u32 color);
int gfx_window_blit(int id, const gfx_surface* source, int x, int y, int width, int height);
int gfx_window_title(int id, const char* title);
int gfx_window_move(int id, int x, int y);
int gfx_window_resize(int id, int width, int height);
int gfx_window_state(int id, int state);
int gfx_window_raise(int id);
int gfx_window_focus(int id);
int gfx_window_list(kos_gui_window_info* out, int count);
int gfx_window_read(int id, u32* out, int x, int y, int width, int height);
int gfx_window_post(int id, const kos_gui_event* event);
int gfx_window_event(int id, kos_gui_event* event);

#endif
