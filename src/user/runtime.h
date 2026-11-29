#ifndef USER_RUNTIME_H
#define USER_RUNTIME_H
#include "envabi.h"
const char* getenv(const char* name);
int setenv(const char* name, const char* value);
int unsetenv(const char* name);
#include "fsabi.h"
#include "ioabi.h"
int ftruncate(int fd, unsigned int size);
unsigned int kos_rtc(void);
int fstat(int fd, kos_stat* stat);
int sync(void);
int kill(int pid);
int kill_sig(int pid, int signal);
const char* kos_error(int error);
int open(const char* path, unsigned int flags);
int close(int fd);
int read(int fd, void* buffer, unsigned int size);
int write(int fd, const void* buffer, unsigned int size);
int dup2(int source, int destination);
int pipe(int pair[2]);
int seek(int fd, unsigned int offset);
int write_all(int fd, const void* buffer, unsigned int size);
typedef unsigned int u32;
int syscall(u32 number, u32 a, u32 b, u32 c, u32 d);

/* Small freestanding libc (linked into every userspace ELF via runtime.o).
 * All string operations are bounded; snprintf always NUL-terminates. */
void* memcpy(void* destination, const void* source, u32 size);
void* memmove(void* destination, const void* source, u32 size);
void* memset(void* destination, int value, u32 size);
int memcmp(const void* a, const void* b, u32 size);
u32 strlen(const char* text);
u32 strnlen(const char* text, u32 limit);
int strcmp(const char* a, const char* b);
int strncmp(const char* a, const char* b, u32 limit);
int strcasecmp(const char* a, const char* b);
char* strcpy(char* destination, const char* source);
char* strncpy(char* destination, const char* source, u32 limit);
const char* strchr(const char* text, int wanted);
const char* strrchr(const char* text, int wanted);
int atoi(const char* text);
int is_digit(int c), is_alpha(int c), is_space(int c);
int to_upper(int c), to_lower(int c);
int snprintf(char* out, u32 capacity, const char* fmt, ...);

void* malloc(u32 size);
void free(void* pointer);

/* ---- POSIX-shaped additions -------------------------------------------
 * errno is set by the stdio helpers; the raw syscall wrappers keep their
 * negative-return convention so existing code keeps working. */
extern int errno;
const char* strerror(int error);
long strtol(const char* text, char** end, int base);
int abs(int value);
long labs(long value);
void* calloc(u32 count, u32 size);
void* realloc(void* pointer, u32 size);
void qsort(void* base, u32 count, u32 size, int (*compare)(const void*, const void*));
void* bsearch(
    const void* key, const void* base, u32 count, u32 size, int (*compare)(const void*, const void*));
char* strstr(const char* haystack, const char* needle);
char* strdup(const char* text);
int getppid(void);
unsigned sleep(unsigned seconds);

/* Minimal stdio: buffered reads, unbuffered writes. */
typedef struct kos_file FILE;
FILE* fopen(const char* path, const char* mode);
int fclose(FILE* file);
u32 fread(void* buffer, u32 size, u32 count, FILE* file);
u32 fwrite(const void* buffer, u32 size, u32 count, FILE* file);
char* fgets(char* text, int size, FILE* file);
int fputs(const char* text, FILE* file);
int fputc(int character, FILE* file);
int fgetc(FILE* file);
int feof(FILE* file);
int ferror(FILE* file);
int fflush(FILE* file);
/* Directory stream (opendir/readdir/closedir). */
typedef struct kos_dir DIR;

typedef struct {
    char d_name[256];
    unsigned char d_type; /* 4 = directory, 8 = regular file */
    unsigned size;
} kos_dirent_t;

DIR* opendir(const char* path);
int closedir(DIR* directory);
kos_dirent_t* readdir(DIR* directory);
int fseek(FILE* file, long offset, int origin);
long ftell(FILE* file);
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
/* Blocking line input, includes newline, returns 0 on Ctrl+D. No trailing NUL. */
int read_stdin(void* buffer, u32 capacity);
/* spawn returns PID or negative error; wait returns child's exit status. */
int spawn(const char* path, int argc, char** argv);
int wait(int pid);
int getpid(void);
#endif
