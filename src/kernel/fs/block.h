#ifndef FS_BLOCK_H
#define FS_BLOCK_H

#include "../kklibc/ctypes.h"

#define FS_BLOCK_SIZE 512u

int block_read(u32 sector, void* buffer);
int block_write(u32 sector, const void* buffer);
int block_sync(void);
void block_invalidate(void);
/* Translate partition-relative sectors in one place; all filesystems stay
 * unaware of disk layout. count == 0 means the whole disk. */
int block_set_partition(u32 start_lba, u32 sector_count);
void block_partition(u32* start_lba, u32* sector_count);

#endif
