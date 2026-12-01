#include "gptw.h"
static void put32(UINT8 *p, UINT32 v) { for (int i = 0; i < 4; ++i) p[i] = (UINT8)(v >> (8 * i)); }
static void put64(UINT8 *p, UINT64 v) { for (int i = 0; i < 8; ++i) p[i] = (UINT8)(v >> (8 * i)); }
static int all_zero(const UINT8 *p, UINT32 n) { for (UINT32 i = 0; i < n; ++i) if (p[i]) return 0; return 1; }
static void header(UINT8 *h, UINT64 my, UINT64 other, UINT64 total, const UINT8 *disk_guid, UINT64 entries_lba, UINT32 entries_crc) {
    for (UINT32 i = 0; i < CALDERA_SECTOR_BYTES; ++i) h[i] = 0;
    h[0] = 'E'; h[1] = 'F'; h[2] = 'I'; h[3] = ' '; h[4] = 'P'; h[5] = 'A'; h[6] = 'R'; h[7] = 'T';
    put32(h + 8, 0x00010000u); put32(h + 12, 92); put64(h + 24, my); put64(h + 32, other); put64(h + 40, 34); put64(h + 48, total - 34);
    for (int i = 0; i < 16; ++i) h[56 + i] = disk_guid[i];
    put64(h + 72, entries_lba); put32(h + 80, 128); put32(h + 84, 128); put32(h + 88, entries_crc);
    put32(h + 16, caldera_crc32(h, 92));                                   /* the CRC covers the header with its own field zero: it is still zero here */
}
int caldera_gpt_format(const caldera_blockdev *dev, const UINT8 disk_guid[16], const caldera_gpt_partition *parts, UINT32 count, UINT8 *scratch) {
    if (!dev || !dev->write || !disk_guid || !parts || !scratch || count < 1 || count > CALDERA_GPT_MAX_PARTITIONS) return GPTW_E_ARG;
    UINT64 total = dev->sectors;
    if (total < 34 + 34 + 1) return GPTW_E_RANGE;
    if (all_zero(disk_guid, 16)) return GPTW_E_ARG;
    for (UINT32 i = 0; i < count; ++i) {
        const caldera_gpt_partition *p = &parts[i];
        if (all_zero(p->type_guid, 16) || all_zero(p->unique_guid, 16)) return GPTW_E_ARG;
        if (p->first_lba < 34 || p->last_lba < p->first_lba || p->last_lba > total - 34) return GPTW_E_RANGE;
        for (UINT32 j = 0; j < i; ++j) if (p->first_lba <= parts[j].last_lba && parts[j].first_lba <= p->last_lba) return GPTW_E_OVERLAP;
        UINT32 n = 0; while (p->name[n]) ++n;
        if (n > 36) return GPTW_E_ARG;
        for (UINT32 k = 0; k < n; ++k) if ((UINT8)p->name[k] < 0x20 || (UINT8)p->name[k] > 0x7E) return GPTW_E_ARG;
    }
    for (UINT32 i = 0; i < CALDERA_GPTW_SCRATCH; ++i) scratch[i] = 0;
    for (UINT32 i = 0; i < count; ++i) {
        UINT8 *e = scratch + (UINT64)i * 128; const caldera_gpt_partition *p = &parts[i];
        for (int k = 0; k < 16; ++k) { e[k] = p->type_guid[k]; e[16 + k] = p->unique_guid[k]; }
        put64(e + 32, p->first_lba); put64(e + 40, p->last_lba); put64(e + 48, p->attributes);
        for (UINT32 k = 0; p->name[k]; ++k) e[56 + 2 * k] = (UINT8)p->name[k];              /* UTF-16LE of ASCII */
    }
    UINT32 crc = caldera_crc32(scratch, CALDERA_GPTW_SCRATCH);
    UINT8 sec[CALDERA_SECTOR_BYTES];
    UINT64 backup_entries = total - 1 - 32;
    if (caldera_blockdev_write(dev, backup_entries, 32, scratch) != 0) return GPTW_E_IO;
    header(sec, total - 1, 1, total, disk_guid, backup_entries, crc);
    if (caldera_blockdev_write(dev, total - 1, 1, sec) != 0) return GPTW_E_IO;
    if (caldera_blockdev_write(dev, 2, 32, scratch) != 0) return GPTW_E_IO;
    header(sec, 1, total - 1, total, disk_guid, 2, crc);
    if (caldera_blockdev_write(dev, 1, 1, sec) != 0) return GPTW_E_IO;
    for (UINT32 i = 0; i < CALDERA_SECTOR_BYTES; ++i) sec[i] = 0;                                  /* the protective MBR: one partition of type 0xEE covering the disk */
    sec[446] = 0; sec[447] = 0; sec[448] = 2; sec[449] = 0; sec[450] = 0xEE; sec[451] = 0xFF; sec[452] = 0xFF; sec[453] = 0xFF;
    put32(sec + 454, 1); put32(sec + 458, total - 1 > 0xFFFFFFFFull ? 0xFFFFFFFFu : (UINT32)(total - 1));
    sec[510] = 0x55; sec[511] = 0xAA;
    if (caldera_blockdev_write(dev, 0, 1, sec) != 0) return GPTW_E_IO;
    return GPTW_OK;
}
