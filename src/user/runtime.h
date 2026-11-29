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
/* Blocking line input, includes newline, returns 0 on Ctrl+D. No trailing NUL. */
int read_stdin(void* buffer, u32 capacity);
/* spawn returns PID or negative error; wait returns child's exit status. */
int spawn(const char* path, int argc, char** argv);
int wait(int pid);
int getpid(void);
#endif
