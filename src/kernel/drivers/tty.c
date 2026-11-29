#include "tty.h"

#include "../drivers/terminal.h"
#include "../user/process.h"

#define TTY_RING 256u

static char tty_ring[TTY_RING];
static volatile u32 tty_head, tty_tail;
static char tty_line[TTY_RING];
static u32 tty_line_len;

/* Defaults preserve the historical behaviour: canonical input, CR mapped to
 * NL, ISIG for Ctrl+C, no echo (the shell line editor draws its own input). */
static kos_termios tty_settings = {
    .c_iflag = KOS_ICRNL | KOS_IXON,
    .c_oflag = 0,
    .c_cflag = 0,
    .c_lflag = KOS_ICANON | KOS_ISIG | KOS_IEXTEN | KOS_ECHOE,
    .c_cc = { 3, 28, 127, 21, 4, 26, 17, 19, 23, 18, 10, 0, 1, 0, 0, 0 },
    .c_line = 0,
    .reserved = { 0, 0, 0 }
};

static void ring_put(char c) {
    u32 next = (tty_head + 1) % TTY_RING;
    if (next == tty_tail) {
        return; /* drop on overflow rather than overwrite unread input */
    }
    tty_ring[tty_head] = c;
    __asm__ volatile("" : : : "memory");
    tty_head = next;
}

static void echo_byte(char c) {
    if (tty_settings.c_lflag & KOS_ECHO) {
        terminal_putchar(c);
    }
}

/* Canonical editing primitives. Erase/kill echo the classic BSD sequences so
 * the visible cursor agrees with the edited buffer. */
static void line_erase(void) {
    if (!tty_line_len) {
        return;
    }
    --tty_line_len;
    if (tty_settings.c_lflag & KOS_ECHOE) {
        terminal_putchar('\b');
        terminal_putchar(' ');
        terminal_putchar('\b');
        terminal_refresh();
    }
}

static void line_kill(void) {
    if (!tty_line_len) {
        return;
    }
    tty_line_len = 0;
    if ((tty_settings.c_lflag & KOS_ECHOK) && (tty_settings.c_lflag & KOS_ECHO)) {
        terminal_putchar('\r');
        terminal_putchar('\n');
        terminal_refresh();
    }
}

static void line_flush(int append_newline) {
    if (append_newline && tty_line_len < TTY_RING - 1) {
        tty_line[tty_line_len++] = '\n';
    }
    for (u32 i = 0; i < tty_line_len; ++i) {
        ring_put(tty_line[i]);
    }
    tty_line_len = 0;
}

void tty_input(int key) {
    if (key <= 0 || key > 255) {
        return; /* Unicode/special keys stay in the keyboard event queue */
    }
    unsigned char c = (unsigned char)key;

    /* ISIG is evaluated before input mapping: VINTR is Ctrl+C (0x03), which
     * must signal the foreground group even in canonical mode. */
    if ((tty_settings.c_lflag & KOS_ISIG) && c == tty_settings.c_cc[VINTR]) {
        if (process_interrupt()) {
            return; /* a foreground job consumed the interrupt */
        }
    }
    if ((tty_settings.c_lflag & KOS_ISIG)
        && (c == tty_settings.c_cc[VQUIT] || c == tty_settings.c_cc[VSUSP])) {
        return; /* no core dump / job control yet: swallow the request */
    }

    if (tty_settings.c_iflag & KOS_ISTRIP) {
        c &= 0x7f;
    }
    if (c == '\r') {
        if (tty_settings.c_iflag & KOS_IGNCR) {
            return;
        }
        if (tty_settings.c_iflag & KOS_ICRNL) {
            c = '\n';
        }
    }
    if ((tty_settings.c_iflag & KOS_IXON)
        && (c == tty_settings.c_cc[VSTART] || c == tty_settings.c_cc[VSTOP])) {
        return; /* software flow control has no effect on the local keyboard */
    }

    if (tty_settings.c_lflag & KOS_ICANON) {
        if (c == tty_settings.c_cc[VERASE] || c == '\b') {
            line_erase();
            return;
        }
        if ((tty_settings.c_lflag & KOS_IEXTEN) && c == tty_settings.c_cc[VKILL]) {
            line_kill();
            return;
        }
        if ((tty_settings.c_lflag & KOS_IEXTEN) && c == tty_settings.c_cc[VWERASE]) {
            while (tty_line_len && tty_line[tty_line_len - 1] == ' ') {
                line_erase();
            }
            while (tty_line_len && tty_line[tty_line_len - 1] != ' ') {
                line_erase();
            }
            return;
        }
        if (c == tty_settings.c_cc[VEOF]) {
            line_flush(0); /* EOF returns the pending line (possibly empty) */
            return;
        }
        if (c == '\n' || c == tty_settings.c_cc[VEOL]) {
            echo_byte('\n');
            line_flush(1);
            return;
        }
        if (c >= 32 || c == '\t') {
            if (tty_line_len < TTY_RING - 1) {
                tty_line[tty_line_len++] = (char)c;
                echo_byte((char)c);
            }
        }
        return;
    }

    /* Non-canonical mode: every byte is immediately available to the reader. */
    ring_put((char)c);
    echo_byte((char)c);
}

int tty_available(void) {
    return tty_head != tty_tail;
}

int tty_read(char* buffer, u32 capacity) {
    if (!buffer) {
        return 0;
    }
    u32 n = 0;
    while (n < capacity && tty_available()) {
        buffer[n++] = tty_ring[tty_tail];
        tty_tail = (tty_tail + 1) % TTY_RING;
    }
    return (int)n;
}

int tty_write(const char* buffer, u32 size) {
    if (!buffer) {
        return 0;
    }
    for (u32 i = 0; i < size; ++i) {
        char c = buffer[i];
        if ((tty_settings.c_oflag & KOS_OPOST) && (tty_settings.c_oflag & KOS_ONLCR) && c == '\n') {
            terminal_putchar('\r');
        }
        if ((tty_settings.c_oflag & KOS_OPOST) && (tty_settings.c_oflag & KOS_OXTABS) && c == '\t') {
            for (int spaces = 0; spaces < 8; ++spaces) {
                terminal_putchar(' ');
            }
            continue;
        }
        terminal_putchar(c);
    }
    terminal_refresh();
    return (int)size;
}

void tty_get_termios(kos_termios* out) {
    if (out) {
        *out = tty_settings;
    }
}

int tty_set_termios(const kos_termios* settings) {
    if (!settings) {
        return 0;
    }
    /* c_line/reserved are kernel-owned; control chars are bounded by KOS_NCCS
     * and copied wholesale so userspace cannot smuggle a longer structure. */
    tty_settings.c_iflag = settings->c_iflag;
    tty_settings.c_oflag = settings->c_oflag;
    tty_settings.c_cflag = settings->c_cflag;
    tty_settings.c_lflag = settings->c_lflag;
    for (u32 i = 0; i < KOS_NCCS; ++i) {
        tty_settings.c_cc[i] = settings->c_cc[i];
    }
    return 1;
}

void tty_reset(void) {
    tty_head = tty_tail = 0;
    tty_line_len = 0;
}
