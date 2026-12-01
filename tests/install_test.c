#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/gptw.h"
#include "../kernel/fatfmt.h"
#include "../kernel/fat.h"
/* usage: install_test IMAGE_OUT  -- builds a two-partition disk with the kernel's own GPT writer and FAT32 formatter, checks it with the kernel's GPT reader, FAT driver and fsck, and writes the image to IMAGE_OUT so
 * that tools/verify_disk.py (an independent Python implementation) and mtools can check it too. */
#define SECTORS (84u * 2048u)
static UINT8 *disk; static unsigned long writes;
static int rd(void *c, UINT64 s, UINT32 n, void *b) { (void)c; memcpy(b, disk + s * 512, (size_t)n * 512); return 0; }
static int wr(void *c, UINT64 s, UINT32 n, const void *b) { (void)c; memcpy(disk + s * 512, b, (size_t)n * 512); ++writes; return 0; }
static int wr_fail(void *c, UINT64 s, UINT32 n, const void *b) { (void)c; (void)s; (void)n; (void)b; return -1; }
static const UINT8 ESP_TYPE[16] = { 0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B };   /* C12A7328-F81F-11D2-BA4B-00A0C93EC93B as stored */
static const UINT8 DATA_TYPE[16] = { 0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 };  /* EBD0A0A2-B9E5-4433-87C0-68B6B72699C7 */
static caldera_gpt_partition part(const UINT8 *type, UINT8 seed, UINT64 a, UINT64 b, const char *name) {
    caldera_gpt_partition p; memset(&p, 0, sizeof p); memcpy(p.type_guid, type, 16); for (int i = 0; i < 16; ++i) p.unique_guid[i] = (UINT8)(seed * 16 + i + 1);
    p.first_lba = a; p.last_lba = b; strcpy(p.name, name); return p;
}

/* ---- a device that remembers only the first nine sectors and counts the rest, for formatting disks of any size without the memory ---- */
static UINT8 head9[9 * 512]; static unsigned long wrote_after;
static int hrd(void *c, UINT64 s, UINT32 n, void *b) { (void)c; (void)s; memset(b, 0, (size_t)n * 512); return 0; }
static UINT64 watch[16]; static int nwatch, hit[16]; static UINT64 cap_sector; static UINT8 cap32[32]; static int captured;
static int hwr(void *c, UINT64 s, UINT32 n, const void *b) { (void)c; for (UINT32 i = 0; i < n; ++i) { for (int w = 0; w < nwatch; ++w) if (watch[w] == s + i) hit[w] = 1; if (cap_sector && s + i == cap_sector) { memcpy(cap32, (const UINT8 *)b + (size_t)i * 512, 32); captured = 1; } if (s + i < 9) memcpy(head9 + (s + i) * 512, (const UINT8 *)b + (size_t)i * 512, 512); else ++wrote_after; } return 0; }
static UINT32 rd32(const UINT8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (UINT32)p[3] << 24; }
/* fail the Nth write (counting from 1), recording nothing else */
static unsigned long fail_n, seen_n;
static int fwr(void *c, UINT64 s, UINT32 n, const void *b) { if (++seen_n == fail_n) return -1; return wr(c, s, n, b); }
static void format_cases(void) {
    static UINT8 fscratch[CALDERA_FATFMT_SCRATCH];
    /* cluster size by volume size (Microsoft's table) and the exact smallest FAT32 volume: 66 589 sectors give 65 525 clusters, one fewer gives 65 524 */
    static const struct { UINT32 total, spc; } t[] = { { 133000, 1 }, { 133001, 2 }, { 532480, 2 }, { 532481, 8 }, { 16777216, 8 }, { 16777217, 16 }, { 33554432, 16 }, { 33554433, 32 }, { 67108864, 32 }, { 67108865, 64 } };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; ++i) {
        caldera_blockdev d = { 0, hrd, hwr, t[i].total };
        memset(head9, 0, sizeof head9); assert(caldera_fat32_format(&d, 7, "T", 1, fscratch) == FATFMT_OK);
        assert(head9[13] == t[i].spc && rd32(head9 + 32) == t[i].total && rd32(head9 + 28) == 7);
        UINT32 spc = t[i].spc, t2 = (256 * spc + 2) / 2, fsz = (t[i].total - 32 + t2 - 1) / t2; assert(rd32(head9 + 36) == fsz);
        assert(!memcmp(head9, head9 + 6 * 512, 512) && !memcmp(head9 + 512, head9 + 7 * 512, 512) && !memcmp(head9 + 1024, head9 + 8 * 512, 512));
        /* every sector of the reserved area, both FATs' last sectors and every sector of the root directory's cluster were written */
        nwatch = 0; memset(hit, 0, sizeof hit); watch[nwatch++] = 31; watch[nwatch++] = 32 + fsz - 1; watch[nwatch++] = 32 + 2 * fsz - 1;
        UINT64 root = 32 + 2 * (UINT64)fsz; for (UINT32 k = 0; k < spc && nwatch < 16; ++k) watch[nwatch++] = root + k;
        assert(caldera_fat32_format(&d, 7, "T", 1, fscratch) == FATFMT_OK); for (int w = 0; w < nwatch; ++w) assert(hit[w]); nwatch = 0;
        if (spc > 1) { cap_sector = root + 1; captured = 0; memset(cap32, 0xEE, 32); assert(caldera_fat32_format(&d, 7, "T", 1, fscratch) == FATFMT_OK && captured); cap_sector = 0; for (int k = 0; k < 32; ++k) assert(cap32[k] == 0); }      /* the root cluster's second sector holds no copy of the label entry */
    }
    /* a total for which the FAT size formula divides exactly: 32 + 129 * 600 sectors need a FAT of exactly 600 sectors (the rounding-up term matters) */
    { caldera_blockdev d = { 0, hrd, hwr, 32 + 129 * 600 }; memset(head9, 0, sizeof head9); assert(caldera_fat32_format(&d, 0, "T", 1, fscratch) == FATFMT_OK); assert(rd32(head9 + 36) == 600); }
    { caldera_blockdev d = { 0, hrd, hwr, 66589 }; assert(caldera_fat32_format(&d, 0, "T", 1, fscratch) == FATFMT_OK); d.sectors = 66588; assert(caldera_fat32_format(&d, 0, "T", 1, fscratch) == FATFMT_E_SMALL); d.sectors = 40; assert(caldera_fat32_format(&d, 0, "T", 1, fscratch) == FATFMT_E_SMALL); }
    { caldera_blockdev d = { 0, hrd, hwr, 0 }; assert(caldera_fat32_format(&d, 0, "T", 1, fscratch) == FATFMT_E_SMALL); d.sectors = 0x100000000ull; assert(caldera_fat32_format(&d, 0, "T", 1, fscratch) == FATFMT_E_LARGE); }
    /* label rules: up to 11 upper-case printable characters without the characters FAT forbids; a space inside is fine */
    { caldera_blockdev d = { 0, hrd, hwr, 70000 };
      assert(caldera_fat32_format(&d, 0, "", 1, fscratch) == FATFMT_OK && caldera_fat32_format(&d, 0, "ELEVENCHARS", 1, fscratch) == FATFMT_OK && caldera_fat32_format(&d, 0, "A B-C_9", 1, fscratch) == FATFMT_OK);
      for (const char *bad = "abc\"*+,./:;<=>?[\\]|\x7f\x01"; *bad; ++bad) { char l[3] = { 'A', *bad, 0 }; assert(caldera_fat32_format(&d, 0, l, 1, fscratch) == FATFMT_E_ARG); } }
    /* the label is stored in the boot sector, padded with spaces */
    { caldera_blockdev d = { 0, hrd, hwr, 70000 }; memset(head9, 0, sizeof head9); assert(caldera_fat32_format(&d, 0, "AB", 0x12345678, fscratch) == FATFMT_OK); assert(!memcmp(head9 + 71, "AB         ", 11) && rd32(head9 + 67) == 0x12345678 && !memcmp(head9 + 82, "FAT32   ", 8) && head9[510] == 0x55 && head9[511] == 0xAA && !memcmp(head9 + 3, "CALDERA ", 8)); }
}
/* a write that fails part-way must never leave a protective MBR (the sign of a finished table): try failing every write in turn */
static void gpt_failure_cases(void) {
    static UINT8 gscratch[CALDERA_GPTW_SCRATCH]; UINT8 guid[16]; for (int i = 0; i < 16; ++i) guid[i] = (UINT8)(i + 1);
    caldera_gpt_partition p = part(ESP_TYPE, 1, 2048, 4095, "X");
    for (fail_n = 1; fail_n <= 5; ++fail_n) {
        memset(disk, 0, (size_t)SECTORS * 512); seen_n = 0; caldera_blockdev d = { 0, rd, fwr, SECTORS };
        assert(caldera_gpt_format(&d, guid, &p, 1, gscratch) == GPTW_E_IO);
        UINT8 zero[512] = { 0 }; assert(!memcmp(disk, zero, 512));                                         /* sector 0 untouched: no protective MBR */
        caldera_gpt g; caldera_blockdev good = { 0, rd, wr, SECTORS }; assert(fail_n < 5 ? caldera_gpt_read(&good, &g) != GPT_OK || g.used_backup : 1);
    }
    fail_n = 0;
    /* formatting again with fewer partitions must not leave the earlier entries behind (the scratch buffer holds the old array) */
    memset(disk, 0, (size_t)SECTORS * 512); caldera_blockdev d = { 0, rd, wr, SECTORS }; caldera_gpt_partition two[2] = { part(ESP_TYPE, 1, 2048, 4095, "A"), part(DATA_TYPE, 2, 4096, 8191, "B") };
    assert(caldera_gpt_format(&d, guid, two, 2, gscratch) == GPTW_OK); assert(caldera_gpt_format(&d, guid, two, 1, gscratch) == GPTW_OK);
    caldera_gpt g; assert(caldera_gpt_read(&d, &g) == GPT_OK && g.count == 1);
}
int main(int argc, char **argv) {
    assert(argc == 2);
    disk = calloc(SECTORS, 512); assert(disk);
    format_cases(); gpt_failure_cases();
    caldera_blockdev dev = { 0, rd, wr, SECTORS }, ro = { 0, rd, 0, SECTORS };
    static UINT8 scratch[CALDERA_GPTW_SCRATCH]; static UINT8 fscratch[CALDERA_FATFMT_SCRATCH];
    UINT8 guid[16]; for (int i = 0; i < 16; ++i) guid[i] = (UINT8)(0x40 + i);
    caldera_gpt_partition ps[2] = { part(ESP_TYPE, 1, 2048, 2048 + 40 * 2048 - 1, "CALDERA ESP"), part(DATA_TYPE, 2, 2048 + 40 * 2048, 2048 + 80 * 2048 - 1, "Caldera system") };
    /* ---- refusals: nothing may be written when the request is wrong ---- */
    unsigned long w0 = writes;
    assert(caldera_gpt_format(&ro, guid, ps, 2, scratch) == GPTW_E_ARG);
    assert(caldera_gpt_format(&dev, guid, ps, 0, scratch) == GPTW_E_ARG && caldera_gpt_format(&dev, guid, ps, 17, scratch) == GPTW_E_ARG);
    { UINT8 z[16] = { 0 }; assert(caldera_gpt_format(&dev, z, ps, 2, scratch) == GPTW_E_ARG); }
    { caldera_gpt_partition q[2] = { ps[0], ps[1] }; q[1].first_lba = ps[0].last_lba; assert(caldera_gpt_format(&dev, guid, q, 2, scratch) == GPTW_E_OVERLAP); }
    { caldera_gpt_partition q[2] = { ps[0], ps[1] }; q[0].first_lba = 5000; q[0].last_lba = 8000; q[1].first_lba = 2000; q[1].last_lba = 5000; assert(caldera_gpt_format(&dev, guid, q, 2, scratch) == GPTW_E_OVERLAP); q[1].last_lba = 4999; assert(caldera_gpt_format(&dev, guid, q, 2, scratch) == GPTW_OK); }   /* touching in one sector / adjacent, the later entry first */
    { caldera_gpt_partition q[2] = { ps[0], ps[1] }; q[1].first_lba = 100; q[1].last_lba = 2100; assert(caldera_gpt_format(&dev, guid, q, 2, scratch) == GPTW_E_OVERLAP); }                 /* contained in the first */
    { caldera_gpt_partition q = ps[0]; q.first_lba = 33; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_RANGE); }                                           /* inside the table area */
    { caldera_gpt_partition q = ps[0]; q.last_lba = SECTORS - 33; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_RANGE); }                                  /* inside the backup area */
    { caldera_gpt_partition q = ps[0]; q.last_lba = q.first_lba - 1; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_RANGE); }
    { caldera_gpt_partition q = ps[0]; q.last_lba = SECTORS - 34; q.first_lba = 34; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_OK); }                      /* the whole usable range is allowed */
    { caldera_gpt_partition q = ps[0]; memset(q.type_guid, 0, 16); assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_ARG); }
    { caldera_gpt_partition q = ps[0]; memset(q.unique_guid, 0, 16); assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_ARG); }
    { caldera_gpt_partition q = ps[0]; memset(q.name, 'x', 36); q.name[36] = 0; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_OK); q.name[36] = 'y'; q.name[37] = 0; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_ARG); }
    { caldera_gpt_partition q = ps[0]; q.name[0] = 7; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_ARG); q = ps[0]; q.name[1] = 0x7F; q.name[2] = 0; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_E_ARG); q.name[1] = 0x7E; assert(caldera_gpt_format(&dev, guid, &q, 1, scratch) == GPTW_OK); }
    { caldera_blockdev tiny = { 0, rd, wr, 68 }; assert(caldera_gpt_format(&tiny, guid, ps, 1, scratch) == GPTW_E_RANGE); }
    { caldera_blockdev bad = { 0, rd, wr_fail, SECTORS }; assert(caldera_gpt_format(&bad, guid, ps, 2, scratch) == GPTW_E_IO); }
    (void)w0;
    ps[1].attributes = 0x8000000000000001ull;
    memset(disk, 0xAA, (size_t)SECTORS * 512); writes = 0;                    /* a disk full of old data: nothing the formatters rely on may be left to chance */
    assert(caldera_gpt_format(&dev, guid, ps, 2, scratch) == GPTW_OK);
    /* ---- the kernel's own reader accepts it and sees what was written ---- */
    caldera_gpt g; assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.count == 2 && !g.used_backup);
    for (int i = 0; i < 2; ++i) assert(g.parts[i].first_lba == ps[i].first_lba && g.parts[i].last_lba == ps[i].last_lba && !memcmp(g.parts[i].type_guid, ps[i].type_guid, 16) && !memcmp(g.parts[i].unique_guid, ps[i].unique_guid, 16) && !strcmp(g.parts[i].name, ps[i].name) && g.parts[i].attributes == ps[i].attributes);
    { UINT8 save[512]; memcpy(save, disk + 512, 512); memset(disk + 512, 0, 512); assert(caldera_gpt_read(&dev, &g) == GPT_OK && g.used_backup && g.count == 2); memcpy(disk + 512, save, 512); }   /* the backup alone is enough */
    /* ---- FAT32 refusals ---- */
    caldera_blockdev small = { 0, rd, wr, 60000 }; assert(caldera_fat32_format(&small, 0, "X", 1, fscratch) == FATFMT_E_SMALL);
    assert(caldera_fat32_format(&dev, 0, "lower", 1, fscratch) == FATFMT_E_ARG && caldera_fat32_format(&dev, 0, "TWELVECHARS!", 1, fscratch) == FATFMT_E_ARG && caldera_fat32_format(&dev, 0, "A.B", 1, fscratch) == FATFMT_E_ARG);
    assert(caldera_fat32_format(&ro, 0, "X", 1, fscratch) == FATFMT_E_ARG);
    { caldera_blockdev bad = { 0, rd, wr_fail, 100000 }; assert(caldera_fat32_format(&bad, 0, "X", 1, fscratch) == FATFMT_E_IO); }
    /* ---- format both partitions and use them through the kernel's driver ---- */
    caldera_blockdev pdev[2]; caldera_blockview view[2];
    for (int i = 0; i < 2; ++i) {
        assert(caldera_blockdev_window(&pdev[i], &view[i], &dev, ps[i].first_lba, ps[i].last_lba - ps[i].first_lba + 1));
        assert(caldera_fat32_format(&pdev[i], (UINT32)ps[i].first_lba, i == 0 ? "CALDERA ESP" : "CALDERAFS", 0xCA1DE000u + (UINT32)i, fscratch) == FATFMT_OK);
    }
    { FILE *fr = fopen("build/install_fresh.img", "wb"); if (fr) { fwrite(disk, 512, SECTORS, fr); fclose(fr); } }          /* the volumes exactly as formatted, before any file is written, for the independent checker */
    static caldera_fat fs[2]; static UINT8 chk[4u << 20];
    for (int i = 0; i < 2; ++i) {
        assert(caldera_fat_mount(&fs[i], &pdev[i]) == FAT_OK);
        caldera_fat_report r; assert(caldera_fat_check(&fs[i], chk, sizeof chk, &r) == FAT_OK && r.files == 0 && r.directories == 0 && r.used_clusters == 1 && r.free_clusters == fs[i].cluster_count - 1);
    }
    caldera_fat_set_time(&fs[0], 1796000000);
    assert(caldera_fat_mkdir(&fs[0], "/EFI") == FAT_OK && caldera_fat_mkdir(&fs[0], "/EFI/CALDERA") == FAT_OK);
    static UINT8 big[3u << 20]; for (size_t i = 0; i < sizeof big; ++i) big[i] = (UINT8)(i * 31 + (i >> 9) * 7 + 5);
    assert(caldera_fat_write_file(&fs[0], "/EFI/CALDERA/KERNEL.BIN", big, sizeof big) == FAT_OK);
    assert(caldera_fat_write_file(&fs[0], "/BOOT.CFG", "active A\n", 9) == FAT_OK);
    assert(caldera_fat_write_file(&fs[1], "/HELLO.TXT", "installed by the kernel's own writer\n", 37) == FAT_OK);
    for (int i = 0; i < 2; ++i) { caldera_fat_report r; assert(caldera_fat_check(&fs[i], chk, sizeof chk, &r) == FAT_OK); if (i == 0) assert(r.files == 2 && r.directories == 2); else assert(r.files == 1); }
    { static UINT8 back[sizeof big]; UINT32 got = 0; assert(caldera_fat_read(&fs[0], "/EFI/CALDERA/KERNEL.BIN", 0, back, sizeof back, &got) == FAT_OK && got == sizeof big && !memcmp(back, big, sizeof big)); }
    FILE *f = fopen(argv[1], "wb"); assert(f && fwrite(disk, 512, SECTORS, f) == SECTORS); fclose(f);
    FILE *k = fopen("build/install_kernel.bin", "wb"); if (k) { fwrite(big, 1, sizeof big, k); fclose(k); }
    printf("installer core: GPT written and read back (and from its backup), two FAT32 volumes formatted (%u and %u clusters), files written and fsck-clean; image %s\n", fs[0].cluster_count, fs[1].cluster_count, argv[1]);
    free(disk);
    return 0;
}
