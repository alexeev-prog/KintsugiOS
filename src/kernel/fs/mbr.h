#ifndef KERNEL_FS_MBR_H
#define KERNEL_FS_MBR_H

#include "../kklibc/ctypes.h"

/* Master Boot Record partition discovery. Read-only and deliberately small:
 * one primary table, no EBR chain, no GPT. The selected partition is applied
 * to the block layer so existing filesystem drivers need no changes. */
int mbr_detect_and_select(void);

#endif
