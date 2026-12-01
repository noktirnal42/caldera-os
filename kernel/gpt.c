#include "gpt.h"

UINT32 caldera_crc32(const void *data, UINT64 length) {
    const UINT8 *p = data;
    UINT32 crc = 0xFFFFFFFFu;
    for (UINT64 i = 0; i < length; ++i) {
        crc ^= p[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static UINT32 le32(const UINT8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (UINT32)p[3] << 24; }
static UINT64 le64(const UINT8 *p) { return le32(p) | (UINT64)le32(p + 4) << 32; }

/* Validate one header at `lba` and parse its entries. */
static int parse(const caldera_blockdev *dev, UINT64 lba, UINT64 expect_other, caldera_gpt *out) {
    UINT8 sec[CALDERA_SECTOR_BYTES];
    if (caldera_blockdev_read(dev, lba, 1, sec) != 0) return GPT_E_IO;
    static const UINT8 sig[8] = { 'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T' };
    for (int i = 0; i < 8; ++i) if (sec[i] != sig[i]) return GPT_E_NOT_GPT;
    UINT32 hsize = le32(sec + 12), crc = le32(sec + 16);
    if (hsize < 92 || hsize > CALDERA_SECTOR_BYTES || le32(sec + 8) != 0x00010000u) return GPT_E_CORRUPT;
    UINT8 copy[CALDERA_SECTOR_BYTES];
    for (UINT32 i = 0; i < hsize; ++i) copy[i] = sec[i];
    copy[16] = copy[17] = copy[18] = copy[19] = 0;
    if (caldera_crc32(copy, hsize) != crc) return GPT_E_CORRUPT;
    UINT64 my = le64(sec + 24), other = le64(sec + 32), first_usable = le64(sec + 40), last_usable = le64(sec + 48);
    UINT64 entries_lba = le64(sec + 72);
    UINT32 n = le32(sec + 80), esize = le32(sec + 84), entries_crc = le32(sec + 88);
    if (my != lba || other != expect_other || first_usable > last_usable || last_usable >= dev->sectors) return GPT_E_CORRUPT;
    if (n == 0 || n > 4096 || esize < 128 || esize > 4096 || (esize & (esize - 1))) return GPT_E_CORRUPT;
    UINT64 array_bytes = (UINT64)n * esize, array_sectors = (array_bytes + 511) / 512;
    if (entries_lba >= dev->sectors || array_sectors > dev->sectors - entries_lba) return GPT_E_CORRUPT;
    /* CRC over the whole array, streamed one sector at a time. */
    UINT32 c = 0xFFFFFFFFu;
    UINT32 count = 0;
    out->count = 0;
    for (UINT64 s = 0; s < array_sectors; ++s) {
        UINT8 buf[CALDERA_SECTOR_BYTES];
        if (caldera_blockdev_read(dev, entries_lba + s, 1, buf) != 0) return GPT_E_IO;
        UINT64 remaining = array_bytes - s * 512, valid = remaining < 512 ? remaining : 512;
        for (UINT64 i = 0; i < valid; ++i) {
            c ^= buf[i];
            for (int b = 0; b < 8; ++b) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
        if (esize > 512) continue;                                    /* entries larger than a sector: only the CRC is checked */
        for (UINT64 off = 0; off + esize <= valid; off += esize) {
            const UINT8 *e = buf + off;
            int empty = 1;
            for (int i = 0; i < 16; ++i) if (e[i]) empty = 0;
            if (empty) continue;
            if (count >= CALDERA_GPT_MAX_PARTITIONS) return GPT_E_CORRUPT;
            caldera_gpt_partition *p = &out->parts[count];
            for (int i = 0; i < 16; ++i) { p->type_guid[i] = e[i]; p->unique_guid[i] = e[16 + i]; }
            p->first_lba = le64(e + 32); p->last_lba = le64(e + 40); p->attributes = le64(e + 48);
            for (int i = 0; i < 36; ++i) { UINT32 u = e[56 + 2 * i] | e[57 + 2 * i] << 8; p->name[i] = u == 0 ? 0 : (u < 128 ? (char)u : '?'); if (!u) { for (int k = i; k < 36; ++k) p->name[k] = 0; break; } }
            p->name[36] = 0;
            if (p->first_lba < first_usable || p->last_lba > last_usable || p->first_lba > p->last_lba) return GPT_E_CORRUPT;
            for (UINT32 k = 0; k < count; ++k)                         /* partitions may not overlap */
                if (p->first_lba <= out->parts[k].last_lba && out->parts[k].first_lba <= p->last_lba) return GPT_E_CORRUPT;
            ++count;
        }
    }
    if (~c != entries_crc) return GPT_E_CORRUPT;
    out->count = count;
    return GPT_OK;
}

int caldera_gpt_read(const caldera_blockdev *dev, caldera_gpt *out) {
    if (!dev || !out || dev->sectors < 68) return GPT_E_ARG;
    UINT8 mbr[CALDERA_SECTOR_BYTES];
    if (caldera_blockdev_read(dev, 0, 1, mbr) != 0) return GPT_E_IO;
    out->count = 0; out->used_backup = 0;
    if (mbr[510] != 0x55 || mbr[511] != 0xAA || mbr[450] != 0xEE) return GPT_E_NOT_GPT;   /* needs a protective MBR */
    int r = parse(dev, 1, dev->sectors - 1, out);
    if (r == GPT_OK) return GPT_OK;
    if (r == GPT_E_IO) return r;
    int rb = parse(dev, dev->sectors - 1, 1, out);                                          /* damaged primary: try the backup */
    if (rb == GPT_OK) { out->used_backup = 1; return GPT_OK; }
    return r == GPT_E_NOT_GPT && rb == GPT_E_NOT_GPT ? GPT_E_NOT_GPT : GPT_E_CORRUPT;
}

static int is_esp(const caldera_gpt_partition *p) {
    static const UINT8 ESP[16] = { 0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B };   /* C12A7328-F81F-11D2-BA4B-00A0C93EC93B as stored */
    for (int i = 0; i < 16; ++i) if (p->type_guid[i] != ESP[i]) return 0;
    return 1;
}
int caldera_gpt_esp_index(const caldera_gpt *g) { if (!g || !g->count) return -1; for (UINT32 i = 0; i < g->count; ++i) if (is_esp(&g->parts[i])) return (int)i; return 0; }
int caldera_gpt_system_index(const caldera_gpt *g) { if (!g || !g->count) return -1; for (UINT32 i = 0; i < g->count; ++i) if (!is_esp(&g->parts[i])) return (int)i; return 0; }
