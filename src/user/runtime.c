#include "desktopabi.h"
#include "runtime.h"

#include "../shared/signal.h"
#include "errors.h"

const char* kos_error(int error) {
    return kos_error_text(error);
}

int ftruncate(int fd, u32 size) {
    return syscall(KOS_SYS_FTRUNCATE, fd, size, 0, 0);
}

/* Packed CMOS wall clock: (hour << 16) | (minute << 8) | second. */
u32 kos_rtc(void) {
    return syscall(KOS_SYS_RTC, 0, 0, 0, 0);
}

int fstat(int fd, kos_stat* stat) {
    return syscall(KOS_SYS_FSTAT, fd, (u32)stat, 0, 0);
}

int sync(void) {
    return syscall(KOS_SYS_SYNC, 0, 0, 0, 0);
}

int kill(int pid) {
    /* Explicit SIGTERM keeps signal 0 free for liveness probes. */
    return syscall(KOS_SYS_KILL, pid, SIGTERM, 0, 0);
}

int kill_sig(int pid, int signal) {
    return syscall(KOS_SYS_KILL, pid, signal, 0, 0);
}

static kos_env_entry env_cache[KOS_ENV_MAX];

const char* getenv(const char* name) {
    if (syscall(KOS_SYS_ENV_GET, (u32)env_cache, 0, 0, 0)) {
        return (void*)0;
    }
    for (int i = 0; i < KOS_ENV_MAX; ++i) {
        u32 n = 0;
        while (name[n] && name[n] == env_cache[i].name[n]) {
            ++n;
        }
        if (!name[n] && !env_cache[i].name[n]) {
            return env_cache[i].value;
        }
    }
    return (void*)0;
}

static int environment_set(const char* name, const char* value, int remove) {
    kos_env_entry entry = { { 0 }, { 0 } };
    u32 n = 0;
    while (name[n] && n + 1 < KOS_ENV_NAME) {
        entry.name[n] = name[n];
        ++n;
    }
    if (name[n]) {
        return -3;
    }
    n = 0;
    while (value[n] && n + 1 < KOS_ENV_VALUE) {
        entry.value[n] = value[n];
        ++n;
    }
    if (value[n]) {
        return -3;
    }
    return syscall(KOS_SYS_ENV_SET, (u32)&entry, remove, 0, 0);
}

int setenv(const char* name, const char* value) {
    return environment_set(name, value, 0);
}

int unsetenv(const char* name) {
    return environment_set(name, "", 1);
}

int open(const char* path, u32 flags) {
    return syscall(KOS_SYS_OPEN, (u32)path, flags, 0, 0);
}

int close(int fd) {
    return syscall(KOS_SYS_CLOSE, fd, 0, 0, 0);
}

int read(int fd, void* buffer, u32 size) {
    return syscall(KOS_SYS_READ, fd, (u32)buffer, size, 0);
}

int write(int fd, const void* buffer, u32 size) {
    return syscall(KOS_SYS_WRITE, fd, (u32)buffer, size, 0);
}

int dup2(int source, int destination) {
    return syscall(KOS_SYS_DUP2, source, destination, 0, 0);
}

int pipe(int pair[2]) {
    return syscall(KOS_SYS_PIPE, (u32)pair, 0, 0, 0);
}

int seek(int fd, u32 offset) {
    return syscall(KOS_SYS_SEEK, fd, offset, 0, 0);
}

int write_all(int fd, const void* buffer, u32 size) {
    u32 offset = 0;
    while (offset < size) {
        u32 chunk = size - offset;
        if (chunk > 4096) {
            chunk = 4096;
        }
        int result = write(fd, (const char*)buffer + offset, chunk);
        if (result <= 0) {
            return result < 0 ? result : -2;
        }
        offset += result;
    }
    return offset;
}

/* ---------------------------------------------------------------------------
 * Small freestanding libc. Every routine is bounded and has no implicit
 * allocation, so it is safe in ring3 programs linked against runtime.o only.
 * ------------------------------------------------------------------------- */

/* Freestanding compiler-generated aggregate copies may call these symbols. */
void* memcpy(void* destination, const void* source, u32 size) {
    unsigned char* out = destination;
    const unsigned char* in = source;
    for (u32 i = 0; i < size; ++i) {
        out[i] = in[i];
    }
    return destination;
}

void* memmove(void* destination, const void* source, u32 size) {
    unsigned char* out = destination;
    const unsigned char* in = source;
    if (out == in || !size) {
        return destination;
    }
    if (out < in) {
        for (u32 i = 0; i < size; ++i) {
            out[i] = in[i];
        }
    } else {
        for (u32 i = size; i; --i) {
            out[i - 1] = in[i - 1];
        }
    }
    return destination;
}

void* memset(void* destination, int value, u32 size) {
    unsigned char* out = destination;
    for (u32 i = 0; i < size; ++i) {
        out[i] = (unsigned char)value;
    }
    return destination;
}

int memcmp(const void* a, const void* b, u32 size) {
    const unsigned char* left = a;
    const unsigned char* right = b;
    for (u32 i = 0; i < size; ++i) {
        if (left[i] != right[i]) {
            return (int)left[i] - (int)right[i];
        }
    }
    return 0;
}

u32 strlen(const char* text) {
    u32 n = 0;
    while (text[n]) {
        ++n;
    }
    return n;
}

u32 strnlen(const char* text, u32 limit) {
    u32 n = 0;
    while (n < limit && text[n]) {
        ++n;
    }
    return n;
}

int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char* a, const char* b, u32 limit) {
    for (u32 i = 0; i < limit; ++i) {
        if (a[i] != b[i] || !a[i]) {
            return (unsigned char)a[i] - (unsigned char)b[i];
        }
    }
    return 0;
}

static int ascii_lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

int strcasecmp(const char* a, const char* b) {
    while (*a && ascii_lower((unsigned char)*a) == ascii_lower((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return ascii_lower((unsigned char)*a) - ascii_lower((unsigned char)*b);
}

char* strcpy(char* destination, const char* source) {
    char* out = destination;
    while ((*out++ = *source++)) {
    }
    return destination;
}

char* strncpy(char* destination, const char* source, u32 limit) {
    u32 n = 0;
    while (n < limit && source[n]) {
        destination[n] = source[n];
        ++n;
    }
    while (n < limit) {
        destination[n++] = 0;
    }
    return destination;
}

const char* strchr(const char* text, int wanted) {
    for (const char* p = text;; ++p) {
        if (*p == wanted) {
            return p;
        }
        if (!*p) {
            return (const char*)0;
        }
    }
}

const char* strrchr(const char* text, int wanted) {
    const char* last = (const char*)0;
    for (const char* p = text; *p; ++p) {
        if (*p == wanted) {
            last = p;
        }
    }
    return last;
}

int atoi(const char* text) {
    int sign = 1, value = 0;
    while (*text == ' ' || *text == '\t') {
        ++text;
    }
    if (*text == '-') {
        sign = -1;
        ++text;
    } else if (*text == '+') {
        ++text;
    }
    while (*text >= '0' && *text <= '9') {
        value = value * 10 + (*text++ - '0');
    }
    return value * sign;
}

int is_digit(int c) {
    return c >= '0' && c <= '9';
}
int is_alpha(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
int is_space(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}
int to_upper(int c) {
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}
int to_lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

/* GCC's varargs on i386: 4-byte slots, no register save area with -m32. */
typedef char* kos_va_list;
#define KOS_VA_START(ap, last) (ap = (kos_va_list)&last + sizeof(last))
#define KOS_VA_ARG(ap, type) (*(type*)((ap += sizeof(type)) - sizeof(type)))
#define KOS_VA_END(ap) (ap = (kos_va_list)0)

static u32 format_unsigned(char* out, u32 value, u32 base, int upper) {
    static const char digits[] = "0123456789abcdef";
    char reverse[32];
    u32 n = 0;
    do {
        u32 d = value % base;
        reverse[n++] = upper && d >= 10 ? (char)(d - 10 + 'A') : digits[d];
        value /= base;
    } while (value && n < sizeof(reverse));
    for (u32 i = 0; i < n; ++i) {
        out[i] = reverse[n - 1 - i];
    }
    return n;
}

/* Bounded snprintf: %s %c %d %i %u %x %X %p %%, optional 0/- width and %lu.
 * Truncates safely and always NUL-terminates when capacity > 0. */
int snprintf(char* out, u32 capacity, const char* fmt, ...) {
    if (!out || !capacity) {
        return 0;
    }
    kos_va_list args;
    KOS_VA_START(args, fmt);
    u32 used = 0;
    int sign, left, zero, converted = 0;
    u32 width = 0;
    const char* p = fmt;
    while (*p && used + 1 < capacity) {
        if (*p != '%') {
            out[used++] = *p++;
            continue;
        }
        ++p;
        if (*p == '%') {
            out[used++] = '%';
            ++p;
            continue;
        }
        left = zero = 0;
        width = 0;
        if (*p == '-') {
            left = 1;
            ++p;
        }
        if (*p == '0') {
            zero = 1;
            ++p;
        }
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p++ - '0');
        }
        if (*p == 'l') {
            ++p; /* long and int are both 32-bit here */
        }
        char temporary[32];
        u32 length = 0;
        sign = 0;
        switch (*p) {
            case 's': {
                const char* text = KOS_VA_ARG(args, const char*);
                if (!text) {
                    text = "(null)";
                }
                {
                    u32 text_length = strnlen(text, capacity - used - 1);
                    for (u32 i = 0; i < text_length; ++i) {
                        out[used + i] = text[i];
                    }
                    used += text_length;
                }
                /* Numeric padding/emission below must not run for %s — the
                 * bytes are already copied and `temporary` is unused here. */
                length = 0;
                break;
            }
            case 'c': {
                char c = (char)KOS_VA_ARG(args, int);
                out[used++] = c;
                break;
            }
            case 'd':
            case 'i': {
                int value = KOS_VA_ARG(args, int);
                if (value < 0) {
                    sign = 1;
                    value = -value;
                }
                length = format_unsigned(temporary, (u32)value, 10, 0);
                break;
            }
            case 'u':
                length = format_unsigned(temporary, KOS_VA_ARG(args, u32), 10, 0);
                break;
            case 'x':
                length = format_unsigned(temporary, KOS_VA_ARG(args, u32), 16, 0);
                break;
            case 'X':
                length = format_unsigned(temporary, KOS_VA_ARG(args, u32), 16, 1);
                break;
            case 'p': {
                u32 value = (u32)KOS_VA_ARG(args, const void*);
                out[used++] = '0';
                out[used++] = 'x';
                length = format_unsigned(temporary, value, 16, 0);
                break;
            }
            default:
                out[used++] = *p;
                break;
        }
        if (length) {
            u32 padding = width > length ? width - length : 0;
            if (!left && zero) {
                if (sign && used + 1 < capacity) {
                    out[used++] = '-';
                }
                while (padding-- && used + 1 < capacity) {
                    out[used++] = '0';
                }
            } else if (!left) {
                while (padding-- && used + 1 < capacity) {
                    out[used++] = ' ';
                }
                if (sign && used + 1 < capacity) {
                    out[used++] = '-';
                }
            } else if (sign && used + 1 < capacity) {
                out[used++] = '-';
            }
            for (u32 i = 0; i < length && used + 1 < capacity; ++i) {
                out[used++] = temporary[i];
            }
            if (left) {
                while (padding-- && used + 1 < capacity) {
                    out[used++] = ' ';
                }
            }
        }
        ++converted;
        if (*p) {
            ++p;
        }
    }
    out[used] = 0;
    KOS_VA_END(args);
    (void)converted;
    return (int)used;
}

int spawn(const char* path, int argc, char** argv) {
    return syscall(13, (u32)path, argc, (u32)argv, 0);
}

int wait(int pid) {
    return syscall(14, pid, 0, 0, 0);
}

int getpid(void) {
    return syscall(15, 0, 0, 0, 0);
}

int syscall(u32 number, u32 a, u32 b, u32 c, u32 d) {
    int result;
    __asm__ volatile("int $0x80"
                     : "=a"(result)
                     : "a"(number), "b"(a), "c"(b), "d"(c), "S"(d)
                     : "memory", "cc");
    return result;
}

typedef struct block {
    u32 size;
    struct block* next;
    u32 available, padding;
} block_t;

static block_t* blocks;

void* malloc(u32 size) {
    if (!size || size > 16 * 1024 * 1024 - 32) {
        return (void*)0;
    }
    size = (size + 15) & ~15u;
    for (block_t* b = blocks; b; b = b->next) {
        if (!b->available || b->size < size) {
            continue;
        }
        if (b->size >= size + sizeof(*b) + 16) {
            block_t* rest = (block_t*)((char*)(b + 1) + size);
            *rest = (block_t){ b->size - size - sizeof(*b), b->next, 1, 0 };
            b->next = rest;
            b->size = size;
        }
        b->available = 0;
        return b + 1;
    }
    u32 bytes = (size + sizeof(block_t) + 4095) & ~4095u;
    block_t* b = (block_t*)syscall(5, bytes, 0, 0, 0);
    if (!b) {
        return (void*)0;
    }
    *b = (block_t){ bytes - sizeof(*b), (void*)0, 1, 0 };
    if (!blocks) {
        blocks = b;
    } else {
        block_t* last = blocks;
        while (last->next) {
            last = last->next;
        }
        last->next = b;
    }
    return malloc(size);
}

void free(void* pointer) {
    if (!pointer) {
        return;
    }
    for (block_t* b = blocks; b; b = b->next) {
        if ((void*)(b + 1) == pointer) {
            b->available = 1;
            break;
        }
    }
    for (block_t* b = blocks; b && b->next;) {
        block_t* n = b->next;
        if (b->available && n->available && (char*)(b + 1) + b->size == (char*)n) {
            b->size += sizeof(*n) + n->size;
            b->next = n->next;
        } else {
            b = n;
        }
    }
}

int read_stdin(void* buffer, u32 capacity) {
    return syscall(6, (u32)buffer, capacity, 0, 0);
}
