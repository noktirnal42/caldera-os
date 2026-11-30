#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/gpt.h"

#define SECTORS 4096ULL
static UINT8 *disk;
static int rd(void *c, UINT64 s, UINT32 n, void *b) { (void)c; memcpy(b, disk + s * 512, (size_t)n * 512); return 0; }
static int wr(void *c, UINT64 s, UINT32 n, const void *b) { (void)c; memcpy(disk + s * 512, b, (size_t)n * 512); return 0; }
static int bad_read(void *c, UINT64 s, UINT32 n, void *b) { (void)c; (void)s; (void)n; (void)b; return -1; }
static caldera_blockdev dev = { 0, rd, wr, SECTORS };

static void put32(UINT8 *p, UINT32 v) { for (int i = 0; i < 4; ++i) p[i] = (UINT8)(v >> (8 * i)); }
static void put64(UINT8 *p, UINT64 v) { for (int i = 0; i < 8; ++i) p[i] = (UINT8)(v >> (8 * i)); }

/* Build a GPT like tools/make_gpt.py does, with a configurable list of partitions. */
static void build(int nparts, const UINT64 (*ranges)[2]) {
    memset(disk, 0, SECTORS * 512);
    UINT8 *mbr = disk; mbr[450] = 0xEE; mbr[510] = 0x55; mbr[511] = 0xAA;
    UINT8 entries[128 * 128]; memset(entries, 0, sizeof entries);
    for (int i = 0; i < nparts; ++i) {
        UINT8 *e = entries + i * 128;
        for (int k = 0; k < 16; ++k) { e[k] = (UINT8)(0xA0 + i); e[16 + k] = (UINT8)(i * 16 + k); }
        put64(e + 32, ranges[i][0]); put64(e + 40, ranges[i][1]);
        const char *nm = i == 0 ? "CALDERA ESP" : "data";
        for (int k = 0; nm[k]; ++k) e[56 + 2 * k] = (UINT8)nm[k];
    }
    UINT32 ecrc = caldera_crc32(entries, sizeof entries);
    UINT64 backup_entries = SECTORS - 1 - 32;
    for (int which = 0; which < 2; ++which) {
        UINT64 my = which ? SECTORS - 1 : 1, other = which ? 1 : SECTORS - 1, elba = which ? backup_entries : 2;
        UINT8 h[512]; memset(h, 0, sizeof h);
        memcpy(h, "EFI PART", 8); put32(h + 8, 0x00010000); put32(h + 12, 92);
        put64(h + 24, my); put64(h + 32, other); put64(h + 40, 34); put64(h + 48, SECTORS - 34);
        put64(h + 72, elba); put32(h + 80, 128); put32(h + 84, 128); put32(h + 88, ecrc);
        put32(h + 16, caldera_crc32(h, 92));
        memcpy(disk + my * 512, h, 512);
        memcpy(disk + elba * 512, entries, sizeof entries);
    }
}

int main(void) {
    disk = malloc(SECTORS * 512);
    caldera_gpt g;
    /* CRC32 known answers (the standard check value) */
    assert(caldera_crc32("123456789", 9) == 0xCBF43926u && caldera_crc32("", 0) == 0);

    static const UINT64 one[1][2] = {{2048, 4000}};
    build(1, one);
    assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.count == 1 && !g.used_backup);
    assert(g.parts[0].first_lba == 2048 && g.parts[0].last_lba == 4000 && !strcmp(g.parts[0].name, "CALDERA ESP") && g.parts[0].type_guid[0] == 0xA0);
    static const UINT64 two[2][2] = {{100, 999}, {1000, 3000}};
    build(2, two);
    assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.count == 2 && g.parts[1].first_lba == 1000 && !strcmp(g.parts[1].name, "data"));
    build(0, one);
    assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.count == 0);                          /* an empty table is valid */

    /* damage handling */
    build(2, two);
    disk[512 + 20] ^= 1;                                                                   /* primary header: bad CRC */
    assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.used_backup && g.count == 2);         /* falls back to the backup */
    build(2, two); disk[(SECTORS - 1) * 512 + 20] ^= 1;
    assert(caldera_gpt_read(&dev, &g) == GPT_OK && !g.used_backup);                        /* a bad backup is not needed */
    build(2, two); disk[512 + 20] ^= 1; disk[(SECTORS - 1) * 512 + 20] ^= 1;
    assert(caldera_gpt_read(&dev, &g) == GPT_E_CORRUPT);                                   /* both gone */
    build(2, two); disk[2 * 512 + 40] ^= 1;                                                /* primary entry array: bad CRC */
    assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.used_backup);
    build(2, two); disk[512 + 0] = 'X';                                                    /* primary signature */
    assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.used_backup);
    build(1, one); memset(disk, 0, 512);                                                   /* no protective MBR */
    assert(caldera_gpt_read(&dev, &g) == GPT_E_NOT_GPT);
    build(1, one); disk[450] = 0x0B;                                                       /* an MBR that is not protective */
    assert(caldera_gpt_read(&dev, &g) == GPT_E_NOT_GPT);

    /* semantic checks: a header that CRC-validates but describes an impossible layout */
    static const UINT64 overlap[2][2] = {{100, 2000}, {1500, 3000}};
    build(2, overlap); assert(caldera_gpt_read(&dev, &g) == GPT_E_CORRUPT);               /* overlapping partitions */
    static const UINT64 outside[1][2] = {{10, 3000}};
    build(1, outside); assert(caldera_gpt_read(&dev, &g) == GPT_E_CORRUPT);               /* starts before the first usable LBA */
    static const UINT64 past[1][2] = {{100, 4090}};
    build(1, past); assert(caldera_gpt_read(&dev, &g) == GPT_E_CORRUPT);                   /* ends inside the backup table */
    static const UINT64 inverted[1][2] = {{3000, 100}};
    build(1, inverted); assert(caldera_gpt_read(&dev, &g) == GPT_E_CORRUPT);

    /* devices and arguments */
    build(1, one);
    caldera_blockdev small = dev; small.sectors = 60;
    assert(caldera_gpt_read(&small, &g) == GPT_E_ARG && caldera_gpt_read(0, &g) == GPT_E_ARG && caldera_gpt_read(&dev, 0) == GPT_E_ARG);
    caldera_blockdev broken = dev; broken.read = bad_read;
    assert(caldera_gpt_read(&broken, &g) == GPT_E_IO);

    /* views: a partition window reads and writes through to the right place and refuses anything outside */
    caldera_blockdev part; caldera_blockview view;
    assert(caldera_blockdev_window(&part, &view, &dev, 2048, 1000) && part.sectors == 1000);
    UINT8 b[512]; memset(b, 0xAB, 512);
    assert(caldera_blockdev_write(&part, 5, 1, b) == 0 && disk[(2048 + 5) * 512] == 0xAB);
    assert(caldera_blockdev_read(&part, 999, 1, b) == 0 && caldera_blockdev_read(&part, 1000, 1, b) != 0 && caldera_blockdev_read(&part, 999, 2, b) != 0);
    assert(caldera_blockdev_read(&part, 0, 0, b) != 0 && caldera_blockdev_read(&part, 0, 1, 0) != 0);
    assert(!caldera_blockdev_window(&part, &view, &dev, 4000, 100) && !caldera_blockdev_window(&part, &view, &dev, SECTORS, 1) && !caldera_blockdev_window(&part, &view, &dev, 0, 0));
    caldera_blockdev ro = dev; ro.write = 0;
    caldera_blockdev ropart; assert(caldera_blockdev_window(&ropart, &view, &ro, 0, 10) && ropart.write == 0 && caldera_blockdev_write(&ropart, 0, 1, b) != 0);
    free(disk);
    puts("GPT parser and block view tests passed");
    return 0;
}
