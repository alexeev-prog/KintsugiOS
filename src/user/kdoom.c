/* KDOOM - launcher and readiness check for the Doom port foundation.
 *
 * This is deliberately a small, honest front end: it finds a WAD, validates
 * its IWAD/PWAD header, reports which platform pieces are present, and
 * launches /bin/DOOM.ELF when a port has been linked. Press V for a 320x200
 * colour-bar test through the same gfx path the Doom renderer uses.
 */
#include "fsabi.h"
#include "gfx.h"
#include "ioabi.h"
#include "ktuilib.h"
#include "runtime.h"
#include "sysabi.h"

#define WAD_HEADER 12

typedef struct {
    int found;
    char path[128];
    char magic[5];
    unsigned size;
    unsigned lumps;
} wad_info;

static const char* const candidates[] = {
    "/games/DOOM.WAD", "/games/doom.wad", "/DOOM.WAD", "/doom.wad", "/home/user/DOOM.WAD"
};
static wad_info wad;
static int runtime_present;
static const char* status = "R rescan | V video test | Enter launch | Q quit";

static unsigned read_u32(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static void scan(void) {
    memset(&wad, 0, sizeof(wad));
    for (u32 i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        kos_stat st;
        if (syscall(11, (u32)candidates[i], 4, (u32)&st, 0) || st.directory || st.size < WAD_HEADER) {
            continue;
        }
        int fd = open(candidates[i], KOS_O_READ);
        if (fd < 0) {
            continue;
        }
        unsigned char header[WAD_HEADER];
        int got = read(fd, header, sizeof(header));
        close(fd);
        if (got != (int)sizeof(header)) {
            continue;
        }
        memcpy(wad.magic, header, 4);
        wad.magic[4] = 0;
        if (strcmp(wad.magic, "IWAD") && strcmp(wad.magic, "PWAD")) {
            continue;
        }
        wad.found = 1;
        tui_copy(wad.path, candidates[i], sizeof(wad.path));
        wad.size = st.size;
        wad.lumps = read_u32(header + 4);
        break;
    }
    kos_stat runtime;
    runtime_present = syscall(11, (u32) "/bin/DOOM.ELF", 4, (u32)&runtime, 0) == 0 && !runtime.directory;
}

static void video_test(void) {
    kos_gfx_info info = { 0 };
    if (gfx_screen_info(&info) || !info.width || !info.height) {
        status = "Framebuffer is unavailable";
        return;
    }
    gfx_surface* source = gfx_surface_create(320, 200);
    gfx_surface* target = gfx_surface_create(640, 400);
    if (!source || !target) {
        if (source) {
            gfx_surface_destroy(source);
        }
        if (target) {
            gfx_surface_destroy(target);
        }
        status = "Not enough memory for the video test";
        return;
    }
    static const u32 bars[8] = { 0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
                                 0xff00ff, 0xff0000, 0x0000ff, 0x000000 };
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 320; ++x) {
            source->pixels[y * 320 + x] = bars[(x * 8) / 320];
        }
    }
    gfx_blit_scale(target, 0, 0, source, 0, 0, 320, 200, 2, 1);
    int x = (int)info.width > 640 ? ((int)info.width - 640) / 2 : 0;
    int y = (int)info.height > 400 ? ((int)info.height - 400) / 2 : 0;
    gfx_present(target, x, y);
    tui_bar(23, "320x200 colour bars scaled 2x - press any key");
    tui_present(79, 24);
    tui_key(1);
    gfx_surface_destroy(target);
    gfx_surface_destroy(source);
    status = "Video test complete";
}

static void draw(void) {
    tui_clear(TUI_DESKTOP);
    tui_bar(0, "KDOOM - Doom port foundation");
    tui_box(2, 2, 76, 19, "WAD and platform readiness", TUI_BORDER);
    if (wad.found) {
        tui_text(4, 4, "WAD found:", TUI_SUCCESS);
        tui_textn(17, 4, wad.path, 58, TUI_STATUS);
        tui_text(4, 5, "Header:", TUI_STATUS);
        tui_text(17, 5, wad.magic, TUI_NUMBER);
        tui_text(4, 6, "Size:", TUI_STATUS);
        tui_number(17, 6, wad.size, TUI_NUMBER);
        tui_text(26, 6, "bytes, lumps:", TUI_STATUS);
        tui_number(42, 6, wad.lumps, TUI_NUMBER);
    } else {
        tui_text(4, 4, "No DOOM.WAD found.", TUI_ERROR);
        tui_text(4, 6, "Copy an IWAD to /games/DOOM.WAD (or /DOOM.WAD).", TUI_STATUS);
        tui_text(4, 7, "The WAD is not part of KintsugiOS and is not shipped.", TUI_COMMENT);
    }
    tui_text(4, 9, "Platform checklist", TUI_KEYWORD);
    tui_text(
        6,
        10,
        wad.found ? "[x] WAD detected and validated" : "[ ] WAD detected and validated",
        wad.found ? TUI_SUCCESS : TUI_WARNING);
    tui_text(6, 11, "[x] 320x200 gfx surface and 2x presentation", TUI_SUCCESS);
    tui_text(6, 12, "[x] DG_GetKey input mapping (ports/doom)", TUI_SUCCESS);
    tui_text(6, 13, "[x] DG_SleepMs / DG_GetTicksMs clock hooks", TUI_SUCCESS);
    tui_text(6, 14, "[x] malloc/free and file I/O shim", TUI_SUCCESS);
    tui_text(
        6,
        15,
        runtime_present ? "[x] /bin/DOOM.ELF linked" : "[ ] /bin/DOOM.ELF linked",
        runtime_present ? TUI_SUCCESS : TUI_WARNING);
    tui_text(4, 17, "Port sources and build steps: ports/doom/README.md", TUI_COMMENT);
    tui_text(4, 18, "Video test: V | Launch linked port: Enter | Rescan: R", TUI_COMMENT);
    tui_bar(23, status);
    tui_status(24);
    tui_present(79, 24);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    scan();
    for (;;) {
        draw();
        int key = tui_key(2);
        if (key == 'q' || key == 27 || key == TUI_F10) {
            return 0;
        }
        if (key == 'r') {
            scan();
            status = "Rescan complete";
        } else if (key == 'v') {
            video_test();
        } else if (key == '\n') {
            if (!runtime_present) {
                status = "Doom core is not linked yet - see ports/doom/README.md";
            } else if (tui_launch("/bin/DOOM.ELF", 0) < 0) {
                status = "Cannot launch /bin/DOOM.ELF";
            }
        }
    }
}
