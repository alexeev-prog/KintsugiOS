#ifndef KERNEL_DRIVERS_ATAPI_H
#define KERNEL_DRIVERS_ATAPI_H

#include "../kklibc/ctypes.h"

/* Minimal ATAPI PIO reader for a CD-ROM on the secondary IDE channel.
 * Only READ(10) is implemented; no DMA, interrupts or audio commands. */
int atapi_init(void);
int atapi_present(void);
int atapi_read_block(u32 lba, void* buffer);

#endif
