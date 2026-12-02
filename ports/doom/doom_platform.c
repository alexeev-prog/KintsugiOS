/* KintsugiOS platform hooks for doomgeneric.
 *
 * Build this file with doomgeneric's headers and link it with runtime.o and
 * gfx.o from the KintsugiOS user SDK. It deliberately has no dependency on
 * ktuilib: the game owns the screen while it runs, and kdoom provides the
 * readiness UI outside the game.
 */
#include "doomgeneric.h"
#include "doomkeys.h"

#include "../../src/user/desktopabi.h"
#include "../../src/user/gfx.h"
#include "../../src/user/posix.h"
#include "../../src/user/runtime.h"

/* Raw key values follow src/user/tuiabi.h. Do not include ktuilib here. */
#define KOS_KEY_UP 256
#define KOS_KEY_DOWN 257
#define KOS_KEY_LEFT 258
#define KOS_KEY_RIGHT 259
#define KOS_KEY_HOME 260
#define KOS_KEY_END 261
#define KOS_KEY_DELETE 262
#define KOS_KEY_PAGE_UP 264
#define KOS_KEY_PAGE_DOWN 265

static u32 tick_base;
static gfx_surface frame_view;

void DG_Init(void) {
    kos_gfx_info info = { 0 };
    gfx_screen_info(&info);
    tick_base = 0;
    frame_view.width = DOOMGENERIC_RESX;
    frame_view.height = DOOMGENERIC_RESY;
    frame_view.pixels = DG_ScreenBuffer;
}

void DG_DrawFrame(void) {
    kos_gfx_info info = { 0 };
    if (gfx_screen_info(&info) || !info.width || !info.height || !DG_ScreenBuffer) {
        return;
    }
    frame_view.pixels = DG_ScreenBuffer;
    int x = (int)info.width > DOOMGENERIC_RESX ? ((int)info.width - DOOMGENERIC_RESX) / 2 : 0;
    int y = (int)info.height > DOOMGENERIC_RESY ? ((int)info.height - DOOMGENERIC_RESY) / 2 : 0;
    gfx_present(&frame_view, x, y);
}

void DG_SleepMs(uint32_t ms) {
    if (ms) {
        sleep_ms_posix(ms);
    }
}

uint32_t DG_GetTicksMs(void) {
    kos_desktop_info info = { 0 };
    if (syscall(KOS_SYS_DESKTOP, (u32)&info, 0, 0, 0)) {
        return 0;
    }
    u32 now = info.uptime * 1000u;
    if (!tick_base) {
        tick_base = now;
    }
    return now - tick_base;
}

int DG_GetKey(int* pressed, unsigned char* doomKey) {
    if (!pressed || !doomKey) {
        return 0;
    }
    int key = syscall(8, 0, 0, 0, 0);
    if (!key) {
        return 0;
    }
    *pressed = 1;
    switch (key) {
        case 27:
            *doomKey = KEY_ESCAPE;
            return 1;
        case 13:
            *doomKey = KEY_ENTER;
            return 1;
        case 9:
            *doomKey = KEY_TAB;
            return 1;
        case 8:
            *doomKey = KEY_BACKSPACE;
            return 1;
        case KOS_KEY_UP:
            *doomKey = KEY_UPARROW;
            return 1;
        case KOS_KEY_DOWN:
            *doomKey = KEY_DOWNARROW;
            return 1;
        case KOS_KEY_LEFT:
            *doomKey = KEY_LEFTARROW;
            return 1;
        case KOS_KEY_RIGHT:
            *doomKey = KEY_RIGHTARROW;
            return 1;
        case KOS_KEY_PAGE_UP:
            *doomKey = KEY_PGUP;
            return 1;
        case KOS_KEY_PAGE_DOWN:
            *doomKey = KEY_PGDN;
            return 1;
        default:
            break;
    }
    if (key >= 'A' && key <= 'Z') {
        key += 'a' - 'A';
    }
    if (key >= 32 && key < 127) {
        *doomKey = (unsigned char)key;
        return 1;
    }
    return 0;
}

void DG_SetWindowTitle(const char* title) {
    (void)title;
}
