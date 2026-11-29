#include "runtime.h"

#include "../shared/signal.h"
#include "desktopabi.h"
#include "errors.h"
#include "sysabi.h"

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
    while ((*out++ = *source++)) {}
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
#define KOS_VA_START(ap, last) (ap = (kos_va_list) & last + sizeof(last))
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

/* ---- POSIX-shaped libc ------------------------------------------------
 * errno follows POSIX (positive numbers); the syscall wrappers keep their
 * negative return codes so existing callers are unaffected. */

int errno;

const char* strerror(int error) {
    if (error == 0) {
        return "Success";
    }
    if (error > 0) {
        return kos_error_text(-error);
    }
    return kos_error_text(error);
}

static int digit_value(int c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 10;
    }
    return -1;
}

long strtol(const char* text, char** end, int base) {
    if (!text) {
        errno = 22;
        if (end) {
            *end = 0;
        }
        return 0;
    }
    const char* p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        ++p;
    }
    int sign = 1;
    if (*p == '+' || *p == '-') {
        if (*p == '-') {
            sign = -1;
        }
        ++p;
    }
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    } else if (base == 0) {
        base = (*p == '0') ? 8 : 10;
    }
    if (base < 2 || base > 36) {
        errno = 22;
        if (end) {
            *end = (char*)text;
        }
        return 0;
    }
    long value = 0;
    int any = 0;
    for (;;) {
        int d = digit_value((unsigned char)*p);
        if (d < 0 || d >= base) {
            break;
        }
        value = value * base + d;
        ++p;
        any = 1;
    }
    if (!any) {
        errno = 22;
        if (end) {
            *end = (char*)text;
        }
        return 0;
    }
    if (end) {
        *end = (char*)p;
    }
    return sign * value;
}

int abs(int value) {
    return value < 0 ? -value : value;
}

long labs(long value) {
    return value < 0 ? -value : value;
}

void* calloc(u32 count, u32 size) {
    if (!count || !size || count > 0xffffffffu / size) {
        errno = 12;
        return 0;
    }
    u32 bytes = count * size;
    void* memory = malloc(bytes);
    if (memory) {
        memset(memory, 0, bytes);
    } else {
        errno = 12;
    }
    return memory;
}

/* Size of an allocated block, or 0 when the pointer is not from malloc.
 * realloc needs it to avoid reading past the old block. */
static u32 block_capacity(void* pointer) {
    for (block_t* b = blocks; b; b = b->next) {
        if ((void*)(b + 1) == pointer) {
            return b->size;
        }
    }
    return 0;
}

void* realloc(void* pointer, u32 size) {
    if (!pointer) {
        return malloc(size);
    }
    if (!size) {
        free(pointer);
        return 0;
    }
    u32 old_size = block_capacity(pointer);
    void* next = malloc(size);
    if (!next) {
        errno = 12;
        return 0;
    }
    u32 copied = old_size < size ? old_size : size;
    memcpy(next, pointer, copied);
    free(pointer);
    return next;
}

static void swap_bytes(unsigned char* a, unsigned char* b, u32 size) {
    for (u32 i = 0; i < size; ++i) {
        unsigned char t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}

void qsort(void* base, u32 count, u32 size, int (*compare)(const void*, const void*)) {
    if (!base || !compare || size == 0 || count < 2) {
        return;
    }
    unsigned char* a = base;
    /* Shell sort: no recursion, no scratch allocation, O(n log^2 n) worst
     * case, which is plenty for the small tables used in userspace. */
    for (u32 gap = count / 2; gap > 0; gap /= 2) {
        for (u32 i = gap; i < count; ++i) {
            for (u32 j = i; j >= gap; j -= gap) {
                unsigned char* left = a + (j - gap) * size;
                unsigned char* right = a + j * size;
                if (compare(left, right) <= 0) {
                    break;
                }
                swap_bytes(left, right, size);
            }
        }
    }
}

void* bsearch(
    const void* key, const void* base, u32 count, u32 size, int (*compare)(const void*, const void*)) {
    if (!key || !base || !compare || size == 0) {
        return 0;
    }
    const unsigned char* a = base;
    u32 low = 0, high = count;
    while (low < high) {
        u32 mid = low + (high - low) / 2;
        int order = compare(key, a + mid * size);
        if (order == 0) {
            return (void*)(a + mid * size);
        }
        if (order < 0) {
            high = mid;
        } else {
            low = mid + 1;
        }
    }
    return 0;
}

char* strstr(const char* haystack, const char* needle) {
    if (!haystack || !needle) {
        return 0;
    }
    if (!*needle) {
        return (char*)haystack;
    }
    for (const char* p = haystack; *p; ++p) {
        const char* a = p;
        const char* b = needle;
        while (*a && *b && *a == *b) {
            ++a;
            ++b;
        }
        if (!*b) {
            return (char*)p;
        }
    }
    return 0;
}

char* strdup(const char* text) {
    if (!text) {
        return 0;
    }
    u32 n = strlen(text) + 1;
    char* copy = malloc(n);
    if (!copy) {
        errno = 12;
        return 0;
    }
    memcpy(copy, text, n);
    return copy;
}

int getppid(void) {
    kos_process_info list[32];
    int count = syscall(16, (u32)list, 32, 0, 0);
    int self = getpid();
    for (int i = 0; i < count && i < 32; ++i) {
        if ((int)list[i].pid == self) {
            return (int)list[i].parent;
        }
    }
    return 0;
}

unsigned sleep(unsigned seconds) {
    unsigned left = seconds;
    while (left) {
        unsigned slice = left > 1 ? 1 : left;
        syscall(KOS_SYS_SLEEP, slice * 1000u, 0, 0, 0);
        left -= slice;
    }
    return 0;
}

/* ---- stdio ------------------------------------------------------------ */

struct kos_file {
    int fd;
    int eof;
    int error;
    long logical;
    unsigned offset, length;
    unsigned char buffer[256];
};

FILE* fopen(const char* path, const char* mode) {
    if (!path || !mode) {
        errno = 22;
        return 0;
    }
    int plus = 0;
    for (const char* p = mode; *p; ++p) {
        if (*p == '+') {
            plus = 1;
        }
    }
    int flags;
    if (mode[0] == 'r') {
        flags = KOS_O_READ | (plus ? KOS_O_WRITE : 0);
    } else if (mode[0] == 'w') {
        flags = KOS_O_WRITE | KOS_O_CREATE | KOS_O_TRUNC | (plus ? KOS_O_READ : 0);
    } else if (mode[0] == 'a') {
        flags = KOS_O_WRITE | KOS_O_CREATE | KOS_O_APPEND | (plus ? KOS_O_READ : 0);
    } else {
        errno = 22;
        return 0;
    }
    int fd = open(path, (unsigned)flags);
    if (fd < 0) {
        errno = -fd;
        return 0;
    }
    FILE* file = malloc(sizeof(FILE));
    if (!file) {
        close(fd);
        errno = 12;
        return 0;
    }
    memset(file, 0, sizeof(*file));
    file->fd = fd;
    return file;
}

int fclose(FILE* file) {
    if (!file) {
        errno = 9;
        return -1;
    }
    int result = close(file->fd);
    free(file);
    return result < 0 ? -1 : 0;
}

u32 fread(void* buffer, u32 size, u32 count, FILE* file) {
    if (!buffer || !file || !size || !count) {
        return 0;
    }
    u32 total = size * count;
    u32 got = 0;
    unsigned char* out = buffer;
    while (got < total) {
        if (file->offset >= file->length) {
            int n = read(file->fd, file->buffer, sizeof(file->buffer));
            if (n < 0) {
                file->error = 1;
                errno = -n;
                break;
            }
            if (n == 0) {
                file->eof = 1;
                break;
            }
            file->length = (unsigned)n;
            file->offset = 0;
        }
        u32 chunk = file->length - file->offset;
        if (chunk > total - got) {
            chunk = total - got;
        }
        memcpy(out + got, file->buffer + file->offset, chunk);
        file->offset += chunk;
        file->logical += (long)chunk;
        got += chunk;
    }
    return got / size;
}

u32 fwrite(const void* buffer, u32 size, u32 count, FILE* file) {
    if (!buffer || !file || !size || !count) {
        return 0;
    }
    u32 total = size * count;
    if (write_all(file->fd, buffer, total) < 0) {
        file->error = 1;
        errno = 5;
        return 0;
    }
    return count;
}

int fgetc(FILE* file) {
    unsigned char c;
    if (fread(&c, 1, 1, file) != 1) {
        return -1;
    }
    return c;
}

int fputc(int character, FILE* file) {
    unsigned char c = (unsigned char)character;
    if (!file || write_all(file->fd, &c, 1) < 0) {
        if (file) {
            file->error = 1;
        }
        errno = 5;
        return -1;
    }
    ++file->logical;
    return c;
}

char* fgets(char* text, int size, FILE* file) {
    if (!text || size < 1 || !file) {
        errno = 22;
        return 0;
    }
    int n = 0;
    while (n < size - 1) {
        int c = fgetc(file);
        if (c < 0) {
            break;
        }
        text[n++] = (char)c;
        if (c == '\n') {
            break;
        }
    }
    text[n] = 0;
    return n ? text : 0;
}

int fputs(const char* text, FILE* file) {
    if (!text || !file) {
        errno = 22;
        return -1;
    }
    u32 n = strlen(text);
    if (write_all(file->fd, text, n) < 0) {
        file->error = 1;
        errno = 5;
        return -1;
    }
    file->logical += (long)n;
    return 0;
}

int feof(FILE* file) {
    return file ? file->eof : 1;
}

int ferror(FILE* file) {
    return file ? file->error : 1;
}

int fflush(FILE* file) {
    (void)file; /* writes are unbuffered */
    return 0;
}

int fseek(FILE* file, long offset, int origin) {
    if (!file) {
        errno = 9;
        return -1;
    }
    long target = offset;
    if (origin == SEEK_CUR) {
        target = file->logical + offset;
    } else if (origin == SEEK_END) {
        kos_stat info;
        if (fstat(file->fd, &info) < 0) {
            errno = 2;
            return -1;
        }
        target = (long)info.size + offset;
    } else if (origin != SEEK_SET) {
        errno = 22;
        return -1;
    }
    if (target < 0) {
        errno = 22;
        return -1;
    }
    int result = seek(file->fd, (unsigned)target);
    if (result < 0) {
        errno = -result;
        return -1;
    }
    file->logical = target;
    file->offset = file->length = 0;
    file->eof = 0;
    return 0;
}

long ftell(FILE* file) {
    return file ? file->logical : -1;
}

/* ---- directory streams ------------------------------------------------- */

struct kos_dir {
    char path[256];
    unsigned offset;
    kos_dirent_t entry;
};

DIR* opendir(const char* path) {
    if (!path) {
        errno = 22;
        return 0;
    }
    DIR* directory = malloc(sizeof(DIR));
    if (!directory) {
        errno = 12;
        return 0;
    }
    memset(directory, 0, sizeof(*directory));
    u32 n = strlen(path);
    if (n + 1 > sizeof(directory->path)) {
        free(directory);
        errno = 36;
        return 0;
    }
    memcpy(directory->path, path, n + 1);
    return directory;
}

int closedir(DIR* directory) {
    if (!directory) {
        errno = 9;
        return -1;
    }
    free(directory);
    return 0;
}

kos_dirent_t* readdir(DIR* directory) {
    if (!directory) {
        errno = 9;
        return 0;
    }
    kos_long_dirent record;
    int result =
        syscall(KOS_SYS_READDIR_LONG, (u32)directory->path, (u32)&directory->offset, (u32)&record, 0);
    if (result <= 0) {
        if (result < 0) {
            errno = -result;
        }
        return 0;
    }
    u32 i = 0;
    while (record.name[i] && i + 1 < sizeof(directory->entry.d_name)) {
        directory->entry.d_name[i] = record.name[i];
        ++i;
    }
    directory->entry.d_name[i] = 0;
    directory->entry.d_type = record.stat.directory ? 4 : 8;
    directory->entry.size = record.stat.size;
    return &directory->entry;
}
