#ifndef KOS_SHARED_TERMIOS_H
#define KOS_SHARED_TERMIOS_H

/* POSIX-shaped but deliberately small line-discipline ABI shared by the
 * kernel TTY emulator and userspace tcgetattr/tcsetattr. Every field has a
 * fixed width so kernel and apps can be rebuilt independently only when the
 * ABI version changes (bump KOS_TERMIOS_ABI). */
#define KOS_TERMIOS_ABI 1
#define KOS_NCCS 16

typedef struct {
    unsigned int c_iflag;
    unsigned int c_oflag;
    unsigned int c_cflag;
    unsigned int c_lflag;
    unsigned char c_cc[KOS_NCCS];
    unsigned char c_line;
    unsigned char reserved[3];
} kos_termios;

/* Control character indices (POSIX names/order where applicable). */
enum {
    VINTR = 0,
    VQUIT,
    VERASE,
    VKILL,
    VEOF,
    VSUSP,
    VSTART,
    VSTOP,
    VWERASE,
    VREPRINT,
    VEOL,
    VEOL2,
    VMIN,
    VTIME,
    VSTATUS,
    VDISCARD
};

/* Input flags. */
#define KOS_ICRNL (1u << 0)  /* CR -> NL on input */
#define KOS_IGNCR (1u << 1)  /* ignore CR */
#define KOS_ISTRIP (1u << 2) /* strip to 7 bits */
#define KOS_IXON (1u << 3)   /* honour VSTART/VSTOP */

/* Output flags. */
#define KOS_OPOST (1u << 0)  /* enable output processing */
#define KOS_ONLCR (1u << 1)  /* NL -> CR NL */
#define KOS_OXTABS (1u << 2) /* expand tabs to spaces */

/* Local flags. */
#define KOS_ICANON (1u << 0) /* canonical (line) mode */
#define KOS_ECHO (1u << 1)   /* echo input characters */
#define KOS_ECHOE (1u << 2)  /* echo erase as "BS SP BS" */
#define KOS_ECHOK (1u << 3)  /* echo kill line */
#define KOS_ISIG (1u << 4)   /* VINTR/VQUIT/VSUSP generate signals */
#define KOS_IEXTEN (1u << 5) /* extended editing chars */

#endif
