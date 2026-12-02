#include "desktopabi.h"
#include "ktuilib.h"

static int layout_now(void) {
    return (int)syscall(KOS_SYS_KEYBOARD, 0, 0, 0, 0);
}

static int modifiers_now(void) {
    return (int)syscall(KOS_SYS_KEYBOARD, 2, 0, 0, 0);
}

static void set_layout(int russian) {
    syscall(KOS_SYS_KEYBOARD, 1, (u32)russian, 0, 0);
}

static void modifier_text(int mask, char* out, int capacity) {
    int used = 0;
    out[0] = 0;
    const char* names[] = { "Shift", "Ctrl", "Alt", "Caps" };
    for (int i = 0; i < 4; ++i) {
        if (mask & (1 << i)) {
            int n = snprintf(out + used, (u32)(capacity - used), "%s%s", used ? "+" : "", names[i]);
            if (n > 0) {
                used += n;
            }
        }
    }
    if (!used) {
        snprintf(out, (u32)capacity, "none");
    }
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    char typed[64];
    int typed_length = 0;
    const char* status = "1 English | 2 Russian | Tab toggle | C clear | Q exit";
    for (;;) {
        int layout = layout_now();
        int modifiers = modifiers_now();
        char mods[32];
        modifier_text(modifiers, mods, sizeof(mods));

        tui_clear(TUI_DESKTOP);
        tui_bar(0, "Keyboard Manager - layout, modifiers and driver shortcuts");
        tui_box(2, 2, 34, 13, "Layout", TUI_BORDER);
        tui_text(4, 4, "Active:", TUI_STATUS);
        tui_text(13, 4, layout ? "Russian" : "English (US)", TUI_SUCCESS);
        tui_choice_row(4, 6, 28, "1  English (US)", layout == 0, TUI_STATUS);
        tui_choice_row(4, 7, 28, "2  Russian", layout == 1, TUI_STATUS);
        tui_choice_row(4, 8, 28, "Tab  Toggle layout", 0, TUI_STATUS);
        tui_text(4, 10, "Modifiers:", TUI_STATUS);
        tui_text(16, 10, mods, TUI_KEYWORD);
        tui_text(4, 11, "Caps Lock and Shift are tracked by the driver.", TUI_COMMENT);
        tui_text(4, 12, "Layout switching is available to the foreground job.", TUI_COMMENT);

        tui_box(38, 2, 38, 13, "Driver shortcuts", TUI_BORDER);
        tui_text(40, 4, "F12", TUI_KEYWORD);
        tui_text(47, 4, "toggle English / Russian", TUI_STATUS);
        tui_text(40, 5, "Ctrl+Shift", TUI_KEYWORD);
        tui_text(51, 5, "toggle layout (latched)", TUI_STATUS);
        tui_text(40, 6, "Alt+Shift", TUI_KEYWORD);
        tui_text(51, 6, "toggle layout (latched)", TUI_STATUS);
        tui_text(40, 7, "Ctrl+C", TUI_KEYWORD);
        tui_text(47, 7, "interrupt foreground job", TUI_STATUS);
        tui_text(40, 8, "Shift", TUI_KEYWORD);
        tui_text(47, 8, "upper case / symbols", TUI_STATUS);
        tui_text(40, 9, "Caps Lock", TUI_KEYWORD);
        tui_text(51, 9, "latched letters", TUI_STATUS);
        tui_text(40, 11, "Driver: PS/2 IRQ1, scancode set 1,", TUI_COMMENT);
        tui_text(40, 12, "typematic 30 chars/s, 250 ms delay.", TUI_COMMENT);

        tui_box(2, 15, 74, 5, "Test area", TUI_BORDER);
        tui_text(4, 17, typed, TUI_NUMBER);
        tui_text(4, 18, "Type here to verify the selected layout; C clears.", TUI_COMMENT);
        tui_bar(22, status);
        tui_status(24);
        tui_present(79, 24);

        int key = tui_key(1);
        if (key == 'q' || key == 'Q' || key == 27 || key == TUI_F10) {
            return 0;
        }
        if (key == '1') {
            set_layout(0);
            status = "Layout set to English (US)";
        } else if (key == '2') {
            set_layout(1);
            status = "Layout set to Russian";
        } else if (key == '\t') {
            int next = !layout_now();
            set_layout(next);
            status = next ? "Layout toggled to Russian" : "Layout toggled to English";
        } else if (key == 'c' || key == 'C') {
            typed_length = 0;
            typed[0] = 0;
            status = "Test area cleared";
        } else if ((key >= 32 && key < 127) || (key & 0x40000000)) {
            if (typed_length < (int)sizeof(typed) - 2) {
                typed[typed_length++] = (char)key;
                typed[typed_length] = 0;
            }
        }
    }
}
