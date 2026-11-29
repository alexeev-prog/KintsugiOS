#include "mbr.h"

#include "../drivers/ata_pio.h"
#include "../kernel/log.h"
#include "block.h"

typedef struct {
    u8 status;
    u8 chs_start[3];
    u8 type;
    u8 chs_end[3];
    u32 lba;
    u32 sectors;
} __attribute__((packed)) mbr_entry_t;

typedef struct {
    u8 bootstrap[440];
    u32 disk_id;
    u16 reserved;
    mbr_entry_t entries[4];
    u16 magic;
} __attribute__((packed)) mbr_t;

static int score_type(u8 type) {
    if (type == 0x83u) {
        return 4; /* Linux / ext2 */
    }
    if (type == 0x01u || type == 0x0cu || type == 0x0bu) {
        return 3; /* FAT12/16/32 */
    }
    if (type == 0x07u) {
        return 2; /* NTFS/exFAT */
    }
    if (type && type != 0x05u && type != 0x0fu && type != 0xeeu) {
        return 1;
    }
    return 0;
}

int mbr_detect_and_select(void) {
    mbr_t mbr;
    if (ata_pio_read_sectors(ATA_MASTER, 0, 1, (u16*)&mbr)) {
        return 0;
    }
    if (mbr.magic != 0xaa55u) {
        return 0; /* superfloppy: existing whole-disk path stays unchanged */
    }
    int best = -1, best_score = 0;
    for (int i = 0; i < 4; ++i) {
        const mbr_entry_t* e = &mbr.entries[i];
        int score = score_type(e->type);
        if (!score || !e->sectors || !e->lba) {
            continue;
        }
        if ((unsigned long long)e->lba + e->sectors > ata_disks[0].size) {
            continue;
        }
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best < 0) {
        return 0;
    }
    const mbr_entry_t* e = &mbr.entries[best];
    if (block_set_partition(e->lba, e->sectors)) {
        return 0;
    }
    log_event(
        "INFO",
        "mbr",
        "partition %u type 0x%x at LBA %u (%u sectors)",
        (unsigned)best + 1,
        (unsigned)e->type,
        e->lba,
        e->sectors);
    return 1;
}
