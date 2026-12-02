#include "install.h"

#include "../drivers/ata_pio.h"
#include "../fs/block.h"
#include "../kernel/log.h"
#include "../kklibc/kklibc.h"
#include "../mm/heap.h"

#define INSTALL_SECTOR 512u

static u32 source_start, source_count;
static u32 target_sectors;

static int resolve(void) {
    if (!ata_disks[1].size) {
        return -1; /* no primary-slave target */
    }
    target_sectors = ata_disks[1].size;
    u32 start = 0, count = 0;
    block_partition(&start, &count);
    if (!count) {
        /* Whole-disk filesystem: the live image runs from LBA 0. */
        count = ata_disks[0].size;
    }
    if (!count) {
        return -1;
    }
    source_start = start;
    source_count = count;
    if (source_count > target_sectors - KOS_INSTALL_PARTITION_START) {
        source_count = target_sectors - KOS_INSTALL_PARTITION_START;
    }
    return source_count ? 0 : -1;
}

int install_info(kos_install_info* out) {
    if (!out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->present = ata_disks[1].size ? 1 : 0;
    out->target_sectors = ata_disks[1].size;
    out->partition_start = KOS_INSTALL_PARTITION_START;
    u32 start = 0, count = 0;
    block_partition(&start, &count);
    if (!count) {
        count = ata_disks[0].size;
    }
    out->source_start = start;
    out->source_count = count;
    return 0;
}

int install_write_boot(const void* data, u32 size) {
    if (!data || !size || size > 2u * 1024u * 1024u || (size & (INSTALL_SECTOR - 1))) {
        return -1;
    }
    if (!ata_disks[1].size) {
        return -1;
    }
    const u8* bytes = (const u8*)data;
    u32 sectors = size / INSTALL_SECTOR;
    u32 lba = 0;
    while (sectors) {
        u32 chunk = sectors > KOS_INSTALL_CHUNK_SECTORS ? KOS_INSTALL_CHUNK_SECTORS : sectors;
        if (chunk > 255) {
            chunk = 255;
        }
        if (ata_pio_write_sectors(ATA_SLAVE, lba, (u8)chunk, (u16*)(bytes + lba * INSTALL_SECTOR))) {
            return -1;
        }
        lba += chunk;
        sectors -= chunk;
    }
    return 0;
}

int install_clone(u32 offset, u32 count) {
    log_event("DEBUG", "install", "clone entry offset=%u count=%u", offset, count);
    if (resolve()) {
        log_event("DEBUG", "install", "clone resolve failed");
        return -1;
    }
    log_event(
        "DEBUG",
        "install",
        "clone resolved source=%u count=%u target=%u",
        source_start,
        source_count,
        target_sectors);
    if (!count || count > KOS_INSTALL_CHUNK_SECTORS || offset >= source_count
        || count > source_count - offset) {
        log_event("DEBUG", "install", "clone range rejected");
        return -1;
    }
    /* Flush pending filesystem writes first: the clone reads raw sectors. */
    if (block_sync()) {
        log_event("DEBUG", "install", "clone block_sync failed");
        return -1;
    }
    log_event("DEBUG", "install", "clone synced");
    u16* buffer = (u16*)kmalloc(count * INSTALL_SECTOR);
    u16* check = (u16*)kmalloc(count * INSTALL_SECTOR);
    if (!buffer || !check) {
        if (buffer) {
            kfree(buffer);
        }
        if (check) {
            kfree(check);
        }
        log_event("DEBUG", "install", "clone buffers unavailable");
        return -1;
    }
    log_event("DEBUG", "install", "clone buffers ready");
    if ((offset % 4096u) == 0) {
        log_event("DEBUG", "install", "clone at %u/%u", offset, source_count);
    }
    int result = ata_pio_read_sectors(ATA_MASTER, source_start + offset, (u8)count, buffer);
    if (result) {
        log_event("DEBUG", "install", "clone read failed at %u rc=%d", offset, result);
    }
    if (!result) {
        result = ata_pio_write_sectors(ATA_SLAVE, KOS_INSTALL_PARTITION_START + offset, (u8)count, buffer);
        if (result) {
            log_event("DEBUG", "install", "clone write failed at %u rc=%d", offset, result);
        }
    }
    /* Read the just-written sectors back and compare with the captured source
     * bytes. The live root keeps changing (log and metadata writes), so a
     * separate verification pass against re-read source sectors could never
     * match; the copy is verified against what was actually copied. */
    if (!result) {
        result = ata_pio_read_sectors(ATA_SLAVE, KOS_INSTALL_PARTITION_START + offset, (u8)count, check);
        if (result) {
            log_event("DEBUG", "install", "clone verify read failed at %u rc=%d", offset, result);
        } else if (memcmp(buffer, check, count * INSTALL_SECTOR)) {
            u32 i = 0;
            while (i < count * INSTALL_SECTOR && ((u8*)buffer)[i] == check[i]) {
                ++i;
            }
            log_event(
                "DEBUG",
                "install",
                "clone verify mismatch at %u byte %u src=%x dst=%x",
                offset,
                i,
                ((u8*)buffer)[i],
                check[i]);
            result = -2;
        }
    }
    kfree(buffer);
    kfree(check);
    return result ? -1 : 0;
}

int install_check(void) {
    if (!ata_disks[1].size) {
        return -1;
    }
    /* The target partition must now start with an ext2 superblock: magic
     * 0xEF53 at byte 1024 + 56, matching what the kernel will mount. */
    u8* sectors = (u8*)kmalloc(4 * INSTALL_SECTOR);
    if (!sectors) {
        return -1;
    }
    int result = ata_pio_read_sectors(ATA_SLAVE, KOS_INSTALL_PARTITION_START, 4, (u16*)sectors);
    if (!result) {
        u32 magic_at = 1024u + 56u;
        if (sectors[magic_at] != 0x53 || sectors[magic_at + 1] != 0xef) {
            result = -2;
        }
    }
    kfree(sectors);
    return result ? -1 : 0;
}

int install_partition(void) {
    if (!ata_disks[1].size) {
        return -1;
    }
    if (resolve()) {
        return -1;
    }
    u8* sector = (u8*)kmalloc(INSTALL_SECTOR);
    if (!sector) {
        return -1;
    }
    if (ata_pio_read_sectors(ATA_SLAVE, 0, 1, (u16*)sector)) {
        kfree(sector);
        return -1;
    }
    /* The boot code lives in the first 446 bytes; rewrite only the table. */
    memset(sector + 446, 0, 64);
    u8* entry = sector + 446;
    entry[0] = 0x80; /* bootable */
    entry[1] = 0xfe;
    entry[2] = 0xff;
    entry[3] = 0xff;
    entry[4] = 0x83; /* Linux/ext2 partition type */
    entry[5] = 0xfe;
    entry[6] = 0xff;
    entry[7] = 0xff;
    entry[8] = (u8)KOS_INSTALL_PARTITION_START;
    entry[9] = (u8)(KOS_INSTALL_PARTITION_START >> 8);
    entry[10] = (u8)(KOS_INSTALL_PARTITION_START >> 16);
    entry[11] = (u8)(KOS_INSTALL_PARTITION_START >> 24);
    entry[12] = (u8)source_count;
    entry[13] = (u8)(source_count >> 8);
    entry[14] = (u8)(source_count >> 16);
    entry[15] = (u8)(source_count >> 24);
    sector[510] = 0x55;
    sector[511] = 0xaa;
    int result = ata_pio_write_sectors(ATA_SLAVE, 0, 1, (u16*)sector);
    if (!result) {
        /* Read the sector back: a silently dropped write here leaves the
         * target unbootable (no partition table at all). */
        u8* check = (u8*)kmalloc(INSTALL_SECTOR);
        if (check) {
            if (ata_pio_read_sectors(ATA_SLAVE, 0, 1, (u16*)check) || memcmp(check + 446, entry, 16)) {
                result = -1;
            }
            kfree(check);
        }
    }
    kfree(sector);
    if (!result) {
        log_event(
            "INFO",
            "install",
            "partition entry written: start=%u sectors=%u",
            KOS_INSTALL_PARTITION_START,
            source_count);
    }
    return result ? -1 : 0;
}
