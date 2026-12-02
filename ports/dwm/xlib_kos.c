/* Xlib compatibility subset for dwm on KintsugiOS.
 *
 * This is intentionally a translation layer, not an X server.  Windows are
 * kernel GUI windows, drawing goes through gfx_surface, and EWMH properties
 * are kept in a small client-side table until the compositor exposes a
 * property service.  The API is enough for dwm's configure/key handling
 * paths; unsupported Xlib calls must fail rather than silently corrupt state.
 */
#include "xlib_kos.h"
#include "../../src/user/desktopabi.h"

#define KOS_ATOMS 32
#define KOS_PROPERTIES 64
#define KOS_GRABS 32

struct kos_display {
    int screen;
};

struct kos_gc {
    unsigned long foreground;
    unsigned long background;
};



typedef struct {
    Window window;
    Atom atom;
    unsigned long value;
} property_slot;

static Display display = { 0 };
static property_slot properties[KOS_PROPERTIES];
static int property_count;
static Atom grabs[KOS_GRABS];
static Window grab_windows[KOS_GRABS];
static int grab_count;
static Window focus_window;

static const char* atom_names[] = {
    "WM_PROTOCOLS", "WM_DELETE_WINDOW", "WM_STATE", "WM_NAME",
    "_NET_SUPPORTED", "_NET_ACTIVE_WINDOW", "_NET_CLIENT_LIST",
    "_NET_CURRENT_DESKTOP", "_NET_NUMBER_OF_DESKTOPS", "_NET_WM_DESKTOP",
    "_NET_WM_STATE", "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DIALOG",
    "_NET_WM_WINDOW_TYPE_NORMAL", "_NET_WM_NAME", "_NET_WM_STRUT",
    "UTF8_STRING", "STRING"
};

Display* XOpenDisplay(const char* name) {
    (void)name;
    display.screen = 0;
    return &display;
}

int XDefaultScreen(Display* d) {
    (void)d;
    return 0;
}

Window XRootWindow(Display* d, int screen) {
    (void)d;
    (void)screen;
    return 0;
}

Window XCreateSimpleWindow(Display* d, Window parent, int x, int y, int width, int height,
                           unsigned long border, unsigned long background) {
    (void)d;
    (void)parent;
    (void)border;
    int id = gfx_window_create(width, height);
    if (id < 0) {
        return 0;
    }
    gfx_window_move(id, x, y);
    gfx_window_fill(id, 0, 0, (unsigned)width, (unsigned)height, (u32)background);
    focus_window = (Window)id;
    return (Window)id;
}

void XDestroyWindow(Display* d, Window window) {
    (void)d;
    gfx_window_close((int)window);
}

void XMapWindow(Display* d, Window window) {
    (void)d;
    gfx_window_raise((int)window);
}

void XUnmapWindow(Display* d, Window window) {
    (void)d;
    gfx_window_state((int)window, 1);
}

void XMoveResizeWindow(Display* d, Window window, int x, int y, int width, int height) {
    (void)d;
    gfx_window_move((int)window, x, y);
    gfx_window_resize((int)window, width, height);
}

void XSelectInput(Display* d, Window window, long mask) {
    (void)d;
    (void)window;
    (void)mask;
}

int XPending(Display* d) {
    (void)d;
    kos_gui_event event;
    return gfx_window_event((int)focus_window, &event) > 0;
}

static int event_type(int kos_type) {
    switch (kos_type) {
    case KOS_GUI_EV_PRESS: return ButtonPress;
    case KOS_GUI_EV_RELEASE: return ButtonRelease;
    case KOS_GUI_EV_MOVE: return MotionNotify;
    case KOS_GUI_EV_KEY: return KeyPress;
    case KOS_GUI_EV_CLOSE: return ClientMessage;
    default: return 0;
    }
}

void XNextEvent(Display* d, XEvent* out) {
    (void)d;
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    kos_gui_event event;
    if (gfx_window_event((int)focus_window, &event) <= 0) {
        return;
    }
    out->type = event_type(event.type);
    out->window = focus_window;
    if (out->type == KeyPress || out->type == KeyRelease) {
        out->xkey.keycode = (unsigned)event.key;
        out->xkey.state = 0;
    } else if (out->type == ButtonPress || out->type == ButtonRelease || out->type == MotionNotify) {
        out->xbutton.x = event.x;
        out->xbutton.y = event.y;
        out->xbutton.button = (unsigned)event.button;
    }
}

GC XCreateGC(Display* d, Window window, unsigned long mask, void* values) {
    (void)d;
    (void)window;
    (void)mask;
    (void)values;
    GC gc = (GC)malloc(sizeof(struct kos_gc));
    if (gc) {
        gc->foreground = 0;
        gc->background = 0xffffff;
    }
    return gc;
}

void XFreeGC(Display* d, GC gc) {
    (void)d;
    free(gc);
}

void XSetForeground(Display* d, GC gc, unsigned long color) {
    (void)d;
    if (gc) {
        gc->foreground = color;
    }
}

void XFillRectangle(Display* d, Window window, GC gc, int x, int y, int width, int height) {
    (void)d;
    gfx_window_fill((int)window, x, y, (unsigned)width, (unsigned)height,
                    (u32)(gc ? gc->foreground : 0));
}

void XDrawString(Display* d, Window window, GC gc, int x, int y, const char* text, int length) {
    (void)d;
    (void)window;
    (void)gc;
    (void)x;
    (void)y;
    (void)text;
    (void)length;
    /* Text requires a client-side surface with font metrics.  dwm only needs
     * it for the status bar; keep the call a no-op until KGS exposes a window
     * text primitive instead of pretending to draw. */
}

void XFlush(Display* d) {
    (void)d;
}

void XSync(Display* d, Bool discard) {
    (void)d;
    (void)discard;
}

Atom XInternAtom(Display* d, const char* name, Bool only_if_exists) {
    (void)d;
    (void)only_if_exists;
    if (!name) {
        return 0;
    }
    for (unsigned i = 0; i < sizeof(atom_names) / sizeof(atom_names[0]); ++i) {
        if (!strcmp(name, atom_names[i])) {
            return i + 1;
        }
    }
    return 1000u + (unsigned)(strlen(name) % 1000u);
}

int XGetAtomName(Display* d, Atom atom, char* out, int capacity) {
    (void)d;
    if (!out || capacity <= 0) {
        return 0;
    }
    if (atom >= 1 && atom <= sizeof(atom_names) / sizeof(atom_names[0])) {
        strncpy(out, atom_names[atom - 1], (u32)capacity - 1);
        out[capacity - 1] = 0;
        return 1;
    }
    out[0] = 0;
    return 0;
}

int XChangeProperty(Display* d, Window window, Atom property, Atom type, int format,
                    int mode, const unsigned char* data, int count) {
    (void)d;
    (void)type;
    (void)format;
    (void)mode;
    if (!data || count <= 0) {
        return 0;
    }
    for (int i = 0; i < property_count; ++i) {
        if (properties[i].window == window && properties[i].atom == property) {
            properties[i].value = (unsigned long)data[0];
            return 1;
        }
    }
    if (property_count >= KOS_PROPERTIES) {
        return 0;
    }
    properties[property_count].window = window;
    properties[property_count].atom = property;
    properties[property_count].value = (unsigned long)data[0];
    ++property_count;
    return 1;
}

int XGetProperty(Display* d, Window window, Atom property, unsigned long* value) {
    (void)d;
    for (int i = 0; i < property_count; ++i) {
        if (properties[i].window == window && properties[i].atom == property) {
            if (value) {
                *value = properties[i].value;
            }
            return 1;
        }
    }
    return 0;
}

int XGrabKey(Display* d, int keycode, unsigned modifiers, Window window, Bool owner_events,
             int pointer_mode, int keyboard_mode) {
    (void)d;
    (void)modifiers;
    (void)owner_events;
    (void)pointer_mode;
    (void)keyboard_mode;
    if (grab_count >= KOS_GRABS) {
        return 0;
    }
    grabs[grab_count] = (Atom)keycode;
    grab_windows[grab_count] = window;
    ++grab_count;
    return 1;
}

void XUngrabKey(Display* d, int keycode, unsigned modifiers, Window window) {
    (void)d;
    (void)modifiers;
    for (int i = 0; i < grab_count; ++i) {
        if ((int)grabs[i] == keycode && grab_windows[i] == window) {
            grabs[i] = grabs[grab_count - 1];
            grab_windows[i] = grab_windows[grab_count - 1];
            --grab_count;
            return;
        }
    }
}

void XSetInputFocus(Display* d, Window window, int revert_to, unsigned long time) {
    (void)d;
    (void)revert_to;
    (void)time;
    focus_window = window;
    gfx_window_focus((int)window);
}

Window XGetInputFocus(Display* d) {
    (void)d;
    return focus_window;
}

int XQueryTree(Display* d, Window window, Window* root, Window* parent, Window** children,
               unsigned* count) {
    (void)d;
    (void)window;
    static Window buffer[16];
    kos_gui_window_info info[16];
    int total = gfx_window_list(info, 16);
    int n = 0;
    for (int i = 0; i < total && n < 16; ++i) {
        buffer[n++] = (Window)info[i].id;
    }
    if (root) *root = 0;
    if (parent) *parent = 0;
    if (children) *children = buffer;
    if (count) *count = (unsigned)n;
    return 1;
}

int XGetWindowAttributes(Display* d, Window window, XWindowAttributes* out) {
    (void)d;
    kos_gui_window_info info[16];
    int total = gfx_window_list(info, 16);
    for (int i = 0; i < total; ++i) {
        if (info[i].id == (int)window) {
            if (out) {
                out->x = info[i].x;
                out->y = info[i].y;
                out->width = info[i].width;
                out->height = info[i].height;
                out->map_state = info[i].minimized ? IsUnmapped : IsViewable;
            }
            return 1;
        }
    }
    return 0;
}
