#include "iso9660.h"

#include "../drivers/ata_pio.h"
#include "../drivers/atapi.h"
#include "../kernel/log.h"
#include "../kklibc/stdlib.h"
#include "../mm/heap.h"
#include "vfs.h"

#define ISO_BLOCK 2048u
#define ISO_PVD_LBA 16u

typedef struct {
    u32 extent;
    u32 size;
    int directory;
    u32 mtime; /* Rock Ridge TF, 0 when the image has no timestamps */
    char name[256];
} iso_node_t;

static int mounted;
static int joliet_active;
static u32 root_extent, root_size, volume_blocks;
static u8* block_buffer;

static int iso_raw_blocks(u32 lba, u32 count) {
    if (!block_buffer || !count || count > 8) {
        return 0;
    }
    if (atapi_present()) {
        for (u32 i = 0; i < count; ++i) {
            if (atapi_read_block(lba + i, block_buffer + i * ISO_BLOCK)) {
                return 0;
            }
        }
        return 1;
    }
    return ata_pio_read_sectors(ATA_SLAVE, lba * 4, count * 4, (u16*)block_buffer) == 0;
}

static int iso_read_blocks(u32 lba, u32 count) {
    if (!mounted || !count || lba + count > volume_blocks) {
        return 0;
    }
    return iso_raw_blocks(lba, count);
}

static u32 le32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void trim_name(char* out, u32 size) {
    while (size && out[size - 1] == ' ') {
        --size;
    }
    if (size > 2 && out[size - 2] == ';' && out[size - 1] >= '0') {
        size -= 2;
    }
    out[size] = 0;
}

static int name_equal_ci(const char* a, const char* b) {
    while (*a && *b) {
        char ca = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char cb = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (ca != cb) {
            return 0;
        }
        ++a;
        ++b;
    }
    return !*a && !*b;
}

/* UCS-2 (Joliet) -> UTF-8. Surrogate pairs are combined into a 4-byte
 * sequence; invalid lone surrogates become U+FFFD. Bounded to 4 bytes. */
static u32 ucs2_to_utf8(u32 code, char* out) {
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xc0 | (code >> 6));
        out[1] = (char)(0x80 | (code & 0x3f));
        return 2;
    }
    if (code < 0x10000) {
        out[0] = (char)(0xe0 | (code >> 12));
        out[1] = (char)(0x80 | ((code >> 6) & 0x3f));
        out[2] = (char)(0x80 | (code & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | (code >> 18));
    out[1] = (char)(0x80 | ((code >> 12) & 0x3f));
    out[2] = (char)(0x80 | ((code >> 6) & 0x3f));
    out[3] = (char)(0x80 | (code & 0x3f));
    return 4;
}

/* Decode a 7-byte Rock Ridge TF timestamp (YYYYMMDDHHMMSShh, UTC) into a
 * POSIX-ish Unix seconds value. Deliberately small: no timezone tables. */
static u32 rr_timestamp(const u8* p) {
    u32 year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    for (u32 i = 0; i < 4; ++i) {
        year = year * 10 + (p[i] - '0');
    }
    month = (p[4] - '0') * 10 + (p[5] - '0');
    day = (p[6] - '0') * 10 + (p[7] - '0');
    hour = (p[8] - '0') * 10 + (p[9] - '0');
    minute = (p[10] - '0') * 10 + (p[11] - '0');
    second = (p[12] - '0') * 10 + (p[13] - '0');
    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31) {
        return 0;
    }
    /* Days from epoch via the standard civil-date algorithm, O(1). */
    u32 era = year / 400, yoe = year - era * 400;
    u32 doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    u32 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + doe - 719468) * 86400 + hour * 3600 + minute * 60 + second;
}

static int parse_record(const u8* record, u32 remaining, iso_node_t* node) {
    u32 length = record[0];
    if (length < 34 || length > remaining) {
        return 0;
    }
    node->extent = le32(record + 2);
    node->size = le32(record + 10);
    node->directory = !!(record[25] & 2);
    u32 name_len = record[32];
    u32 cap = name_len > 255 ? 255 : name_len;
    u32 n = 0;
    if (joliet_active) {
        /* UCS-2BE -> UTF-8, including surrogate pairs. */
        for (u32 i = 0; i + 1 < name_len && n < sizeof(node->name) - 4; i += 2) {
            u32 cp = ((u32)record[33 + i] << 8) | record[34 + i];
            if (cp >= 0xd800 && cp <= 0xdbff && i + 3 < name_len) {
                u32 low = ((u32)record[35 + i] << 8) | record[36 + i];
                if (low >= 0xdc00 && low <= 0xdfff) {
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    i += 2;
                } else {
                    cp = 0xfffd;
                }
            } else if (cp >= 0xdc00 && cp <= 0xdfff) {
                cp = 0xfffd;
            }
            n += ucs2_to_utf8(cp, node->name + n);
        }
    } else {
        for (u32 i = 0; i < cap && n < sizeof(node->name) - 1; ++i) {
            node->name[n++] = (char)record[33 + i];
        }
    }
    node->name[n] = 0;
    if (name_len == 1 && (node->name[0] == 0 || node->name[0] == 1)) {
        trim_name(node->name, 0);
    } else {
        trim_name(node->name, n);
    }
    node->mtime = 0;
    /* Rock Ridge system-use area: NM may continue across several entries
     * (flags bit 0), TF supplies timestamps and PX supplies POSIX mode. */
    u32 sua = 33 + name_len;
    if (sua & 1u) {
        ++sua;
    }
    u32 name_used = 0;
    while (sua + 4 <= length) {
        u16 signature = ((u16)record[sua] << 8) | record[sua + 1];
        u8 entry_len = record[sua + 2];
        if (entry_len < 4 || sua + entry_len > length) {
            break;
        }
        if (signature == 0x4e4du) { /* "NM" */
            u32 pos = sua + 5;
            while (pos < sua + entry_len && name_used + 1 < sizeof(node->name)) {
                char c = (char)record[pos++];
                if (!c) {
                    break;
                }
                node->name[name_used++] = c;
            }
            node->name[name_used] = 0;
            if (!(record[sua + 4] & 1u)) { /* CONTINUE clear */
                break;
            }
        } else if (signature == 0x5446u && entry_len >= 8) { /* "TF" */
            u8 flags = record[sua + 4];
            u32 pos = sua + 5;
            u32 creation = 0, modified = 0;
            if ((flags & 1) && pos + 7 <= sua + entry_len) {
                creation = rr_timestamp(record + pos);
                pos += 7;
            }
            if ((flags & 2) && pos + 7 <= sua + entry_len) {
                modified = rr_timestamp(record + pos);
            }
            node->mtime = modified ? modified : creation;
        } else if (signature == 0x5058u && entry_len >= 9) { /* "PX" */
            /* Mode is little-endian at +5; bit 14 marks a directory. */
            u32 mode = le32(record + sua + 5);
            if (mode & 0x4000u) {
                node->directory = 1;
            }
        }
        sua += entry_len;
    }
    return 1;
}

/* Lookup one path component inside a directory extent. */
static int find_child(const iso_node_t* dir, const char* name, iso_node_t* out) {
    if (!dir->directory) {
        return 0;
    }
    for (u32 offset = 0; offset < dir->size;) {
        u32 block = offset / ISO_BLOCK;
        u32 within = offset % ISO_BLOCK;
        if (!iso_read_blocks(dir->extent + block, 1)) {
            return 0;
        }
        while (within < ISO_BLOCK && offset < dir->size) {
            const u8* record = block_buffer + within;
            if (!record[0]) {
                within = ISO_BLOCK - (within % ISO_BLOCK);
                offset += within - (offset % ISO_BLOCK);
                continue;
            }
            iso_node_t node;
            if (!parse_record(record, ISO_BLOCK - within, &node)) {
                return 0;
            }
            if (name_equal_ci(node.name, name)) {
                *out = node;
                return 1;
            }
            within += record[0];
            offset += record[0];
        }
    }
    return 0;
}

static int iso_lookup(const char* path, iso_node_t* out) {
    iso_node_t node = { .extent = root_extent, .size = root_size, .directory = 1, .name = "" };
    if (!path || !*path || path[0] != '/') {
        return 0;
    }
    const char* p = path + 1;
    while (*p) {
        const char* end = p;
        while (*end && *end != '/') {
            ++end;
        }
        char component[256];
        u32 n = 0;
        while (p < end && n + 1 < sizeof(component)) {
            component[n++] = *p++;
        }
        component[n] = 0;
        if (n && !find_child(&node, component, &node)) {
            return 0;
        }
        p = *end ? end + 1 : end;
    }
    *out = node;
    return 1;
}

int iso9660_init(void) {
    if (mounted) {
        return 1;
    }
    /* The CD lives on the secondary IDE channel; ata_disks[] only describes
     * the primary channel, so asking it made ISO mode silently inactive. */
    if (!atapi_media_ready()) {
        return 0;
    }
    block_buffer = kmalloc(ISO_BLOCK * 4);
    if (!block_buffer) {
        return 0;
    }
    u32 pvd_root_extent = 0, pvd_root_size = 0, pvd_blocks = 0;
    u32 joliet_root_extent = 0, joliet_root_size = 0;
    int have_pvd = 0, have_joliet = 0;
    u32 failures = 0;
    for (u32 lba = ISO_PVD_LBA; lba < ISO_PVD_LBA + 48; ++lba) {
        if (iso_raw_blocks(lba, 1) == 0) {
            /* A disc that stops answering will not recover inside this scan;
             * bailing out avoids dozens of timeouts on a failing drive. */
            if (++failures > 4) {
                break;
            }
            log_event("DEBUG", "iso9660", "read failed at lba %u", lba);
            continue;
        }
        failures = 0;
        const u8* desc = block_buffer;
        if (desc[0] == 255) {
            break;
        }
        if (desc[1] != 'C' || desc[2] != 'D' || desc[3] != '0' || desc[4] != '0' || desc[6] != 1) {
            continue;
        }
        /* Logical block size is both-endian *16-bit* at offset 128: reading
         * it as 32-bit picked up the byte-swapped copy too (0x00080800) and
         * every valid descriptor was rejected. */
        if ((u32)(desc[128] | (desc[129] << 8)) != ISO_BLOCK) {
            continue;
        }
        if (!have_pvd && desc[0] == 1) {
            const u8* root = desc + 156;
            if (root[0] >= 34) {
                pvd_root_extent = le32(root + 2);
                pvd_root_size = le32(root + 10);
                pvd_blocks = le32(desc + 80);
                have_pvd = 1;
            }
        } else if (desc[0] == 2 && desc[88] == '%' && (desc[89] == '/' || desc[89] == '@')) {
            const u8* root = desc + 156;
            if (root[0] >= 34) {
                joliet_root_extent = le32(root + 2);
                joliet_root_size = le32(root + 10);
                pvd_blocks = le32(desc + 80);
                have_joliet = 1;
            }
        }
    }
    if (!have_pvd && !have_joliet) {
        kfree(block_buffer);
        block_buffer = 0;
        return 0;
    }
    /* ATAPI devices have no ata_disks[] entry; skip the raw ATA bound. */
    if (!atapi_present() && (!pvd_blocks || pvd_blocks > ata_disks[1].size / 4)) {
        kfree(block_buffer);
        block_buffer = 0;
        return 0;
    }
    joliet_active = have_joliet;
    volume_blocks = pvd_blocks;
    root_extent = have_joliet ? joliet_root_extent : pvd_root_extent;
    root_size = have_joliet ? joliet_root_size : pvd_root_size;
    mounted = 1;
    log_event(
        "INFO",
        "iso9660",
        "mounted %u blocks at /cd (%s)",
        volume_blocks,
        have_joliet ? "Joliet" : "Level 1");
    return 1;
}

int iso9660_mounted(void) {
    return mounted;
}

int iso9660_stat(const char* path, kos_stat* stat) {
    iso_node_t node;
    if (!mounted || !stat || !iso_lookup(path, &node)) {
        return VFS_ENOENT;
    }
    stat->size = node.size;
    stat->directory = node.directory;
    stat->readonly = 1;
    stat->mtime = node.mtime;
    return 0;
}

int iso9660_read(const char* path, u32 offset, void* buffer, u32 capacity) {
    iso_node_t node;
    if (!mounted || !buffer || !iso_lookup(path, &node) || node.directory || offset >= node.size) {
        return VFS_ENOENT;
    }
    u32 available = node.size - offset;
    if (capacity > available) {
        capacity = available;
    }
    u32 done = 0;
    while (done < capacity) {
        u32 block = (offset + done) / ISO_BLOCK;
        u32 within = (offset + done) % ISO_BLOCK;
        if (!iso_read_blocks(node.extent + block, 1)) {
            break;
        }
        u32 chunk = ISO_BLOCK - within;
        if (chunk > capacity - done) {
            chunk = capacity - done;
        }
        memcpy((u8*)buffer + done, block_buffer + within, chunk);
        done += chunk;
    }
    return (int)done;
}

int iso9660_readdir(const char* path, u32* cursor, kos_long_dirent* entry) {
    iso_node_t node;
    if (!mounted || !cursor || !entry || !iso_lookup(path, &node) || !node.directory) {
        return VFS_ENOENT;
    }
    while (*cursor < node.size) {
        u32 block = *cursor / ISO_BLOCK;
        u32 within = *cursor % ISO_BLOCK;
        if (!iso_read_blocks(node.extent + block, 1)) {
            return VFS_EIO;
        }
        if (!block_buffer[within]) {
            u32 skip = ISO_BLOCK - (within % ISO_BLOCK);
            if (!skip) {
                skip = ISO_BLOCK;
            }
            *cursor += skip;
            continue;
        }
        iso_node_t child;
        if (!parse_record(block_buffer + within, ISO_BLOCK - within, &child)) {
            return VFS_EIO;
        }
        *cursor += block_buffer[within];
        if (!child.name[0] || child.name[0] == 1 || !child.name[0]) {
            continue;
        }
        u32 n = 0;
        while (child.name[n] && n + 1 < sizeof(entry->name)) {
            entry->name[n] = child.name[n];
            ++n;
        }
        entry->name[n] = 0;
        entry->stat.size = child.size;
        entry->stat.directory = child.directory;
        entry->stat.readonly = 1;
        return 0;
    }
    return 0; /* end of directory */
}
