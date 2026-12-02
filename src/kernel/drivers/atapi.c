#include "atapi.h"

#include "../fs/block.h"
#include "../kernel/log.h"
#include "../kklibc/kklibc.h"
#include "../mm/heap.h"
#include "../mm/memory.h"
#include "lowlevel_io.h"
#include "pci.h"

#define ATA_SECONDARY_DATA 0x170u
#define ATA_SECONDARY_FEATURES 0x171u
#define ATA_SECONDARY_ERROR 0x171u
#define ATA_SECONDARY_SECCNT 0x172u
#define ATA_SECONDARY_LBALO 0x173u
#define ATA_SECONDARY_LBAMID 0x174u
#define ATA_SECONDARY_LBAHI 0x175u
#define ATA_SECONDARY_DRIVE 0x176u
#define ATA_SECONDARY_STATUS 0x177u
#define ATA_SECONDARY_CMD 0x177u
#define ATA_SECONDARY_CONTROL 0x376u

#define ATAPI_CDB_SIZE 12u
#define ATAPI_BLOCK_SIZE 2048u

#define BM_CMD 0x00u
#define BM_STATUS 0x02u
#define BM_PRDT 0x04u

static int atapi_ready;
static u8 atapi_drive = 0xa0u; /* secondary master */

/* Bus-master IDE (PCI class 01/01, BAR4). The primary channel owns the first
 * eight bytes of the window, the secondary channel the next eight. */
static u16 bm_secondary;
static u32 prd_physical, buffer_physical;
static int dma_ready;
static u8* dma_buffer;
static u32 dma_reads, dma_failures;
static int atapi_media;

static int test_unit_ready(void);

typedef struct {
    u32 address;
    u16 count;
    u16 flags;
} __attribute__((packed)) prd_entry;

static prd_entry* prd;

static void ata_delay(void) {
    /* Four dummy status reads: 400 ns on real hardware. */
    port_byte_in(ATA_SECONDARY_STATUS);
    port_byte_in(ATA_SECONDARY_STATUS);
    port_byte_in(ATA_SECONDARY_STATUS);
    port_byte_in(ATA_SECONDARY_STATUS);
}

static int wait_not_busy(void) {
    for (u32 i = 0; i < 2000000; ++i) {
        u8 status = port_byte_in(ATA_SECONDARY_STATUS);
        if (!(status & 0x80)) {
            return status;
        }
    }
    return 0;
}

static int wait_drq(void) {
    for (u32 i = 0; i < 2000000; ++i) {
        u8 status = port_byte_in(ATA_SECONDARY_STATUS);
        if (status & 0x01) {
            return 0;
        }
        if ((status & 0x08) && !(status & 0x80)) {
            return 1;
        }
    }
    return 0;
}

/* A PACKET device answers the signature before any command is issued; the old
 * probe sent IDENTIFY DEVICE (0xEC), which ATAPI answers with ABRT, so the
 * drive was never detected and every ISO read silently failed. */
static u16 identify_scratch[256];

/* Detect a PACKET device by issuing IDENTIFY PACKET DEVICE (0xA1) and waiting
 * for the DRQ data phase. The signature registers alone are not reliable on
 * every controller, and the previous probe used IDENTIFY DEVICE (0xEC), which
 * an ATAPI drive rejects with ABRT. */
static int probe(u8 drive) {
    port_byte_out(ATA_SECONDARY_DRIVE, drive);
    ata_delay();
    port_byte_out(ATA_SECONDARY_CONTROL, 0x02);
    wait_not_busy();
    port_byte_out(ATA_SECONDARY_CMD, 0xa1); /* IDENTIFY PACKET DEVICE */
    for (u32 i = 0; i < 2000000; ++i) {
        u8 status = port_byte_in(ATA_SECONDARY_STATUS);
        if (status & 0x01) {
            return 0; /* ABRT/ERR: not an ATAPI device */
        }
        if ((status & 0x08) && !(status & 0x80)) {
            insw(ATA_SECONDARY_DATA, identify_scratch, 256);
            /* Word 0 must advertise the packet command set, and the CHS
             * geometry fields of an ATAPI device are zero. A floating bus
             * otherwise produced a false positive on machines without a CD. */
            u16 config = identify_scratch[0];
            if ((config & 0xc000u) != 0x8000u || config == 0xffffu) {
                return 0;
            }
            if (identify_scratch[1] != 0 || identify_scratch[3] != 0 || identify_scratch[6] != 0) {
                return 0;
            }
            return 1;
        }
    }
    return 0;
}

int atapi_init(void) {
    port_byte_out(ATA_SECONDARY_CONTROL, 0x02); /* nIEN: polling only */
    static const u8 drives[2] = { 0xa0u, 0xb0u };
    for (int i = 0; i < 2; ++i) {
        if (probe(drives[i])) {
            atapi_drive = drives[i];
            atapi_ready = 1;
            break;
        }
    }
    if (!atapi_ready) {
        return 0;
    }
    wait_not_busy();
    atapi_media = test_unit_ready();
    log_event("INFO", "atapi", "packet device detected (drive=%x, media=%d)", atapi_drive, atapi_media);

    /* Enable a DMA transfer mode (multiword DMA mode 2 when offered). Failure
     * is not fatal: reads fall back to PIO. */
    kos_pci_device list[16];
    int count = pci_scan(list, 16);
    for (int i = 0; i < count; ++i) {
        /* class_code is laid out as class<<16 | subclass<<8 | prog-if. */
        if ((list[i].class_code & 0xffff00u) != 0x010100u) {
            continue;
        }
        u32 bar = list[i].bar[4];
        if (!(bar & 1u) || !(bar & ~3u)) {
            continue;
        }
        bm_secondary = (u16)((bar & ~3u) + 8u);
        pci_enable_bus_master(&list[i]);
        break;
    }
    if (bm_secondary) {
        prd = (prd_entry*)kmalloc_aligned(16, 16);
        dma_buffer = (u8*)kmalloc_aligned(ATAPI_BLOCK_SIZE, 4096);
        if (prd && dma_buffer) {
            prd_physical = vmm_translate((u32)prd);
            buffer_physical = vmm_translate((u32)dma_buffer);
            if (prd_physical && buffer_physical) {
                prd->address = buffer_physical;
                prd->count = ATAPI_BLOCK_SIZE;
                prd->flags = 0x8000u; /* EOT */
                dma_ready = 1;
            }
        }
        if (dma_ready) {
            port_byte_out(ATA_SECONDARY_DRIVE, atapi_drive);
            port_byte_out(ATA_SECONDARY_FEATURES, 0x22); /* multiword DMA mode 2 */
            port_byte_out(ATA_SECONDARY_SECCNT, 0x03); /* transfer-mode command */
            port_byte_out(ATA_SECONDARY_LBALO, 0);
            port_byte_out(ATA_SECONDARY_LBAMID, 0);
            port_byte_out(ATA_SECONDARY_LBAHI, 0);
            port_byte_out(ATA_SECONDARY_CMD, 0xef); /* SET FEATURES */
            wait_not_busy();
            log_event("INFO", "atapi", "bus-master DMA at %x", bm_secondary);
        }
    }
    return 1;
}

int atapi_present(void) {
    return atapi_ready;
}

int atapi_dma_enabled(void) {
    return dma_ready;
}

static void build_cdb(u8* cdb, u32 lba) {
    memset(cdb, 0, ATAPI_CDB_SIZE);
    cdb[0] = 0x28; /* READ(10) */
    cdb[2] = (u8)(lba >> 24);
    cdb[3] = (u8)(lba >> 16);
    cdb[4] = (u8)(lba >> 8);
    cdb[5] = (u8)lba;
    cdb[8] = 1; /* one block */
}

/* Issue PACKET and push the command bytes. The caller then chooses PIO or DMA
 * for the data phase. */
static int packet_issue(const u8* cdb, int dma) {
    port_byte_out(ATA_SECONDARY_DRIVE, atapi_drive);
    /* QEMU (and real controllers) take the DMA flag for this packet from the
     * FEATURES register at PACKET time: bit 0 set selects bus-master DMA. */
    port_byte_out(ATA_SECONDARY_FEATURES, dma ? 1 : 0);
    port_byte_out(ATA_SECONDARY_SECCNT, 0);
    port_byte_out(ATA_SECONDARY_LBALO, 0);
    port_byte_out(ATA_SECONDARY_LBAMID, 0);
    port_byte_out(ATA_SECONDARY_LBAHI, 0);
    port_byte_out(ATA_SECONDARY_LBAMID, (u8)(ATAPI_BLOCK_SIZE & 0xff));
    port_byte_out(ATA_SECONDARY_LBAHI, (u8)(ATAPI_BLOCK_SIZE >> 8));
    port_byte_out(ATA_SECONDARY_CMD, 0xa0); /* PACKET */
    if (!wait_drq()) {
        return -1;
    }
    /* The data port is little-endian: the first CDB byte is the low byte of
     * the first word. Writing it big-endian turned every command into an
     * invalid opcode and the drive answered with ABRT forever. */
    for (u32 i = 0; i < ATAPI_CDB_SIZE / 2; ++i) {
        port_word_out(ATA_SECONDARY_DATA, (u16)(cdb[i * 2] | (cdb[i * 2 + 1] << 8)));
    }
    return 0;
}

static int packet_start(u32 lba, int dma) {
    u8 cdb[ATAPI_CDB_SIZE];
    build_cdb(cdb, lba);
    return packet_issue(cdb, dma);
}

/* TEST UNIT READY with no data phase. An empty drive answers CHECK CONDITION,
 * so this is what tells "a CD-ROM is wired up" from "a disc is inside". */
static int test_unit_ready(void) {
    u8 cdb[ATAPI_CDB_SIZE];
    memset(cdb, 0, sizeof(cdb));
    if (packet_issue(cdb, 0)) {
        return 0;
    }
    int started = 0;
    for (u32 i = 0; i < 200000; ++i) {
        u8 status = port_byte_in(ATA_SECONDARY_STATUS);
        if (status & 0x80) {
            started = 1;
            continue;
        }
        if (!started && i < 10000) {
            continue; /* the drive may not have picked the packet up yet */
        }
        if (status & 0x01) {
            return 0; /* CHECK CONDITION: no medium */
        }
        if (status & 0x40) {
            return 1;
        }
    }
    return 0;
}

int atapi_media_ready(void) {
    if (!atapi_ready) {
        return 0;
    }
    if (!atapi_media) {
        atapi_media = test_unit_ready();
    }
    return atapi_media;
}

static int dma_read(u32 lba, void* buffer) {
    if (!dma_ready) {
        return -1;
    }
    if (packet_start(lba, 1)) {
        log_event(
            "DEBUG",
            "atapi",
            "dma packet failed: bm=%x st=%x dev=%x prd=%x",
            port_byte_in(bm_secondary + BM_STATUS),
            port_byte_in(ATA_SECONDARY_STATUS),
            port_byte_in(ATA_SECONDARY_ERROR),
            prd_physical);
        port_byte_out(bm_secondary + BM_CMD, 0x00);
        port_byte_out(bm_secondary + BM_STATUS, 0x06);
        return -1;
    }
    /* The device is now waiting for the DMA engine, which is armed only after
     * the command packet has been consumed. */
    port_byte_out(bm_secondary + BM_STATUS, 0x06); /* ack IRQ + error */
    port_dword_out(bm_secondary + BM_PRDT, prd_physical);
    port_byte_out(bm_secondary + BM_CMD, 0x03); /* start + interrupt enable */
    /* Completion is reported by the engine clearing the active bit. QEMU (and
     * some controllers) never raise the interrupt bit for this channel, so
     * waiting for it timed out after the data had already landed in memory. */
    u8 status = port_byte_in(bm_secondary + BM_STATUS);
    if (!(status & 0x01)) {
        ++dma_failures;
        port_byte_out(bm_secondary + BM_CMD, 0x00);
        port_byte_out(bm_secondary + BM_STATUS, 0x06);
        return -1;
    }
    for (u32 i = 0; i < 4000000; ++i) {
        status = port_byte_in(bm_secondary + BM_STATUS);
        if (!(status & 0x01)) {
            break;
        }
    }
    port_byte_out(bm_secondary + BM_CMD, 0x00);
    port_byte_out(bm_secondary + BM_STATUS, 0x06);
    if (status & 0x01) {
        log_event(
            "DEBUG",
            "atapi",
            "dma timeout: bm=%x dev=%x err=%x",
            status,
            port_byte_in(ATA_SECONDARY_STATUS),
            port_byte_in(ATA_SECONDARY_ERROR));
        ++dma_failures;
        return -1;
    }
    if (status & 0x02) {
        log_event(
            "DEBUG",
            "atapi",
            "dma error bit: bm=%x dev=%x err=%x",
            status,
            port_byte_in(ATA_SECONDARY_STATUS),
            port_byte_in(ATA_SECONDARY_ERROR));
        ++dma_failures;
        return -1;
    }
    if (port_byte_in(ATA_SECONDARY_STATUS) & 0x01) {
        ++dma_failures;
        return -1;
    }
    memcpy(buffer, dma_buffer, ATAPI_BLOCK_SIZE);
    ++dma_reads;
    return 0;
}

static int pio_read(u32 lba, void* buffer) {
    if (packet_start(lba, 0)) {
        return -1;
    }
    if (!wait_drq()) {
        return -1;
    }
    insw(ATA_SECONDARY_DATA, buffer, ATAPI_BLOCK_SIZE / 2);
    return 0;
}

int atapi_read_block(u32 lba, void* buffer) {
    if (!buffer || !atapi_media_ready()) {
        return -1;
    }
    if (dma_read(lba, buffer) == 0) {
        return 0;
    }
    return pio_read(lba, buffer);
}

u32 atapi_dma_reads(void) {
    return dma_reads;
}

u32 atapi_dma_failures(void) {
    return dma_failures;
}
