#include "mem.h"

/* Fast memory primitives. These run on every filesystem read, ELF load and
 * window blit, so a byte-at-a-time loop here taxed the whole system: `rep
 * stosl` / `rep movsl` move four bytes per iteration in hardware, and the
 * word path is only taken when both pointers share an alignment. */

void* memset(void* s, int c, unsigned int n) {
    unsigned char* p = (unsigned char*)s;
    unsigned int value = (unsigned char)c;
    value |= value << 8;
    value |= value << 16;
    while (n && ((u32)p & 3u)) {
        *p++ = (unsigned char)c;
        --n;
    }
    u32 words = n >> 2;
    if (words) {
        __asm__ volatile("rep stosl" : "+D"(p), "+c"(words) : "a"(value) : "memory");
    }
    n &= 3;
    while (n--) {
        *p++ = (unsigned char)c;
    }
    return s;
}

void* memcpy(void* dest, const void* src, unsigned int n) {
    unsigned char* d = (unsigned char*)dest;
    const unsigned char* s = (const unsigned char*)src;
    if ((((u32)d ^ (u32)s) & 3u) == 0) {
        while (n && ((u32)d & 3u)) {
            *d++ = *s++;
            --n;
        }
        u32 words = n >> 2;
        if (words) {
            __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(words) : : "memory");
        }
        n &= 3;
    }
    while (n--) {
        *d++ = *s++;
    }
    return dest;
}

void memory_copy(u8* source, u8* dest, int nbytes) {
    if (nbytes > 0) {
        memcpy(dest, source, (u32)nbytes);
    }
}

void memory_set(u8* dest, u8 val, u32 len) {
    memset(dest, val, len);
}

void u32memory_set(u32* dest, u32 val, u32 len) {
    u32* temp = (u32*)dest;
    if (len) {
        __asm__ volatile("rep stosl" : "+D"(temp), "+c"(len) : "a"(val) : "memory");
    }
}
