#ifndef KERNEL_DRIVERS_ATAPI_H
#define KERNEL_DRIVERS_ATAPI_H

#include "../kklibc/ctypes.h"

/* ATAPI CD-ROM reader on the secondary IDE channel: READ(10) over bus-master
 * DMA with a PIO fallback. No interrupts or audio commands. */
int atapi_init(void);
int atapi_present(void);
int atapi_media_ready(void);
int atapi_read_block(u32 lba, void* buffer);
int atapi_dma_enabled(void);
u32 atapi_dma_reads(void);
u32 atapi_dma_failures(void);

#endif
