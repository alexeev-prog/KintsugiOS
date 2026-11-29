#ifndef KERNEL_DRIVERS_TTY_H
#define KERNEL_DRIVERS_TTY_H

#include "../../shared/termios.h"
#include "../kklibc/ctypes.h"

/* Small TTY emulator: a bounded input ring plus a termios-like line
 * discipline. The keyboard ISR feeds bytes; userspace reads canonical lines
 * through /dev/tty and writes output through the same device.
 *
 * Design: ring buffer (SPSC, volatile head/tail) + finite-state line editor.
 * Enqueue/dequeue are O(1), canonical editing is O(1) amortised per byte. */
void tty_input(int key);
int tty_read(char* buffer, u32 capacity);
int tty_write(const char* buffer, u32 size);
int tty_available(void);
void tty_reset(void);

void tty_get_termios(kos_termios* out);
int tty_set_termios(const kos_termios* settings);

#endif
