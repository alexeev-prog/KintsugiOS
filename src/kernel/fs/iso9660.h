#ifndef KERNEL_FS_ISO9660_H
#define KERNEL_FS_ISO9660_H

#include "../../user/fsabi.h"
#include "../kklibc/ctypes.h"

/* Minimal read-only ISO9660 (Level 1) reader for a raw IDE data disk.
 * The image is mounted at /cd through the KFS3 pseudo layer; no ATAPI driver
 * is required. Only upper-case 8.3 names are supported (no Joliet/RRIP). */
int iso9660_init(void);
int iso9660_mounted(void);
int iso9660_stat(const char* path, kos_stat* stat);
int iso9660_read(const char* path, u32 offset, void* buffer, u32 capacity);
int iso9660_readdir(const char* path, u32* cursor, kos_long_dirent* entry);

#endif
