#ifndef USER_POSIX_H
#define USER_POSIX_H

/* A deliberately small POSIX-facing surface on top of the KintsugiOS ABI.
 * Names and argument shapes follow POSIX where the kernel can honour them;
 * unsupported facilities are not silently faked. */
#include "../shared/signal.h"
#include "../shared/termios.h"
#include "authabi.h"
#include "desktopabi.h"
#include "runtime.h"
#include "sysabi.h"

typedef int pid_t;
typedef unsigned uid_t;
typedef unsigned gid_t;
typedef unsigned mode_t;

static inline pid_t posix_getpid(void) {
    return syscall(15, 0, 0, 0, 0);
}

static inline uid_t getuid(void) {
    return (uid_t)syscall(KOS_SYS_GETUID, 0, 0, 0, 0);
}

static inline gid_t getgid(void) {
    return (gid_t)syscall(KOS_SYS_GETGID, 0, 0, 0, 0);
}

#define WNOHANG 1

/* waitpid uses the kernel ABI: no false success on failure, options are
 * honoured, and the child exit code is reported through *status. */
static inline pid_t waitpid(pid_t pid, int* status, int options) {
    int child_status = 0;
    int result = (int)syscall(KOS_SYS_WAITPID, (u32)pid, (u32)(status ? &child_status : 0),
                              (u32)options, 0);
    if (result < 0) {
        return -1;
    }
    if (status) {
        *status = child_status;
    }
    return result;
}

static inline int chdir(const char* path) {
    return syscall(11, (u32)path, 3, 0, 0);
}

static inline int getcwd(char* buffer, u32 size) {
    return syscall(4, (u32)buffer, size, 0, 0);
}

static inline int mkdir(const char* path, mode_t mode) {
    (void)mode;
    return syscall(11, (u32)path, 0, 0, 0);
}

static inline int rmdir(const char* path) {
    return syscall(11, (u32)path, 2, 0, 0);
}

static inline int unlink(const char* path) {
    return syscall(11, (u32)path, 1, 0, 0);
}

static inline int rename_posix(const char* from, const char* to) {
    return syscall(12, (u32)from, (u32)to, 1, 0);
}

static inline int stat_posix(const char* path, kos_stat* info) {
    return syscall(11, (u32)path, 4, (u32)info, 0);
}

static inline int sleep_ms_posix(u32 milliseconds) {
    return syscall(KOS_SYS_SLEEP, milliseconds, 0, 0, 0);
}

static inline void usleep(u32 microseconds) {
    u32 ms = microseconds / 1000;
    if (!ms && microseconds) {
        ms = 1;
    }
    sleep_ms_posix(ms);
}

/* Termios-like line discipline. TCSANOW/TCSADRAIN/TCSAFLUSH are accepted but
 * the kernel applies changes immediately — there is no output queue to drain. */
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2

static inline int isatty(int fd) {
    return syscall(KOS_SYS_TTYCTL, (u32)fd, 2, 0, 0) == 1;
}

static inline int tcgetattr(int fd, kos_termios* attributes) {
    return syscall(KOS_SYS_TTYCTL, (u32)fd, 0, (u32)attributes, 0);
}

static inline int tcsetattr(int fd, int when, const kos_termios* attributes) {
    (void)when;
    return syscall(KOS_SYS_TTYCTL, (u32)fd, 1, (u32)attributes, 0);
}
#endif
