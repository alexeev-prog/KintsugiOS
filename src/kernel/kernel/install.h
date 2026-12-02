#ifndef KERNEL_KERNEL_INSTALL_H
#define KERNEL_KERNEL_INSTALL_H

#include "../../user/desktopabi.h"
#include "../kklibc/ctypes.h"

/* The installer clones the running root filesystem onto the second ATA disk
 * and makes that disk bootable: the boot sector and kernel are written to the
 * first sectors, the filesystem image is copied to partition 1 (LBA 2048) and
 * an MBR entry describes it. This is a real install, not a file copy: the
 * target boots on its own without the floppy. */
#define KOS_INSTALL_PARTITION_START 2048u
#define KOS_INSTALL_CHUNK_SECTORS 64u

/* kos_install_info lives in desktopabi.h: user programs fill it in. */

int install_info(kos_install_info* out);
/* Write the boot sector followed by the kernel image at target LBA 0. */
int install_write_boot(const void* data, u32 size);
/* Copy `count` sectors of the root filesystem to the target partition. */
int install_clone(u32 offset, u32 count);
/* Sanity-check the installed filesystem (ext2 magic at partition start). */
int install_check(void);
/* Write the MBR partition entry that describes the cloned filesystem. */
int install_partition(void);

#endif
