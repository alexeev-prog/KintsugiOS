#include "gfx.h"

#include "tuiabi.h"

typedef unsigned char u8;
typedef unsigned short u16;
#include "../kernel/drivers/font.h"

static int clamp_value(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

/* Boot default: Aqua. gfx_theme_set() replaces this with the exact table
 * entry as soon as the user (or KGUI.CFG) picks a theme. */
gui_theme_t gui_theme = { "Aqua",
                          GFX_RGB(236, 236, 236),
                          GFX_RGB(150, 154, 160),
                          GFX_RGB(255, 255, 255),
                          GFX_RGB(112, 116, 122),
                          GFX_RGB(24, 24, 26),
                          GFX_RGB(26, 26, 28),
                          GFX_RGB(44, 113, 214),
                          GFX_RGB(58, 96, 140),
                          GFX_RGB(59, 124, 216),
                          GFX_RGB(47, 168, 79),
                          GFX_RGB(224, 138, 32),
                          GFX_RGB(214, 63, 54),
                          0,
                          1,
                          1,
                          0,
                          0 };

static const gui_theme_t themes[GUI_THEME_COUNT] = {
    { "Classic",
     GFX_RGB(192, 192, 192),
     GFX_RGB(96,  96,  96),
     GFX_RGB(224, 224, 224),
     GFX_RGB(0,   0,   128),
     GFX_RGB(255, 255, 255),
     GFX_RGB(0,   0,   0),
     GFX_RGB(0,   0,   160),
     GFX_RGB(0,   128, 128),
     GFX_RGB(0,   0,   128),
     GFX_RGB(40,  160, 40),
     GFX_RGB(180, 60,  60),
     GFX_RGB(160, 60,  60),
     0, 0,
     0, 0,
     0 },
    { "NeXTSTEP",
     GFX_RGB(206, 206, 206),
     GFX_RGB(72,  76,  84),
     GFX_RGB(250, 250, 250),
     GFX_RGB(32,  38,  48),
     GFX_RGB(245, 245, 235),
     GFX_RGB(20,  24,  32),
     GFX_RGB(40,  90,  200),
     GFX_RGB(32,  38,  48),
     GFX_RGB(30,  80,  180),
     GFX_RGB(60,  190, 110),
     GFX_RGB(230, 90,  70),
     GFX_RGB(210, 150, 50),
     1, 1,
     0, 0,
     0 },
    { "Millennium",
     GFX_RGB(212, 208, 200),
     GFX_RGB(90,  90,  90),
     GFX_RGB(255, 255, 255),
     GFX_RGB(10,  36,  106),
     GFX_RGB(255, 255, 255),
     GFX_RGB(0,   0,   0),
     GFX_RGB(49,  106, 197),
     GFX_RGB(58,  110, 165),
     GFX_RGB(10,  36,  106),
     GFX_RGB(48,  140, 64),
     GFX_RGB(170, 50,  50),
     GFX_RGB(150, 110, 40),
     0, 0,
     0, 0,
     0 },
    { "Humanity",
     GFX_RGB(242, 241, 239),
     GFX_RGB(130, 126, 120),
     GFX_RGB(255, 255, 255),
     GFX_RGB(92,  74,  61),
     GFX_RGB(60,  48,  40),
     GFX_RGB(45,  40,  36),
     GFX_RGB(221, 72,  20),
     GFX_RGB(122, 59,  46),
     GFX_RGB(221, 72,  20),
     GFX_RGB(78,  140, 60),
     GFX_RGB(190, 60,  55),
     GFX_RGB(180, 120, 40),
     0, 1,
     0, 0,
     0 },
    { "Fruit",
     GFX_RGB(245, 240, 225),
     GFX_RGB(120, 116, 104),
     GFX_RGB(255, 255, 255),
     GFX_RGB(48,  52,  58),
     GFX_RGB(40,  40,  40),
     GFX_RGB(32,  32,  32),
     GFX_RGB(74,  144, 217),
     GFX_RGB(120, 160, 190),
     GFX_RGB(74,  144, 217),
     GFX_RGB(80,  170, 90),
     GFX_RGB(210, 80,  80),
     GFX_RGB(210, 170, 70),
     1, 1,
     0, 0,
     0 },
    { "Graphite",
     GFX_RGB(72,  76,  82),
     GFX_RGB(32,  34,  38),
     GFX_RGB(110, 116, 124),
     GFX_RGB(24,  26,  30),
     GFX_RGB(230, 232, 236),
     GFX_RGB(222, 226, 232),
     GFX_RGB(150, 170, 200),
     GFX_RGB(34,  38,  44),
     GFX_RGB(90,  130, 190),
     GFX_RGB(90,  180, 120),
     GFX_RGB(220, 100, 90),
     GFX_RGB(210, 170, 80),
     1, 0,
     0, 0,
     0 },
    { "Ocean",
     GFX_RGB(214, 232, 238),
     GFX_RGB(70,  110, 130),
     GFX_RGB(250, 252, 255),
     GFX_RGB(12,  62,  92),
     GFX_RGB(255, 255, 255),
     GFX_RGB(10,  40,  60),
     GFX_RGB(28,  130, 170),
     GFX_RGB(20,  90,  130),
     GFX_RGB(28,  130, 170),
     GFX_RGB(60,  170, 140),
     GFX_RGB(200, 80,  70),
     GFX_RGB(190, 150, 50),
     0, 1,
     0, 0,
     0 },
    { "Solar",
     GFX_RGB(236, 228, 206),
     GFX_RGB(110, 96,  72),
     GFX_RGB(255, 248, 226),
     GFX_RGB(80,  54,  26),
     GFX_RGB(60,  44,  24),
     GFX_RGB(48,  36,  20),
     GFX_RGB(200, 120, 30),
     GFX_RGB(120, 76,  34),
     GFX_RGB(190, 110, 30),
     GFX_RGB(120, 150, 60),
     GFX_RGB(190, 70,  50),
     GFX_RGB(170, 120, 40),
     0, 1,
     0, 0,
     0 },
    /* Light: paper-white controls, high-contrast ink for long reading. */
    { "Light",
     GFX_RGB(245, 245, 245),
     GFX_RGB(150, 150, 150),
     GFX_RGB(255, 255, 255),
     GFX_RGB(30,  60,  130),
     GFX_RGB(255, 255, 255),
     GFX_RGB(20,  24,  32),
     GFX_RGB(30,  90,  190),
     GFX_RGB(224, 232, 242),
     GFX_RGB(20,  80,  180),
     GFX_RGB(30,  140, 80),
     GFX_RGB(200, 60,  50),
     GFX_RGB(180, 130, 40),
     0, 0,
     0, 0,
     0 },
    /* Dark: neutral graphite with cool accents (IDE-friendly). */
    { "Dark",
     GFX_RGB(44,  46,  52),
     GFX_RGB(20,  22,  26),
     GFX_RGB(70,  74,  82),
     GFX_RGB(28,  30,  36),
     GFX_RGB(228, 232, 238),
     GFX_RGB(224, 228, 234),
     GFX_RGB(80,  140, 220),
     GFX_RGB(24,  26,  30),
     GFX_RGB(60,  120, 200),
     GFX_RGB(80,  180, 130),
     GFX_RGB(210, 90,  80),
     GFX_RGB(200, 160, 70),
     1, 0,
     0, 0,
     0 },
    /* Borland: classic blue IDE - cyan face, navy title, bright ink. */
    { "Borland",
     GFX_RGB(192, 208, 208),
     GFX_RGB(96,  112, 112),
     GFX_RGB(224, 240, 240),
     GFX_RGB(0,   0,   128),
     GFX_RGB(255, 255, 255),
     GFX_RGB(0,   32,  96),
     GFX_RGB(0,   96,  176),
     GFX_RGB(0,   80,  128),
     GFX_RGB(0,   64,  160),
     GFX_RGB(32,  144, 96),
     GFX_RGB(176, 48,  48),
     GFX_RGB(176, 128, 32),
     0, 0,
     0, 0,
     0 },
    /* Aqua: Mac OS X 10.1-10.5 - pearl chrome, pinstripes, gumdrop controls,
     * one saturated blue accent. The default desktop face. */
    { "Aqua",
     GFX_RGB(236, 236, 236),
     GFX_RGB(150, 154, 160),
     GFX_RGB(255, 255, 255),
     GFX_RGB(112, 116, 122),
     GFX_RGB(24,  24,  26),
     GFX_RGB(26,  26,  28),
     GFX_RGB(44,  113, 214),
     GFX_RGB(58,  96,  140),
     GFX_RGB(59,  124, 216),
     GFX_RGB(47,  168, 79),
     GFX_RGB(224, 138, 32),
     GFX_RGB(214, 63,  54),
     0, 1,
     1, 1,
     0 },
    /* Graphite Aqua: the same chrome, desaturated - the "Graphite
     * Appearance" that shipped with Mac OS X for colour-critical work. */
    { "Graphite Aqua",
     GFX_RGB(222, 224, 226),
     GFX_RGB(138, 142, 148),
     GFX_RGB(252, 252, 252),
     GFX_RGB(104, 108, 114),
     GFX_RGB(26,  26,  28),
     GFX_RGB(26,  26,  28),
     GFX_RGB(112, 118, 126),
     GFX_RGB(72,  76,  82),
     GFX_RGB(108, 114, 122),
     GFX_RGB(84,  154, 98),
     GFX_RGB(190, 150, 70),
     GFX_RGB(178, 92,  86),
     0, 1,
     0, 1,
     0 },
    /* Snow Leo: Mac OS X 10.6 chrome - neutral pearl body, blue Aqua accent,
     * glass traffic lights, blue scroll bars with arrows, 3D Dock shelf. */
    { "Snow Leo",
     GFX_RGB(236, 236, 236),
     GFX_RGB(152, 154, 158),
     GFX_RGB(255, 255, 255),
     GFX_RGB(108, 112, 118),
     GFX_RGB(18,  18,  20),
     GFX_RGB(20,  20,  22),
     GFX_RGB(51,  117, 215),
     GFX_RGB(38,  48,  62),
     GFX_RGB(52,  118, 214),
     GFX_RGB(62,  170, 92),
     GFX_RGB(232, 150, 42),
     GFX_RGB(208, 64,  58),
     0, 1,
     1, 1,
     0 },
    /* Lion: Mac OS X 10.7 - cooler pearl chrome, one brighter blue accent. */
    { "Lion",
     GFX_RGB(233, 233, 234),
     GFX_RGB(150, 152, 156),
     GFX_RGB(255, 255, 255),
     GFX_RGB(106, 110, 116),
     GFX_RGB(18,  18,  20),
     GFX_RGB(20,  20,  22),
     GFX_RGB(58,  126, 220),
     GFX_RGB(46,  52,  64),
     GFX_RGB(58,  126, 220),
     GFX_RGB(70,  172, 96),
     GFX_RGB(232, 152, 46),
     GFX_RGB(208, 66,  60),
     0, 1,
     0, 1,
     0 },
    /* Windows 11 Fluent: light Mica-tinted chrome, warm off-white body, one
     * soft blue accent and pill-shaped controls. */
    { "Fluent",
     GFX_RGB(243, 243, 243),
     GFX_RGB(196, 196, 197),
     GFX_RGB(255, 255, 255),
     GFX_RGB(32,  32,  32),
     GFX_RGB(28,  28,  30),
     GFX_RGB(26,  26,  28),
     GFX_RGB(0,   95,  184),
     GFX_RGB(28,  28,  30),
     GFX_RGB(0,   103, 192),
     GFX_RGB(15,  123, 15),
     GFX_RGB(157, 93,  0),
     GFX_RGB(196, 43,  28),
     0, 0,
     0, 0,
     1 }
};

void gfx_theme_set(int id) {
    if (id < 0 || id >= GUI_THEME_COUNT) {
        id = GUI_THEME_AQUA;
    }
    gui_theme = themes[id];
}

const gui_theme_t* gfx_theme_at(int id) {
    if (id < 0 || id >= GUI_THEME_COUNT) {
        id = GUI_THEME_AQUA;
    }
    return &themes[id];
}

const char* gfx_theme_name(int id) {
    return gfx_theme_at(id)->name;
}

int gfx_theme_id(void) {
    for (int i = 0; i < GUI_THEME_COUNT; ++i) {
        if (gui_theme.name == themes[i].name) {
            return i;
        }
    }
    return GUI_THEME_NEXTSTEP;
}

/* String instructions move four bytes per micro-op instead of a C loop per
 * pixel. The compositor fills and copies megabytes every frame, so this is
 * the cheapest single optimisation available. */
static void fast_fill(u32* destination, u32 value, u32 count) {
    __asm__ volatile("cld; rep stosl" : "+D"(destination), "+c"(count) : "a"(value) : "memory");
}

static void fast_copy(u32* destination, const u32* source, u32 count) {
    __asm__ volatile("cld; rep movsl" : "+D"(destination), "+S"(source), "+c"(count) : : "memory");
}

/* ---- Aqua foundation: integer alpha, sqrt, anti-aliased corners ---- */

/* (a * b) / 255 without a division: exact for 0..255 inputs. */
static unsigned mul255(unsigned a, unsigned b) {
    unsigned t = a * b + 128u;
    return (t + (t >> 8)) >> 8;
}

static u32 channel_mix(unsigned from, unsigned to, unsigned alpha) {
    return (from * (255u - alpha) + to * alpha) / 255u;
}

/* Source-over blend of two opaque colours. Alpha is 0..255 coverage. */
static u32 blend_rgb(u32 destination, u32 source, unsigned alpha) {
    if (alpha == 0) {
        return destination;
    }
    if (alpha >= 255) {
        return source;
    }
    return GFX_RGB(
        channel_mix((destination >> 16) & 255, (source >> 16) & 255, alpha),
        channel_mix((destination >> 8) & 255, (source >> 8) & 255, alpha),
        channel_mix(destination & 255, source & 255, alpha));
}

u32 gfx_blend(u32 destination, u32 source, unsigned alpha) {
    return blend_rgb(destination, source, alpha);
}

static u32 blend_pixel(gfx_surface* surface, int x, int y, u32 source, unsigned alpha) {
    if (!surface || x < 0 || y < 0 || x >= surface->width || y >= surface->height) {
        return 0;
    }
    u32* pixel = surface->pixels + y * surface->width + x;
    *pixel = blend_rgb(*pixel, source, alpha);
    return 1;
}

/* Integer square root (Newton), exact for the radii used by the GUI. */
static int isqrt_i(int value) {
    if (value <= 0) {
        return 0;
    }
    int guess = value;
    for (int i = 0; i < 4; ++i) {
        int next = (guess + value / guess) / 2;
        if (next >= guess) {
            break;
        }
        guess = next;
    }
    while (guess * guess > value) {
        --guess;
    }
    while ((guess + 1) * (guess + 1) <= value) {
        ++guess;
    }
    return guess;
}

/* Coverage (0..255) of one pixel in a corner square, 4x4 supersampled.
 * `col`/`row` are local to the corner (0..r-1); the arc centre sits at
 * (r, r) in the same local grid. */
static unsigned corner_cov(int col, int row, int radius) {
    if (radius <= 0) {
        return 255;
    }
    int r4 = radius * 4;
    int r4sq = r4 * r4;
    int inside = 0;
    for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) {
            int px = col * 4 + sx * 2 + 1;
            int py = row * 4 + sy * 2 + 1;
            int dx = r4 - px;
            int dy = r4 - py;
            if (dx * dx + dy * dy <= r4sq) {
                ++inside;
            }
        }
    }
    return (unsigned)(inside * 255 / 16);
}

static void round_rect_raw(
    gfx_surface* surface, int x, int y, int width, int height, int radius, u32 color, unsigned alpha) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    int limit = (height < width ? height : width) / 2;
    if (radius > limit) {
        radius = limit;
    }
    if (radius <= 0) {
        if (alpha >= 255) {
            gfx_fill(surface, x, y, width, height, color);
        } else {
            for (int row = 0; row < height; ++row) {
                for (int col = 0; col < width; ++col) {
                    blend_pixel(surface, x + col, y + row, color, alpha);
                }
            }
        }
        return;
    }
    /* Straight middle band: one span per row. */
    if (height > 2 * radius) {
        gfx_fill(surface, x, y + radius, width, height - 2 * radius, color);
    }
    for (int row = 0; row < radius; ++row) {
        /* First fully-covered column decides where the opaque span begins;
         * the remaining corner pixels are blended with partial coverage. */
        int start = 0;
        while (start < radius && corner_cov(start, row, radius) < 255) {
            ++start;
        }
        for (int col = 0; col < start; ++col) {
            unsigned cov = corner_cov(col, row, radius);
            if (!cov) {
                continue;
            }
            unsigned a = alpha >= 255 ? cov : (cov * alpha) / 255;
            blend_pixel(surface, x + col, y + row, color, a);
            blend_pixel(surface, x + width - 1 - col, y + row, color, a);
            blend_pixel(surface, x + col, y + height - 1 - row, color, a);
            blend_pixel(surface, x + width - 1 - col, y + height - 1 - row, color, a);
        }
        if (alpha >= 255) {
            gfx_fill(surface, x + start, y + row, width - 2 * start, 1, color);
            if (height - 1 - row != row) {
                gfx_fill(surface, x + start, y + height - 1 - row, width - 2 * start, 1, color);
            }
        } else {
            for (int col = start; col < width - start; ++col) {
                blend_pixel(surface, x + col, y + row, color, alpha);
                blend_pixel(surface, x + col, y + height - 1 - row, color, alpha);
            }
        }
    }
}

void gfx_tint(gfx_surface* surface, int x, int y, int width, int height, u32 color, unsigned alpha) {
    if (!surface || width <= 0 || height <= 0 || alpha == 0) {
        return;
    }
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            blend_pixel(surface, x + col, y + row, color, alpha);
        }
    }
}

void gfx_disc(gfx_surface* surface, int cx, int cy, int radius, u32 color) {
    if (!surface || radius <= 0) {
        return;
    }
    for (int dy = -radius; dy <= radius; ++dy) {
        int inside = isqrt_i(radius * radius - dy * dy);
        int row = cy + dy;
        if (row < 0 || row >= surface->height) {
            continue;
        }
        gfx_hline(surface, cx - inside, row, 2 * inside + 1, color);
        /* Soften the two boundary pixels: coverage is the horizontal length
         * of the pixel that falls inside the circle. */
        int edge = radius * radius - dy * dy;
        int next = (inside + 1) * (inside + 1);
        if (next > edge) {
            int span = 16 * inside + 16;
            unsigned cov = (unsigned)((edge * 16 - (inside * inside) * 16) / 16);
            (void)span;
            if (cov > 255) {
                cov = 255;
            }
            blend_pixel(surface, cx - inside - 1, row, color, cov);
            blend_pixel(surface, cx + inside + 1, row, color, cov);
        }
    }
}

void gfx_ring(gfx_surface* surface, int cx, int cy, int radius, int thickness, u32 color) {
    if (!surface || radius <= 0 || thickness <= 0) {
        return;
    }
    int inner = radius - thickness;
    if (inner < 0) {
        inner = 0;
    }
    for (int dy = -radius; dy <= radius; ++dy) {
        int outer = isqrt_i(radius * radius - dy * dy);
        int hole = (dy >= -inner && dy <= inner) ? isqrt_i(inner * inner - dy * dy) : -1;
        int row = cy + dy;
        if (row < 0 || row >= surface->height) {
            continue;
        }
        if (hole < 0) {
            gfx_hline(surface, cx - outer, row, 2 * outer + 1, color);
            continue;
        }
        if (outer - hole > 0) {
            gfx_hline(surface, cx - outer, row, outer - hole, color);
            gfx_hline(surface, cx + hole + 1, row, outer - hole, color);
        }
        if (outer == hole) {
            gfx_hline(surface, cx - outer, row, 1, color);
        }
    }
}

void gfx_round_rect(gfx_surface* surface, int x, int y, int width, int height, int radius, u32 color) {
    round_rect_raw(surface, x, y, width, height, radius, color, 255);
}

void gfx_round_frame(gfx_surface* surface, int x, int y, int width, int height, int radius, u32 color) {
    if (!surface || width < 4 || height < 4) {
        return;
    }
    int limit = (height < width ? height : width) / 2;
    if (radius > limit) {
        radius = limit;
    }
    if (radius <= 0) {
        gfx_hline(surface, x, y, width, color);
        gfx_hline(surface, x, y + height - 1, width, color);
        gfx_vline(surface, x, y, height, color);
        gfx_vline(surface, x + width - 1, y, height, color);
        return;
    }
    /* Straight edges between the arcs. */
    gfx_hline(surface, x + radius, y, width - 2 * radius, color);
    gfx_hline(surface, x + radius, y + height - 1, width - 2 * radius, color);
    gfx_vline(surface, x, y + radius, height - 2 * radius, color);
    gfx_vline(surface, x + width - 1, y + radius, height - 2 * radius, color);
    /* Ring = outer coverage minus the coverage one pixel inwards. */
    for (int row = 0; row < radius; ++row) {
        for (int col = 0; col < radius; ++col) {
            unsigned outer = corner_cov(col, row, radius);
            unsigned inner = (col >= 1 && row >= 1) ? corner_cov(col - 1, row - 1, radius - 1) : 0;
            unsigned ring = outer > inner ? outer - inner : 0;
            if (!ring) {
                continue;
            }
            blend_pixel(surface, x + col, y + row, color, ring);
            blend_pixel(surface, x + width - 1 - col, y + row, color, ring);
            blend_pixel(surface, x + col, y + height - 1 - row, color, ring);
            blend_pixel(surface, x + width - 1 - col, y + height - 1 - row, color, ring);
        }
    }
}

/* Title bars only round their top edge: the bottom stays square where it meets
 * the client area, exactly like the unified Mac OS X chrome. */
void gfx_round_top_gradient(
    gfx_surface* surface, int x, int y, int width, int height, int radius, u32 top, u32 bottom) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    int limit = (height < width ? height : width) / 2;
    int r = radius > limit ? limit : radius;
    for (int row = 0; row < height; ++row) {
        int t = height > 1 ? row * 255 / (height - 1) : 0;
        u32 color = GFX_RGB(
            ((top >> 16 & 255) * (255 - t) + (bottom >> 16 & 255) * t) / 255,
            ((top >> 8 & 255) * (255 - t) + (bottom >> 8 & 255) * t) / 255,
            ((top & 255) * (255 - t) + (bottom & 255) * t) / 255);
        if (row >= r) {
            gfx_fill(surface, x, y + row, width, 1, color);
            continue;
        }
        int start = 0;
        while (start < r && corner_cov(start, row, r) < 255) {
            ++start;
        }
        for (int col = 0; col < start; ++col) {
            unsigned cov = corner_cov(col, row, r);
            if (!cov) {
                continue;
            }
            blend_pixel(surface, x + col, y + row, color, cov);
            blend_pixel(surface, x + width - 1 - col, y + row, color, cov);
        }
        gfx_fill(surface, x + start, y + row, width - 2 * start, 1, color);
    }
}

void gfx_round_gradient(
    gfx_surface* surface, int x, int y, int width, int height, int radius, u32 top, u32 bottom) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    int limit = (height < width ? height : width) / 2;
    int r = radius > limit ? limit : radius;
    for (int row = 0; row < height; ++row) {
        int t = height > 1 ? row * 255 / (height - 1) : 0;
        u32 color = GFX_RGB(
            ((top >> 16 & 255) * (255 - t) + (bottom >> 16 & 255) * t) / 255,
            ((top >> 8 & 255) * (255 - t) + (bottom >> 8 & 255) * t) / 255,
            ((top & 255) * (255 - t) + (bottom & 255) * t) / 255);
        int local = row < r ? row : (row >= height - r ? height - 1 - row : -1);
        if (local < 0) {
            gfx_fill(surface, x, y + row, width, 1, color);
            continue;
        }
        int start = 0;
        while (start < r && corner_cov(start, local, r) < 255) {
            ++start;
        }
        for (int col = 0; col < start; ++col) {
            unsigned cov = corner_cov(col, local, r);
            if (!cov) {
                continue;
            }
            blend_pixel(surface, x + col, y + row, color, cov);
            blend_pixel(surface, x + width - 1 - col, y + row, color, cov);
        }
        gfx_fill(surface, x + start, y + row, width - 2 * start, 1, color);
    }
}

void gfx_capsule(gfx_surface* surface, int x, int y, int width, int height, u32 top, u32 bottom, u32 border) {
    if (!surface || width < 6 || height < 6) {
        return;
    }
    int radius = height / 2;
    gfx_round_frame(surface, x, y, width, height, radius, border);
    gfx_round_gradient(surface, x + 1, y + 1, width - 2, height - 2, radius - 1, top, bottom);
    /* Gloss: the upper half is lifted toward white with fading strength. */
    int gloss_h = height / 2 - 1;
    for (int row = 0; row < gloss_h; ++row) {
        unsigned alpha = (unsigned)(120 * (gloss_h - row) / (gloss_h > 0 ? gloss_h : 1));
        gfx_hline(
            surface,
            x + radius - 1,
            y + 1 + row,
            width - 2 * (radius - 1),
            blend_rgb(bottom, GFX_WHITE, alpha / 2));
    }
    /* A crisp one-pixel sheen along the very top of the gumdrop. */
    gfx_hline(surface, x + radius - 1, y + 1, width - 2 * (radius - 1), GFX_RGB(255, 255, 255));
}

void gfx_soft_shadow(gfx_surface* surface, int x, int y, int width, int height, int radius, int depth) {
    (void)radius;
    if (!surface || width <= 0 || height <= 0 || depth <= 0) {
        return;
    }
    /* Ring, not a filled rectangle: the interior is covered by the opaque
     * window, so blending it was pure waste (three full-window passes per
     * frame). Only the perimeter strips are tinted now, which is roughly
     * thirty times less work for the same visible result. */
    u32 shadow_color = GFX_RGB(20, 22, 28);
    for (int layer = depth; layer >= 1; --layer) {
        unsigned alpha = 14;
        gfx_tint(surface, x - layer, y - layer, width + 2 * layer, layer, shadow_color, alpha);
        gfx_tint(surface, x - layer, y + height, width + 2 * layer, layer, shadow_color, alpha);
        gfx_tint(surface, x - layer, y, layer, height, shadow_color, alpha);
        gfx_tint(surface, x + width, y, layer, height, shadow_color, alpha);
        /* Corner squares keep the falloff continuous around the arcs. */
        gfx_tint(surface, x - layer, y - layer, layer, layer, shadow_color, alpha);
        gfx_tint(surface, x + width, y - layer, layer, layer, shadow_color, alpha);
        gfx_tint(surface, x - layer, y + height, layer, layer, shadow_color, alpha);
        gfx_tint(surface, x + width, y + height, layer, layer, shadow_color, alpha);
    }
}

void gfx_text_shadow(
    gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 shadow, int offset) {
    if (!surface || !text) {
        return;
    }
    if (offset != 0) {
        gfx_text(surface, x + offset, y + (offset > 0 ? offset : 0), text, shadow, 0);
    }
    gfx_text(surface, x, y, text, foreground, 0);
}

static const u8* glyph_bits(char character);
static const u8* glyph_bits_ref(char character);

/* Text that must never cross a widget boundary (menus, buttons, titles). */
/* Text with a fixed-point face scale (num/den). num=4, den=4 is the regular
 * face; dock icon magnification uses e.g. num=5, den=4 for 1.25x. */
void gfx_text_scaled(
    gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 background, int num, int den) {
    if (!surface || !text || den < 1 || num < 1) {
        return;
    }
    int cell_w = (12 * num) / den;
    int cell_h = (15 * num) / den;
    if (background) {
        gfx_fill(surface, x, y, cell_w, cell_h, background);
    }
    int thick = (2 * num) / den;
    for (const char* p = text; *p; ++p) {
        const u8* bits = glyph_bits_ref(*p);
        for (int row = 0; row < 7; ++row) {
            u8 bits_row = bits[row];
            for (int col = 0; col < 5; ++col) {
                if (bits_row & (1u << (4 - col))) {
                    int bx = x + (2 * col * num) / den;
                    int by = y + (2 * row * num) / den;
                    for (int dy = 0; dy < thick; ++dy) {
                        int py = by + dy;
                        if (py < 0 || py >= surface->height) {
                            continue;
                        }
                        u32* rowp = surface->pixels + py * surface->width + bx;
                        for (int dx = 0; dx < thick; ++dx) {
                            int px = bx + dx;
                            if (px < 0 || px >= surface->width) {
                                break;
                            }
                            rowp[dx] = foreground;
                        }
                    }
                }
            }
        }
        x += cell_w;
        if (x >= surface->width) {
            break;
        }
    }
}

void gfx_text_clipped(
    gfx_surface* surface, int x, int y, int max_width, const char* text, u32 foreground, u32 background) {
    if (!surface || !text || max_width < 12) {
        return;
    }
    int limit = max_width / 12;
    char line[64];
    int n = 0;
    while (text[n] && n < limit && n + 1 < (int)sizeof(line)) {
        line[n] = text[n];
        ++n;
    }
    line[n] = 0;
    gfx_text(surface, x, y, line, foreground, background);
}

gfx_surface* gfx_surface_create(int width, int height) {
    if (width <= 0 || height <= 0) {
        return 0;
    }
    gfx_surface* surface = malloc(sizeof(gfx_surface));
    if (!surface) {
        return 0;
    }
    surface->pixels = malloc((u32)(width * height * 4));
    if (!surface->pixels) {
        free(surface);
        return 0;
    }
    surface->width = width;
    surface->height = height;
    return surface;
}

void gfx_surface_destroy(gfx_surface* surface) {
    if (!surface) {
        return;
    }
    free(surface->pixels);
    free(surface);
}

void gfx_clear(gfx_surface* surface, u32 color) {
    if (!surface) {
        return;
    }
    fast_fill(surface->pixels, color, (u32)(surface->width * surface->height));
}

void gfx_fill(gfx_surface* surface, int x, int y, int width, int height, u32 color) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    /* Reduce the rectangle before clamping the origin: otherwise a negative
     * x would paint the full width shifted to the left edge. */
    if (x < 0) {
        width += x;
        x = 0;
    }
    if (y < 0) {
        height += y;
        y = 0;
    }
    if (width <= 0 || height <= 0) {
        return;
    }
    if (x >= surface->width || y >= surface->height) {
        return;
    }
    if (x + width > surface->width) {
        width = surface->width - x;
    }
    if (y + height > surface->height) {
        height = surface->height - y;
    }
    if (x == 0 && width == surface->width) {
        /* Full-width spans are one linear string instruction. */
        fast_fill(surface->pixels + y * surface->width, color, (u32)(width * height));
        return;
    }
    for (int row = 0; row < height; ++row) {
        fast_fill(surface->pixels + (y + row) * surface->width + x, color, (u32)width);
    }
}

void gfx_hline(gfx_surface* surface, int x, int y, int width, u32 color) {
    gfx_fill(surface, x, y, width, 1, color);
}

void gfx_vline(gfx_surface* surface, int x, int y, int height, u32 color) {
    gfx_fill(surface, x, y, 1, height, color);
}

void gfx_line(gfx_surface* surface, int x0, int y0, int x1, int y1, int size, u32 color) {
    if (!surface || size < 1) {
        return;
    }
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        gfx_fill(surface, x0 - size / 2, y0 - size / 2, size, size, color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = err * 2;
        if (e2 > -dy) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void gfx_blit(
    gfx_surface* destination,
    int x,
    int y,
    const gfx_surface* source,
    int sx,
    int sy,
    int width,
    int height) {
    if (!destination || !source || width <= 0 || height <= 0) {
        return;
    }
    /* Clip both rectangles. Filling a row with the first source pixel before
     * copying it smeared a solid bar whenever a window was partly off-screen. */
    if (x < 0) {
        sx -= x;
        width += x;
        x = 0;
    }
    if (y < 0) {
        sy -= y;
        height += y;
        y = 0;
    }
    if (sx < 0) {
        x -= sx;
        width += sx;
        sx = 0;
    }
    if (sy < 0) {
        y -= sy;
        height += sy;
        sy = 0;
    }
    if (sx >= source->width || sy >= source->height) {
        return;
    }
    if (x >= destination->width || y >= destination->height) {
        return;
    }
    int limit = source->width - sx;
    if (width > limit) {
        width = limit;
    }
    limit = destination->width - x;
    if (width > limit) {
        width = limit;
    }
    limit = source->height - sy;
    if (height > limit) {
        height = limit;
    }
    limit = destination->height - y;
    if (height > limit) {
        height = limit;
    }
    if (width <= 0 || height <= 0) {
        return;
    }
    for (int row = 0; row < height; ++row) {
        fast_copy(
            destination->pixels + (y + row) * destination->width + x,
            source->pixels + (sy + row) * source->width + sx,
            (u32)width);
    }
}

void gfx_blit_round(gfx_surface* destination, int x, int y, const gfx_surface* source, int radius) {
    if (!destination || !source) {
        return;
    }
    int width = source->width, height = source->height;
    int limit = (height < width ? height : width) / 2;
    if (radius > limit) {
        radius = limit;
    }
    if (radius <= 0) {
        gfx_blit(destination, x, y, source, 0, 0, width, height);
        return;
    }
    for (int row = 0; row < height; ++row) {
        int local = row < radius ? row : (row >= height - radius ? height - 1 - row : -1);
        int start = 0;
        if (local >= 0) {
            while (start < radius && corner_cov(start, local, radius) < 255) {
                ++start;
            }
        }
        gfx_blit(destination, x + start, y + row, source, start, row, width - 2 * start, 1);
        for (int col = 0; col < start; ++col) {
            unsigned cov = corner_cov(col, local, radius);
            if (!cov) {
                continue;
            }
            u32* src_pixel = source->pixels + row * source->width + col;
            blend_pixel(destination, x + col, y + row, *src_pixel, cov);
            src_pixel = source->pixels + row * source->width + (width - 1 - col);
            blend_pixel(destination, x + width - 1 - col, y + row, *src_pixel, cov);
        }
    }
}

void gfx_blit_flip_fade(
    gfx_surface* destination, int x, int y, const gfx_surface* source, int height, unsigned strength) {
    if (!destination || !source || height <= 0) {
        return;
    }
    if (height > source->height) {
        height = source->height;
    }
    for (int row = 0; row < height; ++row) {
        const u32* source_row = source->pixels + (source->height - 1 - row) * source->width;
        unsigned alpha = (unsigned)(strength * (height - row) / (height + 1));
        for (int col = 0; col < source->width; ++col) {
            if (alpha) {
                blend_pixel(destination, x + col, y + row, source_row[col], alpha);
            }
        }
    }
}

void gfx_blit_rgba(
    gfx_surface* destination,
    int x,
    int y,
    const gfx_surface* source,
    int sx,
    int sy,
    int width,
    int height) {
    if (!destination || !source || width <= 0 || height <= 0) {
        return;
    }
    if (x < 0) {
        sx -= x;
        width += x;
        x = 0;
    }
    if (y < 0) {
        sy -= y;
        height += y;
        y = 0;
    }
    if (sx < 0) {
        x -= sx;
        width += sx;
        sx = 0;
    }
    if (sy < 0) {
        y -= sy;
        height += sy;
        sy = 0;
    }
    if (sx >= source->width || sy >= source->height || x >= destination->width || y >= destination->height) {
        return;
    }
    int limit = source->width - sx;
    if (width > limit) {
        width = limit;
    }
    limit = destination->width - x;
    if (width > limit) {
        width = limit;
    }
    limit = source->height - sy;
    if (height > limit) {
        height = limit;
    }
    limit = destination->height - y;
    if (height > limit) {
        height = limit;
    }
    for (int row = 0; row < height; ++row) {
        u32* dst = destination->pixels + (y + row) * destination->width + x;
        const u32* src = source->pixels + (sy + row) * source->width + sx;
        for (int col = 0; col < width; ++col) {
            u32 pixel = src[col];
            u32 alpha = pixel >> 24;
            if (!alpha) {
                continue;
            }
            if (alpha == 255) {
                dst[col] = pixel & 0x00ffffffu;
                continue;
            }
            u32 back = dst[col];
            unsigned inv = 255 - alpha;
            unsigned r = ((pixel >> 16 & 255) * alpha + (back >> 16 & 255) * inv + 127) / 255;
            unsigned g = ((pixel >> 8 & 255) * alpha + (back >> 8 & 255) * inv + 127) / 255;
            unsigned b = ((pixel & 255) * alpha + (back & 255) * inv + 127) / 255;
            dst[col] = (r << 16) | (g << 8) | b;
        }
    }
}

/* Blit a source rectangle into the destination with a fixed-point scale
 * factor of num/den (quarters: factor 1.0 is num=4, den=4). Values below one
 * allow the window open/close animations to shrink and grow. */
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
    int den) {
    if (!destination || !source || den < 1 || num < 1) {
        return;
    }
    int dw = (width * num) / den;
    int dh = (height * num) / den;
    if (dw < 1) {
        dw = 1;
    }
    if (dh < 1) {
        dh = 1;
    }
    int dx = x > 0 ? x : 0;
    int dy = y > 0 ? y : 0;
    if (dx + dw > destination->width) {
        dw = destination->width - dx;
    }
    if (dy + dh > destination->height) {
        dh = destination->height - dy;
    }
    if (dw <= 0 || dh <= 0) {
        return;
    }
    int max_s = source->width - sx;
    if (width > max_s) {
        width = max_s;
    }
    int max_t = source->height - sy;
    if (height > max_t) {
        height = max_t;
    }
    if (width <= 0 || height <= 0) {
        return;
    }
    int real_dw = (width * num) / den;
    if (real_dw < 1) {
        real_dw = 1;
    }
    int real_dh = (height * num) / den;
    if (real_dh < 1) {
        real_dh = 1;
    }
    int srow_index = 0, srow_acc = 0;
    for (int e = 0; e < real_dh; ++e) {
        int srow = sy + srow_index;
        srow_acc += den;
        while (srow_acc >= num) {
            ++srow_index;
            srow_acc -= num;
        }
        if (srow < 0) {
            srow = 0;
        }
        if (srow > source->height - 1) {
            break;
        }
        u32* drow = destination->pixels + (dy + e) * destination->width + dx;
        int dmax = real_dw < destination->width - dx ? real_dw : destination->width - dx;
        int sc_index = 0, sc_acc = 0;
        for (int d = 0; d < dmax; ++d) {
            int sc = sx + sc_index;
            sc_acc += den;
            while (sc_acc >= num) {
                ++sc_index;
                sc_acc -= num;
            }
            if (sc < 0) {
                sc = 0;
            }
            if (sc > source->width - 1) {
                break;
            }
            drow[d] = source->pixels[srow * source->width + sc];
        }
    }
}

static const u8* glyph_bits(char character) {
    unsigned char c = (unsigned char)character;
    /* CP866 box drawing used by TUI borders. */
    static const u8 hline[7] = { 0, 0, 31, 0, 31, 0, 0 };
    static const u8 vline[7] = { 4, 4, 4, 4, 4, 4, 4 };
    static const u8 dvline[7] = { 5, 5, 5, 5, 5, 5, 5 };
    static const u8 tl[7] = { 0, 0, 31, 4, 4, 4, 4 };
    static const u8 tr[7] = { 0, 0, 31, 16, 16, 16, 16 };
    static const u8 bl[7] = { 4, 4, 4, 4, 31, 0, 0 };
    static const u8 br[7] = { 16, 16, 16, 16, 31, 0, 0 };
    static const u8 shade1[7] = { 10, 0, 10, 0, 10, 0, 10 };
    static const u8 shade2[7] = { 21, 0, 21, 0, 21, 0, 21 };
    if (c == 0xc4 || c == 0xcd) {
        return hline;
    }
    if (c == 0xb3) {
        return vline;
    }
    if (c == 0xba) {
        return dvline;
    }
    if (c == 0xda) {
        return tl;
    }
    if (c == 0xbf) {
        return tr;
    }
    if (c == 0xc0) {
        return bl;
    }
    if (c == 0xd9) {
        return br;
    }
    if (c == 0xb0) {
        return shade1;
    }
    if (c == 0xb1) {
        return shade2;
    }
    if (c >= 32 && c < 128) {
        return latin_font[c - 32];
    }
    /* CP866 Russian letters produced by text_key() when the keyboard layout
     * is Russian. The kernel font has the same bitmap table. */
    if (c >= 0x80 && c <= 0xaf) {
        return cyrillic_font[(c - 0x80) % 32];
    }
    if (c >= 0xe0 && c <= 0xef) {
        return cyrillic_font[c - 0xe0 + 16];
    }
    if (c == 0xf0 || c == 0xf1) {
        return cyrillic_font[32];
    }
    return latin_font['?' - 32];
}

static int gfx_font_bold_enabled = 0;

void gfx_font_set_bold(int enabled) {
    gfx_font_bold_enabled = enabled ? 1 : 0;
}

int gfx_font_bold(void) {
    return gfx_font_bold_enabled;
}

/* Bold synthesis: every stroke is widened by one pixel to the right so the
 * same 5x7 bitmap yields a heavier face without new raster data. */
static const u8* glyph_bits_bold(char character) {
    unsigned char c = (unsigned char)character;
    if (c == 0xc4 || c == 0xcd || c == 0xb3 || c == 0xba || c == 0xda || c == 0xbf || c == 0xc0 || c == 0xd9
        || c == 0xb0 || c == 0xb1) {
        return glyph_bits(c);
    }
    const u8* bitmap = glyph_bits(c);
    static u8 bold_rows[7];
    for (int row = 0; row < 7; ++row) {
        bold_rows[row] = bitmap[row] | (bitmap[row] >> 1);
    }
    return bold_rows;
}

static const u8* glyph_bits_ref(char character) {
    return gfx_font_bold_enabled ? glyph_bits_bold(character) : glyph_bits(character);
}

static void gfx_put2(gfx_surface* surface, int x, int y, u32 color) {
    if (x < 0 || y < 0 || x + 1 >= surface->width || y + 1 >= surface->height) {
        return;
    }
    u32* row = surface->pixels + y * surface->width + x;
    row[0] = color;
    row[1] = color;
    row += surface->width;
    row[0] = color;
    row[1] = color;
}

/* Smoothed face: the same 5x7 alphabet upsampled 2x with bilinear coverage,
 * so diagonals and curves get a grey fringe instead of hard stair-steps.
 * This is how the classic bitmap UI fonts were scaled in the 2000s; it keeps
 * the monospace grid (12 px cells) while reading far less "pixelated". */
static int font_smooth;

void gfx_font_set_smooth(int enabled) {
    font_smooth = enabled ? 1 : 0;
}

int gfx_font_smooth(void) {
    return font_smooth;
}

static unsigned glyph_sample(const u8* bits, int col, int row) {
    if (col < 0 || col > 4 || row < 0 || row > 6) {
        return 0;
    }
    return (bits[row] >> (4 - col)) & 1u;
}

/* Box-filter coverage for one 2x destination pixel: the glyph is sampled on
 * a 4x4 grid inside the destination pixel's source-space footprint. Solid
 * stems therefore stay 100 % opaque; only pixels straddling a source edge get
 * a partial fringe. This keeps stroke weight while removing stair-steps. */
static unsigned glyph_coverage(const u8* bits, int dx, int dy) {
    int inside = 0;
    for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) {
            int col = (4 * dx + 2 * sx + 1) / 8;
            int row = (4 * dy + 2 * sy + 1) / 8;
            inside += (int)glyph_sample(bits, col, row);
        }
    }
    return (unsigned)(inside * 255 / 16);
}

/* Coverage depends only on the glyph, never on position or colour. Computing
 * it once per character turns text rendering into a 140-byte table copy: the
 * difference is large when a whole window repaints under TCG. */
static unsigned char glyph_alpha_cache[256][140];
static unsigned char glyph_alpha_ready[256];
/* Per-row bit masks: which pixels are covered at all, and which are fully
 * covered. Fully covered pixels become a plain store instead of a blend. */
static unsigned short glyph_solid_mask[256][14];
static unsigned short glyph_any_mask[256][14];

static const unsigned char* glyph_alpha_table(unsigned char character) {
    if (!glyph_alpha_ready[character]) {
        const u8* bits = glyph_bits_ref((char)character);
        for (int dy = 0; dy < 14; ++dy) {
            unsigned short any = 0, solid = 0;
            for (int dx = 0; dx < 10; ++dx) {
                unsigned coverage = glyph_coverage(bits, dx, dy);
                glyph_alpha_cache[character][dy * 10 + dx] = (unsigned char)coverage;
                if (coverage) {
                    any |= (unsigned short)(1u << dx);
                }
                if (coverage >= 248) {
                    solid |= (unsigned short)(1u << dx);
                }
            }
            glyph_any_mask[character][dy] = any;
            glyph_solid_mask[character][dy] = solid;
        }
        glyph_alpha_ready[character] = 1;
    }
    return glyph_alpha_cache[character];
}

static void gfx_glyph_smooth(gfx_surface* surface, int x, int y, unsigned char character, u32 foreground) {
    const unsigned char* table = glyph_alpha_table(character);
    const unsigned short* any = glyph_any_mask[character];
    const unsigned short* solid = glyph_solid_mask[character];
    unsigned fr = (foreground >> 16) & 255, fg = (foreground >> 8) & 255, fb = foreground & 255;
    /* Clip the glyph once. The old inner loop re-checked both axes for every
     * pixel, which dominates text-heavy repaints. */
    int dx0 = x < 0 ? -x : 0;
    int dx1 = 10;
    if (x + dx1 > surface->width) {
        dx1 = surface->width - x;
    }
    int dy0 = y < 0 ? -y : 0;
    int dy1 = 14;
    if (y + dy1 > surface->height) {
        dy1 = surface->height - y;
    }
    if (dx0 >= dx1 || dy0 >= dy1) {
        return;
    }
    unsigned short span = (unsigned short)(((1u << dx1) - 1u) & ~((1u << dx0) - 1u));
    for (int dy = dy0; dy < dy1; ++dy) {
        unsigned short mask = (unsigned short)(any[dy] & span);
        if (!mask) {
            continue;
        }
        unsigned short solid_mask = solid[dy];
        u32* row = surface->pixels + (y + dy) * surface->width;
        const unsigned char* alpha_row = table + dy * 10;
        for (int dx = dx0; dx < dx1; ++dx) {
            if (!(mask & (1u << dx))) {
                continue;
            }
            int px = x + dx;
            if (solid_mask & (1u << dx)) {
                row[px] = foreground;
                continue;
            }
            unsigned a = alpha_row[dx];
            unsigned inv = 255 - a;
            u32 destination = row[px];
            unsigned dr = (destination >> 16) & 255, dg = (destination >> 8) & 255, db = destination & 255;
            row[px] = GFX_RGB(
                mul255(fr, a) + mul255(dr, inv),
                mul255(fg, a) + mul255(dg, inv),
                mul255(fb, a) + mul255(db, inv));
        }
    }
}

void gfx_text(gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 background) {
    if (!surface || !text) {
        return;
    }
    (void)console_font_row(0, 0);
    int smooth = font_smooth && !gfx_font_bold();
    for (const char* p = text; *p; ++p) {
        const u8* bits = glyph_bits_ref(*p);
        if (background) {
            gfx_fill(surface, x, y, 11, 15, background);
        }
        if (smooth) {
            gfx_glyph_smooth(surface, x, y, (unsigned char)*p, foreground);
        } else {
            for (int row = 0; row < 7; ++row) {
                u8 bits_row = bits[row];
                /* font.h stores bit 0 at the RIGHT: reverse the bit order. */
                for (int col = 0; col < 5; ++col) {
                    if (bits_row & (1u << (4 - col))) {
                        gfx_put2(surface, x + col * 2, y + row * 2, foreground);
                    }
                }
            }
        }
        x += 12;
        if (x >= surface->width) {
            break;
        }
    }
}

void gfx_text_small(gfx_surface* surface, int x, int y, const char* text, u32 foreground, u32 background) {
    if (!surface || !text) {
        return;
    }
    for (const char* p = text; *p; ++p) {
        const u8* bits = glyph_bits_ref(*p);
        if (x >= surface->width) {
            break;
        }
        if (background) {
            gfx_fill(surface, x, y, 6, 8, background);
        }
        for (int row = 0; row < 7; ++row) {
            u8 bits_row = bits[row];
            int py = y + row;
            if (py < 0 || py >= surface->height) {
                continue;
            }
            u32* line = surface->pixels + py * surface->width;
            for (int col = 0; col < 5; ++col) {
                if (bits_row & (1u << (4 - col))) {
                    int px = x + col;
                    if (px >= 0 && px < surface->width) {
                        line[px] = foreground;
                    }
                }
            }
        }
        x += 6;
    }
}

int gfx_text_small_width(const char* text) {
    int width = 0;
    while (text && text[width]) {
        ++width;
    }
    return width * 6;
}

void gfx_text_wrapped(
    gfx_surface* surface,
    int x,
    int y,
    int width,
    int line_height,
    const char* text,
    u32 foreground,
    u32 background) {
    if (!surface || !text) {
        return;
    }
    int limit = width / 12;
    if (limit < 1) {
        return;
    }
    int row = 0;
    while (*text && row * line_height < surface->height - y) {
        int n = 0;
        while (text[n] && text[n] != '\n' && n < limit) {
            ++n;
        }
        char line[128];
        int i = 0;
        for (; i < n && i + 1 < (int)sizeof(line); ++i) {
            line[i] = text[i];
        }
        line[i] = 0;
        gfx_text(surface, x, y + row * line_height, line, foreground, background);
        if (text[n] == '\n') {
            ++n;
        }
        text += n;
        ++row;
    }
}

void gfx_cell(gfx_surface* surface, int x, int y, unsigned char character, unsigned char attribute) {
    if (!surface) {
        return;
    }
    static const u32 palette[16] = { GFX_RGB(0, 0, 0),      GFX_RGB(0, 0, 170),     GFX_RGB(0, 170, 0),
                                     GFX_RGB(0, 170, 170),  GFX_RGB(170, 0, 0),     GFX_RGB(170, 0, 170),
                                     GFX_RGB(170, 85, 0),   GFX_RGB(170, 170, 170), GFX_RGB(85, 85, 85),
                                     GFX_RGB(85, 85, 255),  GFX_RGB(85, 255, 85),   GFX_RGB(85, 255, 255),
                                     GFX_RGB(255, 85, 85),  GFX_RGB(255, 85, 255),  GFX_RGB(255, 255, 85),
                                     GFX_RGB(255, 255, 255) };
    u32 foreground = palette[attribute & 15];
    u32 background = palette[(attribute >> 4) & 15];
    gfx_fill(surface, x, y, 12, 15, background);
    const u8* bits = glyph_bits_ref((char)character);
    for (int row = 0; row < 7; ++row) {
        u8 bits_row = bits[row];
        for (int col = 0; col < 5; ++col) {
            if (bits_row & (1u << (4 - col))) {
                gfx_put2(surface, x + col * 2, y + row * 2, foreground);
            }
        }
    }
}

int gfx_text_width(const char* text) {
    int n = 0;
    while (text && text[n]) {
        ++n;
    }
    return n * 12;
}

void gfx_bevel(gfx_surface* surface, int x, int y, int width, int height, int raised) {
    u32 light = raised ? gui_theme.light : GFX_SHADOW;
    u32 dark = raised ? GFX_SHADOW : gui_theme.light;
    gfx_hline(surface, x, y, width, light);
    gfx_vline(surface, x, y, height, light);
    gfx_hline(surface, x, y + height - 1, width, dark);
    gfx_vline(surface, x + width - 1, y, height, dark);
    if (gui_theme.flat) {
        return;
    }
    /* Inner bevel gives Win2000/Humanity controls their volume. */
    gfx_hline(surface, x + 1, y + 1, width - 2, GFX_FACE);
    gfx_vline(surface, x + 1, y + 1, height - 2, GFX_FACE);
    gfx_hline(surface, x + 1, y + height - 2, width - 2, GFX_FACE);
    gfx_vline(surface, x + width - 2, y + 1, height - 2, GFX_FACE);
}

void gfx_gradient_v(gfx_surface* surface, int x, int y, int width, int height, u32 top, u32 bottom) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    for (int row = 0; row < height; ++row) {
        int t = height > 1 ? row * 255 / (height - 1) : 0;
        u32 color = GFX_RGB(
            ((top >> 16 & 255) * (255 - t) + (bottom >> 16 & 255) * t) / 255,
            ((top >> 8 & 255) * (255 - t) + (bottom >> 8 & 255) * t) / 255,
            ((top & 255) * (255 - t) + (bottom & 255) * t) / 255);
        gfx_hline(surface, x, y + row, width, color);
    }
}

void gfx_groupbox(gfx_surface* surface, int x, int y, int width, int height, const char* label) {
    if (!surface) {
        return;
    }
    if (gui_theme.aqua) {
        /* Aqua drawer panel: white card with a hairline and a soft inset. */
        gfx_round_rect(surface, x, y, width, height, 6, gui_theme.face);
        gfx_round_frame(surface, x, y, width, height, 6, GFX_RGB(202, 204, 208));
        gfx_round_rect(surface, x + 1, y + 1, width - 2, height - 2, 5, GFX_RGB(250, 250, 250));
        gfx_hline(surface, x + 6, y, width - 12, gui_theme.face);
        if (label && *label) {
            int label_width = gfx_text_width(label) + 10;
            if (label_width > width - 12) {
                label_width = width - 12;
            }
            gfx_fill(surface, x + 8, y - 6, label_width, 13, gui_theme.face);
            gfx_text(surface, x + 13, y - 8, label, GFX_RGB(92, 96, 102), 0);
        }
        return;
    }
    gfx_fill(surface, x, y, width, height, GFX_FACE);
    gfx_bevel(surface, x, y, width, height, 0);
    if (!label || !*label) {
        return;
    }
    int label_width = gfx_text_width(label) + 12;
    if (label_width > width - 8) {
        label_width = width - 8;
    }
    gfx_fill(surface, x + 6, y, label_width, 16, GFX_FACE);
    gfx_text(surface, x + 12, y + 1, label, gui_theme.title, GFX_FACE);
}

void gfx_slider(
    gfx_surface* surface, int x, int y, int width, int height, int value, int maximum, int active) {
    if (width < 20 || height < 8) {
        return;
    }
    if (gui_theme.aqua) {
        int track_y = y + height / 2 - 2;
        gfx_round_rect(surface, x, track_y, width, 5, 2, GFX_RGB(198, 200, 204));
        gfx_round_frame(surface, x, track_y, width, 5, 2, GFX_RGB(168, 170, 174));
        int fill = maximum ? value * (width - 10) / maximum : 0;
        if (fill < 0) {
            fill = 0;
        }
        if (fill > width - 10) {
            fill = width - 10;
        }
        if (fill > 2) {
            gfx_round_gradient(
                surface, x + 1, track_y + 1, fill + 3, 3, 1, GFX_RGB(150, 190, 240), GFX_RGB(64, 128, 214));
        }
        int knob_x = x + 1 + fill;
        gfx_soft_shadow(surface, knob_x - 1, y + 1, 13, height - 2, 6, 2);
        gfx_capsule(
            surface,
            knob_x - 1,
            y,
            13,
            height,
            active ? GFX_RGB(124, 170, 232) : GFX_RGB(255, 255, 255),
            active ? GFX_RGB(58, 118, 206) : GFX_RGB(214, 216, 220),
            GFX_RGB(150, 154, 160));
        gfx_hline(surface, knob_x + 4, y + 2, 3, GFX_WHITE);
        return;
    }
    gfx_fill(surface, x, y + height / 2 - 3, width, 6, GFX_SHADOW);
    gfx_bevel(surface, x, y + height / 2 - 3, width, 6, 0);
    int fill = maximum ? value * (width - 8) / maximum : 0;
    if (fill > width - 8) {
        fill = width - 8;
    }
    gfx_fill(surface, x + 2, y + height / 2 - 1, fill, 2, gui_theme.accent);
    int knob_x = x + 2 + fill - 4;
    if (knob_x < x) {
        knob_x = x;
    }
    gfx_fill(surface, knob_x, y, 10, height, GFX_FACE);
    gfx_bevel(surface, knob_x, y, 10, height, active ? 0 : 1);
}

void gfx_tab(gfx_surface* surface, int x, int y, int width, int height, const char* label, int active) {
    if (!surface) {
        return;
    }
    if (gui_theme.aqua) {
        /* Segmented control: one pill per segment, the selected one lit. */
        gfx_round_rect(surface, x, y, width, height, 4, GFX_RGB(208, 210, 214));
        gfx_round_frame(surface, x, y, width, height, 4, GFX_RGB(170, 172, 177));
        if (active) {
            gfx_round_gradient(
                surface,
                x + 1,
                y + 1,
                width - 2,
                height - 2,
                3,
                GFX_RGB(96, 150, 220),
                GFX_RGB(46, 104, 186));
            gfx_hline(surface, x + 4, y + 1, width - 8, GFX_RGB(150, 190, 236));
        }
        int text_width = gfx_text_width(label);
        int tx = x + (width - text_width) / 2;
        if (tx < x + 2) {
            tx = x + 2;
        }
        gfx_text_clipped(
            surface,
            tx,
            y + (height - 14) / 2,
            width - 4,
            label,
            active ? GFX_WHITE : GFX_RGB(58, 60, 64),
            0);
        return;
    }
    gfx_fill(surface, x, y, width, height, GFX_FACE);
    gfx_bevel(surface, x, y, width, height, active ? 0 : 1);
    int text_width = gfx_text_width(label);
    gfx_text(
        surface,
        x + (width - text_width) / 2,
        y + (height - 14) / 2,
        label,
        active ? gui_theme.title : gui_theme.shadow,
        GFX_FACE);
}

void gfx_progress(
    gfx_surface* surface, int x, int y, int width, int height, int value, int maximum, u32 color) {
    if (!surface || width < 4 || height < 4) {
        return;
    }
    if (gui_theme.aqua) {
        gfx_round_rect(surface, x, y, width, height, height / 2, GFX_RGB(214, 216, 220));
        gfx_round_frame(surface, x, y, width, height, height / 2, GFX_RGB(178, 180, 186));
        int filled = maximum ? value * (width - 2) / maximum : 0;
        if (filled < 0) {
            filled = 0;
        }
        if (filled > width - 2) {
            filled = width - 2;
        }
        if (filled > 1) {
            u32 top = blend_rgb(color, GFX_WHITE, 90);
            u32 bottom = blend_rgb(color, GFX_BLACK, 40);
            gfx_round_gradient(surface, x + 1, y + 1, filled, height - 2, (height - 2) / 2, top, bottom);
            gfx_hline(surface, x + 2, y + 1, filled > 4 ? filled - 3 : 1, blend_rgb(top, GFX_WHITE, 140));
        }
        return;
    }
    gfx_fill(surface, x, y, width, height, GFX_WHITE);
    gfx_bevel(surface, x, y, width, height, 0);
    int filled = maximum ? value * (width - 4) / maximum : 0;
    if (filled > width - 4) {
        filled = width - 4;
    }
    gfx_fill(surface, x + 2, y + 2, filled, height - 4, color);
}

void gfx_button(gfx_surface* surface, int x, int y, int width, int height, const char* label, int pressed) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    if (gui_theme.aqua) {
        /* `pressed` marks the default/selected control, which Aqua paints in
         * the active blue; the rest use pearl white gumdrops. */
        u32 top, bottom, border, ink;
        if (pressed) {
            top = blend_rgb(gui_theme.accent, GFX_WHITE, 120);
            bottom = blend_rgb(gui_theme.accent, GFX_BLACK, 30);
            border = blend_rgb(gui_theme.accent, GFX_BLACK, 70);
            ink = GFX_WHITE;
        } else {
            top = GFX_RGB(255, 255, 255);
            bottom = GFX_RGB(226, 228, 232);
            border = GFX_RGB(168, 170, 176);
            ink = GFX_RGB(38, 40, 44);
        }
        gfx_capsule(surface, x, y, width, height, top, bottom, border);
        int text_width = gfx_text_width(label);
        int tx = x + (width - text_width) / 2;
        if (tx < x + 3) {
            tx = x + 3;
        }
        int ty = y + (height - 15) / 2 + 1;
        if (pressed) {
            gfx_text_clipped(surface, tx, ty, width - 6, label, ink, 0);
        } else {
            gfx_text_clipped(surface, tx, ty, width - 6, label, GFX_RGB(120, 124, 130), 0);
            gfx_text(surface, tx, ty - 1, label, ink, 0);
        }
        return;
    }
    gfx_fill(surface, x, y, width, height, GFX_FACE);
    gfx_bevel(surface, x, y, width, height, !pressed);
    int text_width = gfx_text_width(label);
    int tx = x + (width - text_width) / 2;
    if (tx < x + 2) {
        tx = x + 2;
    }
    gfx_text_clipped(surface, tx, y + (height - 14) / 2, width - 4, label, gui_theme.text, GFX_FACE);
}

void gfx_titlebar(gfx_surface* surface, int x, int y, int width, const char* title, int active) {
    gfx_fill(surface, x, y, width, 20, active ? GFX_DARK : GFX_SHADOW);
    gfx_text(surface, x + 4, y + 3, title, GFX_WHITE, 0);
    gfx_button(surface, x + width - 56, y + 3, 14, 14, "_", 0);
    gfx_button(surface, x + width - 38, y + 3, 14, 14, "#", 0);
    gfx_button(surface, x + width - 20, y + 3, 14, 14, "x", 0);
}

/* Pinstripe chrome: alternating 1px light/dark lines, the Aqua signature. */
static void aqua_pinstripes(gfx_surface* surface, int x, int y, int width, int height, u32 a, u32 b) {
    for (int row = 0; row < height; ++row) {
        gfx_hline(surface, x, y + row, width, (row & 1) ? a : b);
    }
}

static void aqua_traffic_light(
    gfx_surface* surface, int x, int y, int radius, u32 color, char symbol, int active) {
    gfx_round_rect(surface, x, y, radius * 2, radius * 2, radius, blend_rgb(color, GFX_BLACK, 90));
    gfx_round_gradient(
        surface,
        x + 1,
        y + 1,
        radius * 2 - 2,
        radius * 2 - 2,
        radius - 1,
        blend_rgb(color, GFX_WHITE, 120),
        color);
    gfx_hline(surface, x + radius / 2, y + 1, radius, blend_rgb(color, GFX_WHITE, 170));
    if (active && symbol) {
        /* Vector marks stay inside the 12 px circle. A text glyph is a 12x15
         * cell and always overflowed the light and the window frame. */
        u32 ink = blend_rgb(color, GFX_BLACK, 170);
        int cx = x + radius, cy = y + radius;
        if (symbol == 'x') {
            gfx_line(surface, cx - 2, cy - 2, cx + 1, cy + 1, 1, ink);
            gfx_line(surface, cx + 1, cy - 2, cx - 2, cy + 1, 1, ink);
        } else if (symbol == '-') {
            gfx_hline(surface, cx - 2, cy, 4, ink);
        } else {
            gfx_hline(surface, cx - 2, cy, 5, ink);
            gfx_vline(surface, cx, cy - 2, 5, ink);
        }
    }
}

/* Snow Leopard traffic light: a glass bead with a dark rim, a top specular
 * spot and a bottom shade. The glyph is drawn inside the 12 px face. */
static void snow_traffic_light(
    gfx_surface* surface, int x, int y, int radius, u32 color, char symbol, int active) {
    int cx = x + radius;
    int cy = y + radius;
    if (!active) {
        color = GFX_RGB(206, 207, 210);
    }
    gfx_disc(surface, cx, cy, radius, blend_rgb(color, GFX_BLACK, 130));
    gfx_disc(surface, cx, cy, radius - 1, color);
    gfx_disc(surface, cx, cy + 1, radius - 2, blend_rgb(color, GFX_BLACK, 34));
    if (radius >= 3) {
        gfx_disc(surface, cx - 1, cy - 2, radius - 3, blend_rgb(color, GFX_WHITE, 96));
        gfx_disc(surface, cx - 2, cy - 3, 1, GFX_WHITE);
    }
    if (!active || !symbol) {
        return;
    }
    u32 ink = blend_rgb(color, GFX_BLACK, 165);
    if (symbol == 'x') {
        gfx_line(surface, cx - 2, cy - 2, cx + 1, cy + 1, 1, ink);
        gfx_line(surface, cx + 1, cy - 2, cx - 2, cy + 1, 1, ink);
    } else if (symbol == '-') {
        gfx_hline(surface, cx - 3, cy, 6, ink);
    } else {
        /* Zoom: two outward corner marks, the 10.6 "expand" glyph. */
        gfx_hline(surface, cx - 3, cy - 3, 3, ink);
        gfx_vline(surface, cx - 3, cy - 3, 3, ink);
        gfx_hline(surface, cx + 1, cy + 3, 3, ink);
        gfx_vline(surface, cx + 3, cy + 1, 3, ink);
    }
}

static void snow_arrow(gfx_surface* surface, int cx, int cy, int up, u32 color) {
    for (int i = 0; i < 4; ++i) {
        int span = 7 - i * 2;
        gfx_hline(surface, cx - span / 2, up ? cy - 3 + i : cy + 3 - i, span, color);
    }
}

/* ---- Fluent (Windows 11) material -------------------------------------
 * Mica is a tinted, faintly noisy backdrop with a soft gradient, not a blur.
 * Rasterising it per pixel would cost more than the window contents, so the
 * material is a banded gradient (four pixels per fill) plus a 16x16 noise
 * tile generated once. Integer only, no float, independent of frame rate. */
#define FLUENT_TILE 16
static u32 fluent_tile[FLUENT_TILE * FLUENT_TILE];
static int fluent_tile_ready;

static void fluent_noise_init(void) {
    if (fluent_tile_ready) {
        return;
    }
    u32 x = 0x9e3779b9u;
    for (int i = 0; i < FLUENT_TILE * FLUENT_TILE; ++i) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        fluent_tile[i] = (x >> 27) & 0xf;
    }
    fluent_tile_ready = 1;
}

void gfx_mica(
    gfx_surface* surface, int x, int y, int width, int height, u32 top, u32 bottom, unsigned noise) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    fluent_noise_init();
    int step = height > 120 ? 4 : 2;
    for (int row = 0; row < height; row += step) {
        int span = step;
        if (row + span > height) {
            span = height - row;
        }
        unsigned t = (unsigned)(row * 255 / (height > 1 ? height - 1 : 1));
        u32 color = t < 128 ? gfx_blend(top, bottom, t * 2) : gfx_blend(top, bottom, 255 - (t - 128) * 2);
        gfx_fill(surface, x, y + row, width, span, color);
    }
    if (noise) {
        /* The noise pass writes pixels directly, so it must be clipped against
         * the surface exactly like gfx_fill(): a window drawn partly off the
         * screen (or a dock strip shorter than the requested height) used to
         * walk past the pixel buffer and fault on address 4. */
        int left = x < 0 ? 0 : x;
        int top = y < 0 ? 0 : y;
        int right = x + width > surface->width ? surface->width : x + width;
        int bottom = y + height > surface->height ? surface->height : y + height;
        if (right <= left || bottom <= top) {
            return;
        }
        for (int row = top; row < bottom; ++row) {
            u32* line = surface->pixels + (u32)row * (u32)surface->width + (u32)left;
            const u32* tile = fluent_tile + ((row - y) & (FLUENT_TILE - 1)) * FLUENT_TILE;
            for (int col = left; col < right; ++col) {
                unsigned amount = tile[(col - x) & (FLUENT_TILE - 1)] * noise / 15;
                if (amount) {
                    line[col - left] = gfx_blend(
                        line[col - left],
                        amount * 2 > noise ? GFX_RGB(255, 255, 255) : GFX_RGB(0, 0, 0),
                        amount);
                }
            }
        }
    }
}

void gfx_fluent_pill(gfx_surface* surface, int x, int y, int width, int height, u32 fill, u32 border) {
    if (!surface || width <= 0 || height <= 0) {
        return;
    }
    int radius = height / 2;
    gfx_round_rect(surface, x, y, width, height, radius, fill);
    gfx_round_frame(surface, x, y, width, height, radius, border);
    if (height >= 8) {
        gfx_hline(surface, x + radius / 2 + 1, y + 1, width - radius - 1, gfx_blend(fill, GFX_WHITE, 96));
    }
}

/* Windows 11 caption buttons: three flat glyphs flush with the trailing
 * edge, separated by hairline slots, closing on the far right. */
static void fluent_window_controls(gfx_surface* surface, int x, int y, int width, int active) {
    int slot = 46;
    int bx = x + width - slot * 3;
    u32 ink = active ? GFX_RGB(30, 30, 30) : GFX_RGB(150, 152, 156);
    for (int i = 1; i < 3; ++i) {
        gfx_vline(surface, bx + i * slot - 1, y + 10, 12, GFX_RGB(222, 222, 224));
    }
    int cy = y + 16;
    int close_x = bx + slot * 3 - slot / 2;
    gfx_line(surface, close_x - 4, cy - 4, close_x + 4, cy + 4, 1, ink);
    gfx_line(surface, close_x + 4, cy - 4, close_x - 4, cy + 4, 1, ink);
    int max_x = bx + slot * 2 - slot / 2;
    gfx_round_frame(surface, max_x - 5, cy - 5, 10, 10, 2, ink);
    int min_x = bx + slot - slot / 2;
    gfx_hline(surface, min_x - 6, cy, 12, ink);
}

void gfx_titlebar_next(gfx_surface* surface, int x, int y, int width, const char* title, int active) {
    if (!surface || width < 80) {
        return;
    }
    int height = gui_theme.aqua ? 26 : 24;
    if (gui_theme.fluent) {
        /* Windows 11 title bar: Mica strip, hairline below, the app glyph and
         * title on the left, flat caption buttons on the right. */
        const int bar = 32;
        gfx_mica(
            surface,
            x,
            y,
            width,
            bar,
            active ? GFX_RGB(243, 243, 243) : GFX_RGB(249, 249, 249),
            active ? GFX_RGB(240, 240, 241) : GFX_RGB(246, 246, 247),
            6);
        gfx_hline(surface, x, y + bar - 1, width, GFX_RGB(229, 229, 229));
        gfx_round_rect(surface, x + 12, y + (bar - 16) / 2, 16, 16, 3, gui_theme.accent);
        gfx_text_clipped(surface, x + 17, y + (bar - 15) / 2, 12, "K", GFX_WHITE, 0);
        int text_left = x + 38;
        int text_width = width - 38 - 140;
        int glyphs = text_width / 12;
        if (glyphs < 1) {
            return;
        }
        char clipped[64];
        int length = 0;
        while (title[length] && length + 1 < (int)sizeof(clipped) && length < glyphs) {
            clipped[length] = title[length];
            ++length;
        }
        clipped[length] = 0;
        gfx_text(
            surface,
            text_left,
            y + (bar - 15) / 2,
            clipped,
            active ? GFX_RGB(30, 30, 30) : GFX_RGB(120, 122, 126),
            0);
        fluent_window_controls(surface, x, y, width, active);
        return;
    }
    if (gui_theme.snow) {
        /* Unified Snow Leopard chrome: one pearl gradient, a hairline of light
         * on the top edge, a single dark rule below, no pinstripes. */
        const int bar = 24;
        u32 top = active ? GFX_RGB(244, 244, 245) : GFX_RGB(238, 238, 240);
        u32 bottom = active ? GFX_RGB(206, 207, 210) : GFX_RGB(225, 226, 229);
        gfx_round_top_gradient(surface, x, y, width, bar, 5, top, bottom);
        gfx_hline(surface, x + 5, y, width - 10, GFX_RGB(253, 253, 253));
        gfx_hline(surface, x, y + bar - 1, width, GFX_RGB(137, 139, 144));
        int light_r = 6;
        int light_y = y + (bar - light_r * 2) / 2;
        /* Offsets match TITLE_CLOSE_X/MIN_X/ZOOM_X in kgui.c: the hit areas
         * are rectangles at 10/28/46 from the window edge. */
        snow_traffic_light(surface, x + 9, light_y, light_r, GFX_RGB(236, 90, 84), 'x', active);
        snow_traffic_light(surface, x + 27, light_y, light_r, GFX_RGB(240, 184, 78), '-', active);
        snow_traffic_light(surface, x + 45, light_y, light_r, GFX_RGB(118, 196, 110), '+', active);
        int text_left = x + 74;
        int text_width = width - 82;
        int glyphs = text_width / 12;
        if (glyphs < 1) {
            return;
        }
        char clipped[64];
        int length = 0;
        while (title[length] && length + 1 < (int)sizeof(clipped) && length < glyphs) {
            clipped[length] = title[length];
            ++length;
        }
        clipped[length] = 0;
        int tx = text_left + (text_width - gfx_text_width(clipped)) / 2;
        if (tx < text_left) {
            tx = text_left;
        }
        gfx_text(surface, tx, y + (bar - 15) / 2 + 1, clipped, GFX_RGB(255, 255, 255), 0);
        gfx_text(
            surface,
            tx,
            y + (bar - 15) / 2,
            clipped,
            active ? GFX_RGB(32, 32, 34) : GFX_RGB(124, 126, 130),
            0);
        return;
    }
    if (gui_theme.aqua) {
        /* Aqua title bar: mint-grey pinstripes, rounded top corners, traffic
         * lights at the leading edge, embossed centred title. */
        u32 top = active ? GFX_RGB(246, 246, 246) : GFX_RGB(238, 238, 238);
        u32 bottom = active ? GFX_RGB(214, 214, 214) : GFX_RGB(228, 228, 228);
        gfx_round_gradient(surface, x, y, width, height, 8, top, bottom);
        aqua_pinstripes(
            surface, x + 8, y + 2, width - 16, height - 4, GFX_RGB(244, 244, 244), GFX_RGB(231, 231, 232));
        gfx_round_frame(surface, x, y, width, height, 8, GFX_RGB(150, 154, 160));
        gfx_hline(surface, x + 8, y + height - 1, width - 16, GFX_RGB(160, 164, 170));
        /* Traffic lights: close, minimise, zoom. */
        int light_r = 6;
        aqua_traffic_light(
            surface, x + 10, y + (height - 2 * light_r) / 2, light_r, GFX_RGB(236, 90, 84), 'x', active);
        aqua_traffic_light(
            surface, x + 28, y + (height - 2 * light_r) / 2, light_r, GFX_RGB(240, 184, 78), '-', active);
        aqua_traffic_light(
            surface, x + 46, y + (height - 2 * light_r) / 2, light_r, GFX_RGB(94, 190, 100), '+', active);
        int text_left = x + 68;
        int text_width = width - 76;
        int glyphs = text_width / 12;
        if (glyphs < 1) {
            return;
        }
        char clipped[64];
        int length = 0;
        while (title[length] && length + 1 < (int)sizeof(clipped) && length < glyphs) {
            clipped[length] = title[length];
            ++length;
        }
        clipped[length] = 0;
        int tx = text_left + (text_width - gfx_text_width(clipped)) / 2;
        if (tx < text_left) {
            tx = text_left;
        }
        /* Embossed label: one light pixel underneath gives the pressed-in
         * Aqua look without thinning the stroke. */
        gfx_text(surface, tx, y + (height - 15) / 2 + 1, clipped, GFX_RGB(255, 255, 255), 0);
        gfx_text(
            surface,
            tx,
            y + (height - 15) / 2,
            clipped,
            active ? GFX_RGB(16, 16, 18) : GFX_RGB(132, 134, 138),
            0);
        return;
    }
    /* Raised strip with a recessed centre plate — the NeXTSTEP look. A
     * six-level integer gradient gives the metal depth without an FPU. */
    gfx_gradient_v(
        surface,
        x,
        y,
        width,
        24,
        active ? GFX_RGB(226, 226, 226) : GFX_RGB(206, 206, 206),
        active ? GFX_RGB(188, 188, 188) : GFX_RGB(176, 176, 176));
    gfx_bevel(surface, x, y, width, 24, 1);
    gfx_fill(surface, x + 60, y + 3, width - 68, 18, active ? GFX_WHITE : GFX_FACE);
    gfx_bevel(surface, x + 60, y + 3, width - 68, 18, 0);
    /* Clip the title to the sunken plate: long names never spill over the
     * traffic lights or the window border. */
    int plate_width = width - 72;
    int glyphs = plate_width / 12 - 1;
    char clipped[64];
    int length = 0;
    while (title[length] && length + 1 < (int)sizeof(clipped) && length < glyphs) {
        clipped[length] = title[length];
        ++length;
    }
    clipped[length] = 0;
    int title_width = gfx_text_width(clipped);
    int tx = x + 64 + (plate_width - title_width) / 2;
    if (tx < x + 64) {
        tx = x + 64;
    }
    gfx_text(surface, tx, y + 6, clipped, active ? GFX_WHITE : GFX_SHADOW, 0);
    /* NeXTSTEP controls: three quiet beveled squares, no bright dots. */
    static const char marks[3] = { 'x', '-', '+' };
    for (int i = 0; i < 3; ++i) {
        int bx = x + 8 + i * 18;
        gfx_fill(surface, bx, y + 5, 14, 14, GFX_FACE);
        gfx_bevel(surface, bx, y + 5, 14, 14, 1);
        char mark[2] = { marks[i], 0 };
        gfx_text_clipped(surface, bx + 1, y + 7, 12, mark, GFX_DARK, GFX_FACE);
    }
}

void gfx_scrollbar(gfx_surface* surface, int x, int y, int height, int position, int total) {
    if (!surface || height < 16) {
        return;
    }
    if (gui_theme.fluent) {
        /* Windows 11 scroll bar: a thin recessed track and a rounded grey
         * thumb that only stands out against the material. */
        const int width = 12;
        gfx_round_rect(surface, x + 1, y, width - 2, height, (width - 2) / 2, GFX_RGB(250, 250, 251));
        int thumb = height / 4;
        if (thumb < 28) {
            thumb = 28;
        }
        if (thumb > height - 8) {
            thumb = height - 8;
        }
        int maximum = total > 1 ? height - thumb - 6 : 0;
        int offset = maximum && total > 1 ? position * maximum / (total - 1) : 0;
        gfx_round_rect(
            surface, x + 3, y + 3 + offset, width - 6, thumb, (width - 6) / 2, GFX_RGB(160, 160, 163));
        return;
    }
    if (gui_theme.snow) {
        /* 10.6 "Blue" scroll bar: 15 px track, arrow buttons at both ends and
         * a saturated blue capsule thumb. */
        const int width = 15;
        gfx_fill(surface, x, y, width, height, GFX_RGB(243, 244, 246));
        gfx_vline(surface, x, y, height, GFX_RGB(172, 175, 180));
        gfx_vline(surface, x + width - 1, y, height, GFX_RGB(172, 175, 180));
        gfx_vline(surface, x + 1, y, height, GFX_RGB(255, 255, 255));
        gfx_hline(surface, x + 1, y + 12, width - 2, GFX_RGB(196, 198, 202));
        gfx_hline(surface, x + 1, y + height - 13, width - 2, GFX_RGB(196, 198, 202));
        snow_arrow(surface, x + width / 2, y + 6, 1, GFX_RGB(96, 98, 104));
        snow_arrow(surface, x + width / 2, y + height - 7, 0, GFX_RGB(96, 98, 104));
        int track = height - 26;
        int thumb = track * 2 / 5;
        if (thumb < 22) {
            thumb = 22;
        }
        if (thumb > track) {
            thumb = track;
        }
        int maximum = track > thumb ? track - thumb : 0;
        int offset = maximum && total > 1 ? position * maximum / (total - 1) : 0;
        gfx_round_gradient(
            surface,
            x + 2,
            y + 13 + offset,
            width - 4,
            thumb,
            5,
            GFX_RGB(154, 192, 246),
            GFX_RGB(48, 108, 204));
        gfx_round_frame(surface, x + 2, y + 13 + offset, width - 4, thumb, 5, GFX_RGB(34, 74, 148));
        return;
    }
    if (gui_theme.aqua) {
        /* Aqua scroll bar: recessed track, capsule thumb, no arrow buttons. */
        gfx_round_rect(surface, x, y, 12, height, 6, GFX_RGB(236, 237, 240));
        gfx_round_frame(surface, x, y, 12, height, 6, GFX_RGB(206, 208, 212));
        int thumb = height / 4;
        if (thumb < 24) {
            thumb = 24;
        }
        if (thumb > height - 6) {
            thumb = height - 6;
        }
        int maximum = total > 1 ? height - thumb - 4 : 0;
        int offset = maximum && total > 1 ? position * maximum / (total - 1) : 0;
        gfx_capsule(
            surface,
            x + 2,
            y + 2 + offset,
            8,
            thumb,
            GFX_RGB(180, 186, 196),
            GFX_RGB(128, 136, 148),
            GFX_RGB(110, 118, 132));
        return;
    }
    gfx_fill(surface, x, y, 14, height, GFX_FACE);
    gfx_bevel(surface, x, y, 14, height, 0);
    int thumb = height > 40 ? height / 4 : 12;
    int maximum = total > 1 ? height - thumb - 28 : 0;
    int offset = maximum && total > 1 ? position * maximum / (total - 1) : 0;
    gfx_fill(surface, x + 2, y + 14 + offset, 10, thumb, GFX_FACE);
    gfx_bevel(surface, x + 2, y + 14 + offset, 10, thumb, 1);
    gfx_text(surface, x + 1, y + 1, "^", GFX_BLACK, 0);
    gfx_text(surface, x + 1, y + height - 13, "v", GFX_BLACK, 0);
}

void gfx_dirty_add(gfx_dirty* dirty, int x, int y, int width, int height) {
    if (!dirty || width <= 0 || height <= 0) {
        return;
    }
    if (!dirty->valid) {
        dirty->left = x;
        dirty->top = y;
        dirty->right = x + width;
        dirty->bottom = y + height;
        dirty->valid = 1;
        return;
    }
    if (x < dirty->left) {
        dirty->left = x;
    }
    if (y < dirty->top) {
        dirty->top = y;
    }
    if (x + width > dirty->right) {
        dirty->right = x + width;
    }
    if (y + height > dirty->bottom) {
        dirty->bottom = y + height;
    }
}

void gfx_present(gfx_surface* surface, int x, int y) {
    if (!surface) {
        return;
    }
    kos_gfx_blit request = { (u32)surface->pixels, (u32)x, (u32)y, (u32)surface->width, (u32)surface->height,
                             (u32)surface->width };
    syscall(KOS_SYS_GFX_BLIT, (u32)&request, 0, 0, 0);
}

void gfx_present_dirty(gfx_surface* surface, int x, int y, gfx_dirty* dirty) {
    if (!surface || !dirty || !dirty->valid) {
        return;
    }
    int left = clamp_value(dirty->left, 0, surface->width);
    int top = clamp_value(dirty->top, 0, surface->height);
    int right = clamp_value(dirty->right, 0, surface->width);
    int bottom = clamp_value(dirty->bottom, 0, surface->height);
    int width = right - left, height = bottom - top;
    if (width <= 0 || height <= 0) {
        dirty->valid = 0;
        return;
    }
    kos_gfx_blit request = { (u32)(surface->pixels + top * surface->width + left),
                             (u32)(x + left),
                             (u32)(y + top),
                             (u32)width,
                             (u32)height,
                             (u32)surface->width };
    syscall(KOS_SYS_GFX_BLIT, (u32)&request, 0, 0, 0);
    dirty->valid = 0;
}

void gfx_screen_fill(int x, int y, int width, int height, u32 color) {
    kos_gfx_rect rect = { x, y, (u32)width, (u32)height, color };
    syscall(KOS_SYS_GFX_FILL, (u32)&rect, 0, 0, 0);
}

int gfx_screen_info(kos_gfx_info* info) {
    return syscall(KOS_SYS_GFX_INFO, (u32)info, 0, 0, 0);
}

void gfx_exit_to_terminal(void) {
    ktui_cell blank[25][80];
    for (int y = 0; y < 25; ++y) {
        for (int x = 0; x < 80; ++x) {
            blank[y][x].character = ' ';
            blank[y][x].color = 0x07;
        }
    }
    syscall(KOS_SYS_GFX_MODE, 0, 0, 0, 0);
    syscall(7, (u32)blank, 0, 0, 0);
}

int gfx_window_create(int width, int height) {
    return syscall(KOS_SYS_GFX_WINDOW_CREATE, (u32)width, (u32)height, 0, 0);
}

int gfx_window_close(int id) {
    return syscall(KOS_SYS_GFX_WINDOW_CLOSE, (u32)id, 0, 0, 0);
}

int gfx_window_fill(int id, int x, int y, int width, int height, u32 color) {
    u32 vals[6] = { (u32)id, (u32)x, (u32)y, (u32)width, (u32)height, color };
    return syscall(KOS_SYS_GFX_WINDOW_FILL, (u32)vals, 0, 0, 0);
}

int gfx_window_blit(int id, const gfx_surface* source, int x, int y, int width, int height) {
    if (!source) {
        return -1;
    }
    u32 vals[6] = { (u32)id, (u32)source->pixels, (u32)x, (u32)y, (u32)width, (u32)height };
    return syscall(KOS_SYS_GFX_WINDOW_BLIT, (u32)vals, 0, 0, 0);
}

int gfx_window_title(int id, const char* title) {
    return syscall(KOS_SYS_GFX_WINDOW_TITLE, (u32)id, (u32)title, 0, 0);
}

int gfx_window_move(int id, int x, int y) {
    u32 vals[3] = { (u32)id, (u32)x, (u32)y };
    return syscall(KOS_SYS_GFX_WINDOW_MOVE, (u32)vals, 0, 0, 0);
}

int gfx_window_resize(int id, int width, int height) {
    u32 vals[3] = { (u32)id, (u32)width, (u32)height };
    return syscall(KOS_SYS_GFX_WINDOW_RESIZE, (u32)vals, 0, 0, 0);
}

int gfx_window_state(int id, int state) {
    return syscall(KOS_SYS_GFX_WINDOW_STATE, (u32)id, (u32)state, 0, 0);
}

int gfx_window_raise(int id) {
    return syscall(KOS_SYS_GFX_WINDOW_RAISE, (u32)id, 0, 0, 0);
}

int gfx_window_focus(int id) {
    return syscall(KOS_SYS_GFX_WINDOW_FOCUS, (u32)id, 0, 0, 0);
}

int gfx_window_list(kos_gui_window_info* out, int count) {
    return syscall(KOS_SYS_GFX_WINDOW_LIST, (u32)out, (u32)count, 0, 0);
}

int gfx_window_read(int id, u32* out, int x, int y, int width, int height) {
    u32 vals[6] = { (u32)id, (u32)out, (u32)x, (u32)y, (u32)width, (u32)height };
    return syscall(KOS_SYS_GFX_WINDOW_READ, (u32)vals, 0, 0, 0);
}

int gfx_window_post(int id, const kos_gui_event* event) {
    return syscall(KOS_SYS_GFX_WINDOW_POST, (u32)event, (u32)id, 0, 0);
}

int gfx_window_event(int id, kos_gui_event* event) {
    return syscall(KOS_SYS_GFX_WINDOW_EVENT, (u32)event, (u32)id, 0, 0);
}

/* ------------------------------------------------------------ image loading
 *
 * KGS deliberately keeps the image pipeline inside the client process: a
 * decoded surface is just RGBA pixels, the compositor never parses files.
 * BMP (24/32-bit, bottom-up or top-down) and binary PPM (P6) cover the two
 * formats that are trivial to produce without third-party libraries. */
static int gfx_read_exact(int fd, void* buffer, int length) {
    u8* out = buffer;
    int total = 0;
    while (total < length) {
        int n = read(fd, out + total, (u32)(length - total));
        if (n <= 0) {
            break;
        }
        total += n;
    }
    return total == length;
}

gfx_surface* gfx_image_load_bmp(const char* path) {
    int fd = open(path, KOS_O_READ);
    if (fd < 0) {
        return 0;
    }
    u8 header[54];
    if (!gfx_read_exact(fd, header, 54) || header[0] != 'B' || header[1] != 'M') {
        close(fd);
        return 0;
    }
    u32 data_offset =
        (u32)header[10] | ((u32)header[11] << 8) | ((u32)header[12] << 16) | ((u32)header[13] << 24);
    int width =
        (int)((u32)header[18] | ((u32)header[19] << 8) | ((u32)header[20] << 16) | ((u32)header[21] << 24));
    int height =
        (int)((u32)header[22] | ((u32)header[23] << 8) | ((u32)header[24] << 16) | ((u32)header[25] << 24));
    int bpp = header[28] | (header[29] << 8);
    int compression = header[30] | (header[31] << 8);
    if (width <= 0 || width > 4096 || height == 0 || height < -4096 || height > 4096
        || (bpp != 24 && bpp != 32) || compression != 0) {
        close(fd);
        return 0;
    }
    int top_down = height < 0;
    if (top_down) {
        height = -height;
    }
    gfx_surface* image = gfx_surface_create(width, height);
    if (!image) {
        close(fd);
        return 0;
    }
    int row_bytes = (width * (bpp / 8) + 3) & ~3;
    u8* row = malloc((u32)row_bytes);
    if (!row) {
        gfx_surface_destroy(image);
        close(fd);
        return 0;
    }
    for (int y = 0; y < height; ++y) {
        int source_y = top_down ? y : height - 1 - y;
        if (seek(fd, data_offset + (u32)source_y * (u32)row_bytes) < 0
            || !gfx_read_exact(fd, row, row_bytes)) {
            free(row);
            gfx_surface_destroy(image);
            close(fd);
            return 0;
        }
        for (int x = 0; x < width; ++x) {
            u8* p = row + x * (bpp / 8);
            image->pixels[y * width + x] = GFX_RGB(p[2], p[1], p[0]);
        }
    }
    free(row);
    close(fd);
    return image;
}

static int gfx_ppm_token(const u8* data, u32 length, u32* cursor, char* out, u32 capacity) {
    while (*cursor < length) {
        if (data[*cursor] == '#') {
            while (*cursor < length && data[*cursor] != '\n') {
                ++*cursor;
            }
        } else if (
            data[*cursor] == ' ' || data[*cursor] == '\t' || data[*cursor] == '\r' || data[*cursor] == '\n') {
            ++*cursor;
        } else {
            break;
        }
    }
    u32 n = 0;
    while (*cursor < length && data[*cursor] != ' ' && data[*cursor] != '\t' && data[*cursor] != '\r'
           && data[*cursor] != '\n' && n + 1 < capacity) {
        out[n++] = (char)data[(*cursor)++];
    }
    out[n] = 0;
    return (int)n;
}

gfx_surface* gfx_image_load_ppm(const char* path) {
    int fd = open(path, KOS_O_READ);
    if (fd < 0) {
        return 0;
    }
    u32 capacity = 4u * 1024u * 1024u;
    kos_stat file_info;
    if (syscall(11, (u32)path, 4, (u32)&file_info, 0) == 0 && file_info.size > 0
        && file_info.size < capacity) {
        capacity = file_info.size + 1;
    }
    u8* data = malloc(capacity);
    if (!data) {
        close(fd);
        return 0;
    }
    u32 length = 0;
    for (;;) {
        u32 available = capacity - 1 - length;
        if (!available) {
            break;
        }
        /* The kernel validates file reads against a 4 KiB ABI window. */
        u32 want = available > 4096 ? 4096 : available;
        int n = read(fd, data + length, want);
        if (n <= 0) {
            break;
        }
        length += (u32)n;
    }
    close(fd);
    char token[32];
    u32 cursor = 0;
    if (!gfx_ppm_token(data, length, &cursor, token, sizeof(token)) || strcmp(token, "P6")) {
        free(data);
        return 0;
    }
    int width = 0, height = 0, maxval = 0;
    gfx_ppm_token(data, length, &cursor, token, sizeof(token));
    width = atoi(token);
    gfx_ppm_token(data, length, &cursor, token, sizeof(token));
    height = atoi(token);
    gfx_ppm_token(data, length, &cursor, token, sizeof(token));
    maxval = atoi(token);
    if (cursor < length && data[cursor] == '\r' && cursor + 1 < length && data[cursor + 1] == '\n') {
        cursor += 2;
    } else if (
        cursor < length
        && (data[cursor] == ' ' || data[cursor] == '\n' || data[cursor] == '\r' || data[cursor] == '\t')) {
        ++cursor;
    }
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || maxval != 255
        || cursor + (u32)width * (u32)height * 3u > length) {
        free(data);
        return 0;
    }
    gfx_surface* image = gfx_surface_create(width, height);
    if (!image) {
        free(data);
        return 0;
    }
    for (int i = 0; i < width * height; ++i) {
        image->pixels[i] = GFX_RGB(data[cursor], data[cursor + 1], data[cursor + 2]);
        cursor += 3;
    }
    free(data);
    return image;
}

gfx_surface* gfx_image_load(const char* path) {
    u32 length = strlen(path);
    const char* extension = 0;
    for (u32 i = 0; i < length; ++i) {
        if (path[i] == '.') {
            extension = path + i;
        }
    }
    if (extension && (!strcasecmp(extension, ".ppm") || !strcasecmp(extension, ".pnm"))) {
        return gfx_image_load_ppm(path);
    }
    return gfx_image_load_bmp(path);
}
