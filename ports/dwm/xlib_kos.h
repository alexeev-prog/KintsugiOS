#ifndef KOS_XLIB_KOS_H
#define KOS_XLIB_KOS_H
#include "../../src/user/kgs.h"
#include "../../src/user/runtime.h"

typedef struct kos_display Display;
typedef unsigned long Window;
typedef unsigned long Atom;
typedef unsigned long KeySym;
typedef struct kos_gc* GC;
typedef struct kos_xevent XEvent;
typedef int Bool;

#define True 1
#define False 0
#define IsUnmapped 0
#define IsViewable 2
#define KeyPress 2
#define KeyRelease 3
#define ButtonPress 4
#define ButtonRelease 5
#define MotionNotify 6
#define ConfigureNotify 22
#define ClientMessage 33
#define PropertyNotify 28
#define FocusIn 9
#define FocusOut 10
#define GrabModeAsync 1

typedef struct { int type; Window window; unsigned keycode; unsigned state; } XKeyEvent;
typedef struct { int type; Window window; int x, y, width, height; } XConfigureEvent;
typedef struct { int type; Window window; Atom atom; } XPropertyEvent;
typedef struct { int type; Window window; Atom message_type; long data[5]; } XClientMessageEvent;
typedef struct { int type; Window window; int x, y; unsigned button; } XButtonEvent;
struct kos_xevent {
    int type;
    Window window;
    XKeyEvent xkey;
    XButtonEvent xbutton;
    XConfigureEvent xconfigure;
    XPropertyEvent xproperty;
    XClientMessageEvent xclient;
};
typedef struct { int x, y, width, height, map_state; } XWindowAttributes;
typedef struct { int x, y; int width, height; int border_width; } XWindowChanges;
typedef struct { unsigned long pixel; } XColor;

Display* XOpenDisplay(const char* name);
int XDefaultScreen(Display* display);
Window XRootWindow(Display* display, int screen);
Window XCreateSimpleWindow(Display* display, Window parent, int x, int y, int width, int height,
                           unsigned long border, unsigned long background);
void XDestroyWindow(Display* display, Window window);
void XMapWindow(Display* display, Window window);
void XUnmapWindow(Display* display, Window window);
void XMoveResizeWindow(Display* display, Window window, int x, int y, int width, int height);
void XSelectInput(Display* display, Window window, long mask);
int XPending(Display* display);
void XNextEvent(Display* display, XEvent* event);
GC XCreateGC(Display* display, Window window, unsigned long mask, void* values);
void XFreeGC(Display* display, GC gc);
void XSetForeground(Display* display, GC gc, unsigned long color);
void XFillRectangle(Display* display, Window window, GC gc, int x, int y, int width, int height);
void XDrawString(Display* display, Window window, GC gc, int x, int y, const char* text, int length);
void XFlush(Display* display);
void XSync(Display* display, Bool discard);
Atom XInternAtom(Display* display, const char* name, Bool only_if_exists);
int XGetAtomName(Display* display, Atom atom, char* out, int capacity);
int XChangeProperty(Display* display, Window window, Atom property, Atom type, int format,
                    int mode, const unsigned char* data, int count);
int XGetProperty(Display* display, Window window, Atom property, unsigned long* value);
int XGrabKey(Display* display, int keycode, unsigned modifiers, Window window, Bool owner_events,
             int pointer_mode, int keyboard_mode);
void XUngrabKey(Display* display, int keycode, unsigned modifiers, Window window);
void XSetInputFocus(Display* display, Window window, int revert_to, unsigned long time);
Window XGetInputFocus(Display* display);
int XQueryTree(Display* display, Window window, Window* root, Window* parent, Window** children,
               unsigned* count);
int XGetWindowAttributes(Display* display, Window window, XWindowAttributes* out);

#endif
