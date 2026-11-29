#include "atapi.h"

#include "../kernel/log.h"
#include "lowlevel_io.h"

#define ATA_SECONDARY_DATA 0x170u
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

static int atapi_ready;
static u8 atapi_drive = 0xb0u; /* secondary master */

static int wait_not_busy(void) {
    for (u32 i = 0; i < 1000000; ++i) {
        u8 status = port_byte_in(ATA_SECONDARY_STATUS);
        if (!(status & 0x80)) {
            return status;
        }
    }
    return 0;
}

static int wait_drq(void) {
    for (u32 i = 0; i < 1000000; ++i) {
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

int atapi_init(void) {
    port_byte_out(ATA_SECONDARY_CONTROL, 0x02); /* nIEN: polling only */
    port_byte_out(ATA_SECONDARY_DRIVE, atapi_drive);
    port_byte_out(ATA_SECONDARY_SECCNT, 0);
    port_byte_out(ATA_SECONDARY_LBALO, 0);
    port_byte_out(ATA_SECONDARY_LBAMID, 0);
    port_byte_out(ATA_SECONDARY_LBAHI, 0);
    port_byte_out(ATA_SECONDARY_CMD, 0xec); /* IDENTIFY PACKET DEVICE */
    if (!wait_not_busy()) {
        return 0;
    }
    u16 mid = port_word_in(ATA_SECONDARY_LBAMID);
    u16 high = port_word_in(ATA_SECONDARY_LBAHI);
    if (mid != 0x14u || high != 0xebu) {
        return 0;
    }
    atapi_ready = 1;
    log_event("INFO", "atapi", "packet device detected on secondary master");
    return 1;
}

int atapi_present(void) {
    return atapi_ready;
}

int atapi_read_block(u32 lba, void* buffer) {
    if (!atapi_ready || !buffer) {
        return -1;
    }
    u8 cdb[ATAPI_CDB_SIZE] = { 0x28, 0,
                              (u8)(lba >> 24), (u8)(lba >> 16), (u8)(lba >> 8), (u8)lba,
                              0, 0, 1, 0, 0, 0 };
    port_byte_out(ATA_SECONDARY_DRIVE, atapi_drive);
    port_byte_out(ATA_SECONDARY_SECCNT, 0);
    port_byte_out(ATA_SECONDARY_LBALO, 0);
    port_byte_out(ATA_SECONDARY_LBAMID, 0);
    port_byte_out(ATA_SECONDARY_LBAHI, 0);
    port_byte_out(ATA_SECONDARY_SECCNT, 0);
    port_byte_out(ATA_SECONDARY_LBALO, 0);
    port_byte_out(ATA_SECONDARY_LBAMID, (u8)(ATAPI_BLOCK_SIZE & 0xff));
    port_byte_out(ATA_SECONDARY_LBAHI, (u8)(ATAPI_BLOCK_SIZE >> 8));
    port_byte_out(ATA_SECONDARY_CMD, 0xa0); /* PACKET */
    if (!wait_drq()) {
        return -1;
    }
    for (u32 i = 0; i < ATAPI_CDB_SIZE / 2; ++i) {
        port_word_out(ATA_SECONDARY_DATA, (u16)((cdb[i * 2] << 8) | cdb[i * 2 + 1]));
    }
    if (!wait_drq()) {
        return -1;
    }
    insw(ATA_SECONDARY_DATA, buffer, ATAPI_BLOCK_SIZE / 2);
    return 0;
}
