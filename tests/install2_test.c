#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/install.h"
/* usage: install2_test OUTDIR -- installs a randomly built "running system" (an ESP and a system volume with long names, empty files, large files, nested folders) onto a blank 140 MiB disk with the engine,
 * compares every file, folder, size, byte and time of the copy through the kernel's FAT driver, and writes the source volumes and the finished disk to OUTDIR for tools/test-install-host.sh (mtools and the independent
 * Python checker). The refusals (a path that is too long, a tree that is too deep, a disk that is too small, a disk that fails) are checked too. */
typedef struct { UINT8 *mem; UINT64 sectors; long fail_after; } mdisk;
static int mrd(void *c, UINT64 s, UINT32 n, void *b) { mdisk *d = c; memcpy(b, d->mem + s * 512, (size_t)n * 512); return 0; }
static int mwr(void *c, UINT64 s, UINT32 n, const void *b) { mdisk *d = c; if (d->fail_after >= 0 && d->fail_after-- == 0) return -1; memcpy(d->mem + s * 512, b, (size_t)n * 512); return 0; }
static unsigned long rng = 12345;
static unsigned rnd(void) { rng = rng * 6364136223846793005ull + 1442695040888963407ull; return (unsigned)(rng >> 33); }
static void fill(UINT8 *p, size_t n) { for (size_t i = 0; i < n; ++i) p[i] = (UINT8)rnd(); }
static UINT8 big[1u << 20];
static void put(caldera_fat *fs, const char *path, size_t n, INT64 when) { fill(big, n); caldera_fat_set_time(fs, when); assert(caldera_fat_write_file(fs, path, big, (UINT32)n) == FAT_OK); }
static void dir(caldera_fat *fs, const char *path, INT64 when) { caldera_fat_set_time(fs, when); assert(caldera_fat_mkdir(fs, path) == FAT_OK); }
static void mk_volume(mdisk *d, caldera_blockdev *bd, caldera_fat *fs, UINT64 sectors, const char *label) {
    static UINT8 fscratch[CALDERA_FATFMT_SCRATCH];
    d->mem = calloc(sectors, 512); assert(d->mem); d->sectors = sectors; d->fail_after = -1; *bd = (caldera_blockdev){ d, mrd, mwr, sectors };
    assert(caldera_fat32_format(bd, 0, label, 0x1234, fscratch) == FATFMT_OK); assert(caldera_fat_mount(fs, bd) == FAT_OK);
}
/* ---- comparison ---- */
typedef struct { caldera_fat_info e[400]; unsigned n; } listing;
static int lcollect(void *c, const caldera_fat_info *i) { listing *l = c; if (!strcmp(i->name, ".") || !strcmp(i->name, "..")) return 0; assert(l->n < 400); l->e[l->n++] = *i; return 0; }
static int cmpname(const void *a, const void *b) { return strcmp(((const caldera_fat_info *)a)->name, ((const caldera_fat_info *)b)->name); }
static unsigned long compared_files, compared_dirs; static UINT64 compared_bytes;
static void compare(caldera_fat *a, caldera_fat *b, const char *path) {
    listing *la = calloc(1, sizeof *la), *lb = calloc(1, sizeof *lb); assert(caldera_fat_list(a, path, lcollect, la) == FAT_OK && caldera_fat_list(b, path, lcollect, lb) == FAT_OK);
    assert(la->n == lb->n); qsort(la->e, la->n, sizeof la->e[0], cmpname); qsort(lb->e, lb->n, sizeof lb->e[0], cmpname);
    for (unsigned i = 0; i < la->n; ++i) {
        const caldera_fat_info *x = &la->e[i], *y = &lb->e[i]; char child[300]; snprintf(child, sizeof child, "%s%s%s", path, !strcmp(path, "/") ? "" : "/", x->name);
        assert(!strcmp(x->name, y->name) && x->attr == y->attr && x->size == y->size);
        assert(x->wdate == y->wdate && x->wtime == y->wtime);                                       /* the modification time survived */
        if (x->attr & CALDERA_FAT_ATTR_DIR) { ++compared_dirs; compare(a, b, child); }
        else {
            UINT8 *p = malloc(x->size ? x->size : 1), *q = malloc(x->size ? x->size : 1); UINT32 g1 = 0, g2 = 0;
            assert(caldera_fat_read(a, child, 0, p, x->size, &g1) == FAT_OK && caldera_fat_read(b, child, 0, q, x->size, &g2) == FAT_OK && g1 == x->size && g2 == x->size && !memcmp(p, q, x->size));
            free(p); free(q); ++compared_files; compared_bytes += x->size;
        }
    }
    free(la); free(lb);
}
static void save(const char *dirp, const char *name, const UINT8 *mem, UINT64 sectors) { char p[512]; snprintf(p, sizeof p, "%s/%s", dirp, name); FILE *f = fopen(p, "wb"); assert(f && fwrite(mem, 512, sectors, f) == sectors); fclose(f); }
static caldera_install_work work;
static int skip_it(const char *p) { return !strcmp(p, "/ETC/Skip Me.cfg") || !strcmp(p, "/DATA/Deep Folder"); }
int main(int argc, char **argv) {
    assert(argc == 2);
    static UINT8 *check; check = malloc(1u << 20);
    /* ---- the running system ---- */
    mdisk dsrc_esp, dsrc_sys; caldera_blockdev bsrc_esp, bsrc_sys; static caldera_fat fesp, fsys;
    mk_volume(&dsrc_esp, &bsrc_esp, &fesp, 40u * 2048, "CALDERA ESP"); mk_volume(&dsrc_sys, &bsrc_sys, &fsys, 90u * 2048, "CALDERAFS");
    dir(&fesp, "/EFI", 1795000000); dir(&fesp, "/EFI/BOOT", 1795000100); dir(&fesp, "/EFI/CALDERA", 1795000200);
    put(&fesp, "/EFI/BOOT/BOOTAA64.EFI", 200000, 1795000300); put(&fesp, "/EFI/CALDERA/KERNEL.BIN", 700001, 1795000400); put(&fesp, "/EFI/CALDERA/KERNELA.BIN", 700001, 1795000500); put(&fesp, "/EFI/CALDERA/BOOT.CFG", 83, 1795000600);
    dir(&fsys, "/BIN", 1796000000); dir(&fsys, "/ETC", 1796000100); dir(&fsys, "/DATA", 1796000200); dir(&fsys, "/DATA/Deep Folder", 1796000300); dir(&fsys, "/DATA/Deep Folder/and more", 1796000400);
    for (int i = 0; i < 60; ++i) { char p[64]; snprintf(p, sizeof p, "/BIN/PROG%02d.ELF", i); put(&fsys, p, 1000 + (size_t)rnd() % 150000, 1796001000 + i * 2); }
    { char nm[260]; memset(nm, 'x', 200); strcpy(nm + 200, ".txt"); char p[300]; snprintf(p, sizeof p, "/%s", nm); put(&fsys, p, 9, 1796002050); }      /* a 204-character name: 21 directory slots, which a 1 KiB cluster holds */
    put(&fsys, "/ETC/TZ", 3, 1796002000); put(&fsys, "/ETC/EMPTY.TXT", 0, 1796002100); put(&fsys, "/ETC/Mixed Case Name.cfg", 17, 1796002200); put(&fsys, "/ETC/CALC.ON", 1, 0);                       /* a file with no stamp of its own gets the default */
    put(&fsys, "/DATA/Deep Folder/and more/A long file name with spaces, dots.and.more.txt", 40000, 1796003000); put(&fsys, "/DATA/exactly one chunk.bin", 32768, 1796003100); put(&fsys, "/DATA/one more than a chunk.bin", 32769, 1796003200);
    put(&fsys, "/DATA/two chunks and a bit.bin", 65536 + 5, 1796003300); put(&fsys, "/DATA/almost a chunk.bin", 32767, 1796003400); put(&fsys, "/DATA/one cluster.bin", 512, 1796003500); put(&fsys, "/DATA/one cluster plus one.bin", 513, 1796003600);
    for (int i = 0; i < 20; ++i) { char p[64]; snprintf(p, sizeof p, "/DATA/f%02d.dat", i); put(&fsys, p, (size_t)rnd() % 5000, 1796004000 + i); }
    /* ---- the install ---- */
    const UINT64 total = 140u * 2048; mdisk dt = { calloc(total, 512), total, -1 }; assert(dt.mem); memset(dt.mem, 0xAA, total * 512); caldera_blockdev tgt = { &dt, mrd, mwr, total };
    UINT8 dg[16], eg[16], sg[16]; fill(dg, 16); fill(eg, 16); fill(sg, 16); caldera_install_report rep;
    int r = caldera_install_system(&tgt, dg, eg, sg, 0xE5000001u, 0xE5000002u, &fesp, &fsys, &work, check, 1u << 20, &rep);
    if (r != INST_OK) { printf("install failed: %d stage %d detail %d at %s\n", r, rep.stage, rep.detail, rep.failed); return 1; }
    assert(rep.esp_first == 2048 && rep.esp_last == 2048 + 40 * 2048 - 1 && rep.sys_first == 2048 + 40 * 2048 && rep.sys_last == 139 * 2048 - 1);
    caldera_gpt g; assert(caldera_gpt_read(&tgt, &g) == GPT_OK && g.count == 2 && g.parts[0].first_lba == rep.esp_first && g.parts[1].last_lba == rep.sys_last && !strcmp(g.parts[0].name, "CALDERA ESP") && !strcmp(g.parts[1].name, "Caldera system"));
    caldera_blockdev pd[2]; caldera_blockview pv[2]; static caldera_fat out[2];
    for (int i = 0; i < 2; ++i) { assert(caldera_blockdev_window(&pd[i], &pv[i], &tgt, g.parts[i].first_lba, g.parts[i].last_lba - g.parts[i].first_lba + 1)); assert(caldera_fat_mount(&out[i], &pd[i]) == FAT_OK); }
    assert(!memcmp(g.parts[0].unique_guid, eg, 16) && !memcmp(g.parts[1].unique_guid, sg, 16));                                  /* each partition got its own GUID */
    { UINT8 bs[512]; assert(caldera_blockdev_read(&pd[0], 0, 1, bs) == 0 && bs[67] == 0x01 && bs[68] == 0x00 && bs[69] == 0x00 && bs[70] == 0xE5 && !memcmp(bs + 71, "CALDERA ESP", 11)); assert(caldera_blockdev_read(&pd[1], 0, 1, bs) == 0 && bs[67] == 0x02 && bs[70] == 0xE5 && !memcmp(bs + 71, "CALDERAFS  ", 11)); }   /* volume IDs and labels per volume */
    compare(&fesp, &out[0], "/"); compare(&fsys, &out[1], "/");
    assert(rep.files[0] == 4 && rep.dirs[0] == 3 && rep.files[1] == 92 && rep.dirs[1] == 5 && rep.bytes[0] == 200000 + 700001 + 700001 + 83);
    printf("installer: %u + %u files, %u + %u folders, %llu + %llu bytes copied; every name, size, byte and modification time compared through the driver (%lu files, %lu folders, %llu bytes)\n", rep.files[0], rep.files[1], rep.dirs[0], rep.dirs[1], (unsigned long long)rep.bytes[0], (unsigned long long)rep.bytes[1], compared_files, compared_dirs, (unsigned long long)compared_bytes);
    { char p[512]; snprintf(p, sizeof p, "%s/out.txt", argv[1]); FILE *o = fopen(p, "w"); if (o) { fprintf(o, "layout %llu %llu %llu %llu\n", (unsigned long long)rep.esp_first, (unsigned long long)rep.esp_last, (unsigned long long)rep.sys_first, (unsigned long long)rep.sys_last); fclose(o); } }
    printf("layout %llu %llu %llu %llu\n", (unsigned long long)rep.esp_first, (unsigned long long)rep.esp_last, (unsigned long long)rep.sys_first, (unsigned long long)rep.sys_last);
    save(argv[1], "src-esp.img", dsrc_esp.mem, dsrc_esp.sectors); save(argv[1], "src-sys.img", dsrc_sys.mem, dsrc_sys.sectors); save(argv[1], "installed.img", dt.mem, total);
    /* ---- refusals ---- */
    { UINT64 a, b, c, d2; assert(caldera_install_layout(CALDERA_INSTALL_MIN_SECTORS, &a, &b, &c, &d2) == INST_OK && caldera_install_layout(CALDERA_INSTALL_MIN_SECTORS - 1, &a, &b, &c, &d2) == INST_E_SMALL && caldera_install_layout(1000, &a, &b, &c, &d2) == INST_E_SMALL);
      assert(caldera_install_layout(total, &a, &b, &c, &d2) == INST_OK && a % 2048 == 0 && c % 2048 == 0 && (d2 + 1) % 2048 == 0 && d2 <= total - 34 && c == b + 1);
      assert(caldera_install_layout(CALDERA_INSTALL_MIN_SECTORS + 2047, &a, &b, &c, &d2) == INST_OK && d2 + 1 <= CALDERA_INSTALL_MIN_SECTORS + 2047 - 33);
      assert(caldera_install_layout(139u * 2048 + 33, &a, &b, &c, &d2) == INST_OK && d2 == 139u * 2048 - 1);                       /* the table's backup area is 33 sectors: the last whole MiB before it */
      assert(caldera_install_layout(139u * 2048 + 32, &a, &b, &c, &d2) == INST_OK && d2 == 138u * 2048 - 1); }
    { mdisk small = { calloc(CALDERA_INSTALL_MIN_SECTORS - 1, 512), CALDERA_INSTALL_MIN_SECTORS - 1, -1 }; caldera_blockdev sb = { &small, mrd, mwr, small.sectors };
      assert(caldera_install_system(&sb, dg, eg, sg, 1, 2, &fesp, &fsys, &work, check, 1u << 20, &rep) == INST_E_SMALL && rep.stage == 1); free(small.mem); }
    { caldera_blockdev ro = { &dt, mrd, 0, total }; assert(caldera_install_system(&ro, dg, eg, sg, 1, 2, &fesp, &fsys, &work, check, 1u << 20, &rep) == INST_E_ARG); }
    assert(caldera_install_system(&tgt, dg, eg, sg, 1, 2, &fesp, &fsys, &work, check, 100, &rep) == INST_E_ARG);                                   /* not enough check space */
    assert(caldera_install_system(&tgt, dg, eg, sg, 1, 2, &fesp, &fsys, &work, check, total / 8, &rep) == INST_E_ARG);                             /* one byte short */
    memset(dt.mem, 0xAA, total * 512); assert(caldera_install_system(&tgt, dg, eg, sg, 1, 2, &fesp, &fsys, &work, check, total / 8 + 1, &rep) == INST_OK);                 /* exactly enough */
    { UINT8 z[16] = { 0 }; assert(caldera_install_system(&tgt, z, eg, sg, 1, 2, &fesp, &fsys, &work, check, 1u << 20, &rep) == INST_E_GPT && rep.stage == 2); }
    for (long k = 0; k < 6; ++k) { memset(dt.mem, 0xAA, total * 512); dt.fail_after = k * 7; r = caldera_install_system(&tgt, dg, eg, sg, 1, 2, &fesp, &fsys, &work, check, 1u << 20, &rep); assert(r != INST_OK && rep.stage >= 2); dt.fail_after = -1; }    /* a disk that fails at various points */
    /* a copy without a source ESP leaves the three folders */
    { memset(dt.mem, 0xAA, total * 512); assert(caldera_install_system(&tgt, dg, eg, sg, 1, 2, 0, &fsys, &work, check, 1u << 20, &rep) == INST_OK && rep.files[0] == 0); caldera_fat f; caldera_blockdev q; caldera_blockview v; assert(caldera_gpt_read(&tgt, &g) == GPT_OK && caldera_blockdev_window(&q, &v, &tgt, g.parts[0].first_lba, 40 * 2048) && caldera_fat_mount(&f, &q) == FAT_OK); caldera_fat_info fi; assert(caldera_fat_stat(&f, "/EFI/BOOT", &fi) == FAT_OK && caldera_fat_stat(&f, "/EFI/CALDERA", &fi) == FAT_OK); }
    /* a tree that cannot be copied is reported with the step it failed in: 5 for the ESP, 6 for the system volume */
    { mdisk bs1, bs2; caldera_blockdev bb1, bb2; static caldera_fat bad_esp, bad_sys; mk_volume(&bs1, &bb1, &bad_esp, 40u * 2048, "BADESP"); mk_volume(&bs2, &bb2, &bad_sys, 40u * 2048, "BADSYS");
      { static const char *const chain[] = { "/D1", "/D1/D2", "/D1/D2/D3", "/D1/D2/D3/D4", "/D1/D2/D3/D4/D5", "/D1/D2/D3/D4/D5/D6", "/D1/D2/D3/D4/D5/D6/D7" }; for (int i = 0; i < 7; ++i) { dir(&bad_esp, chain[i], 0); dir(&bad_sys, chain[i], 0); } }
      memset(dt.mem, 0xAA, total * 512); assert(caldera_install_system(&tgt, dg, eg, sg, 1, 2, &bad_esp, &fsys, &work, check, 1u << 20, &rep) == INST_E_DEEP && rep.stage == 5 && !strcmp(rep.failed, "/D1/D2/D3/D4/D5/D6"));
      memset(dt.mem, 0xAA, total * 512); assert(caldera_install_system(&tgt, dg, eg, sg, 1, 2, &fesp, &bad_sys, &work, check, 1u << 20, &rep) == INST_E_DEEP && rep.stage == 6);
      free(bs1.mem); free(bs2.mem); }
    /* a skip hook leaves a file and a whole folder out (the installed system must not carry the marker that starts the installer) */
    { mdisk dk1, dk2; caldera_blockdev bk1, bk2; static caldera_fat sk1, tk1; UINT32 f = 0, dd = 0; UINT64 by = 0; caldera_fat_info fi;
      mk_volume(&dk1, &bk1, &sk1, 40u * 2048, "SKS"); mk_volume(&dk2, &bk2, &tk1, 40u * 2048, "SKD");
      dir(&sk1, "/ETC", 0); dir(&sk1, "/DATA", 0); dir(&sk1, "/DATA/Deep Folder", 0); put(&sk1, "/ETC/Skip Me.cfg", 4, 1796002010); put(&sk1, "/ETC/keep.cfg", 5, 1796002020); put(&sk1, "/DATA/Deep Folder/x.txt", 6, 1796002030); put(&sk1, "/DATA/y.txt", 7, 1796002040);
      work.skip = skip_it; assert(caldera_install_copy_tree(&sk1, &tk1, "/", &work, 0, &f, &dd, &by, &rep) == INST_OK); work.skip = 0;
      assert(f == 2 && dd == 2 && by == 12);                                                                                                  /* ETC, DATA and the two files that were kept */
      assert(caldera_fat_stat(&tk1, "/ETC/keep.cfg", &fi) == FAT_OK && caldera_fat_stat(&tk1, "/DATA/y.txt", &fi) == FAT_OK);
      assert(caldera_fat_stat(&tk1, "/ETC/Skip Me.cfg", &fi) == FAT_E_NOTFOUND && caldera_fat_stat(&tk1, "/DATA/Deep Folder", &fi) == FAT_E_NOTFOUND && caldera_fat_stat(&tk1, "/DATA/Deep Folder/x.txt", &fi) == FAT_E_NOTFOUND);
      free(dk1.mem); free(dk2.mem); }
    /* limits of the tree copy, on small source volumes */
    { mdisk d1, d2; caldera_blockdev b1, b2; static caldera_fat s1, t1; UINT32 f = 0, dd = 0; UINT64 by = 0;
      mk_volume(&d1, &b1, &s1, 40u * 2048, "SRC"); mk_volume(&d2, &b2, &t1, 40u * 2048, "DST");
      /* directories of every size around the batch boundary (16 entries per batch) are copied completely */
      static const unsigned counts[] = { 0, 1, 15, 16, 17, 31, 32, 33, 300 };
      for (unsigned c = 0; c < sizeof counts / sizeof counts[0]; ++c) {
          char d[32], p[64]; snprintf(d, sizeof d, "/M%u", counts[c]); dir(&s1, d, 0); dir(&t1, d, 0);
          for (unsigned i = 0; i < counts[c]; ++i) { snprintf(p, sizeof p, "%s/F%03u", d, i); put(&s1, p, 1 + i % 7, 1796000000 + (INT64)i); }
          f = dd = 0; by = 0; assert(caldera_install_copy_tree(&s1, &t1, d, &work, 0, &f, &dd, &by, &rep) == INST_OK && f == counts[c]);
      }
      compare(&s1, &t1, "/M300"); compare(&s1, &t1, "/M33"); compare(&s1, &t1, "/M16");
      /* names of the full 255 characters */
      dir(&s1, "/NAMES", 0); dir(&t1, "/NAMES", 0); char nm[300]; memset(nm, 'n', 255); nm[255] = 0; char p[600]; snprintf(p, sizeof p, "/NAMES/%s", nm); put(&s1, p, 1, 1796000000);
      assert(caldera_install_copy_tree(&s1, &t1, "/NAMES", &work, 0, &f, &dd, &by, &rep) == INST_OK); compare(&s1, &t1, "/NAMES");
      dir(&s1, "/D1", 0); dir(&s1, "/D1/D2", 0); dir(&s1, "/D1/D2/D3", 0); dir(&s1, "/D1/D2/D3/D4", 0); dir(&s1, "/D1/D2/D3/D4/D5", 0); put(&s1, "/D1/D2/D3/D4/D5/X", 1, 0);
      dir(&s1, "/D1/D2/D3/D4/D5/D6", 0);
      mdisk d3; caldera_blockdev b3; static caldera_fat t3; mk_volume(&d3, &b3, &t3, 40u * 2048, "DST3"); dir(&t3, "/D1", 0); f = dd = 0; by = 0;
      assert(caldera_install_copy_tree(&s1, &t3, "/D1", &work, 0, &f, &dd, &by, &rep) == INST_OK && dd == 5 && f == 1);                              /* a folder listed at level 5 is the deepest allowed */                              
      dir(&s1, "/D1/D2/D3/D4/D5/D6/D7", 0); mdisk d4; caldera_blockdev b4; static caldera_fat t4; mk_volume(&d4, &b4, &t4, 40u * 2048, "DST4"); dir(&t4, "/D1", 0);
      assert(caldera_install_copy_tree(&s1, &t4, "/D1", &work, 0, &f, &dd, &by, &rep) == INST_E_DEEP);
      assert(caldera_install_copy_tree(&s1, &t4, "/NOPE", &work, 0, &f, &dd, &by, &rep) == INST_E_COPY && !strcmp(rep.failed, "/NOPE"));          /* listing a folder that is not there */
      { char a[300], b[300], path[700]; memset(a, 'a', 255); a[255] = 0;                                                                                              /* paths of 511 characters are copied, one of 512 is not */
        mdisk d5, d6; caldera_blockdev b5, b6; static caldera_fat s5, t5; mk_volume(&d5, &b5, &s5, 40u * 2048, "S5"); mk_volume(&d6, &b6, &t5, 40u * 2048, "T5");
        snprintf(path, sizeof path, "/%s", a); dir(&s5, path, 0); memset(b, 'b', 254); b[254] = 0; snprintf(path, sizeof path, "/%s/%s", a, b); put(&s5, path, 5, 1796000000); assert(strlen(path) == 511);
        f = dd = 0; by = 0; assert(caldera_install_copy_tree(&s5, &t5, "/", &work, 0, &f, &dd, &by, &rep) == INST_OK && f == 1);
        mdisk d7; caldera_blockdev b7; static caldera_fat t7; mk_volume(&d7, &b7, &t7, 40u * 2048, "T7"); b[254] = 'b'; b[255] = 0; snprintf(path, sizeof path, "/%s/%s", a, b); put(&s5, path, 5, 1796000000); assert(strlen(path) == 512);
        f = dd = 0; by = 0; assert(caldera_install_copy_tree(&s5, &t7, "/", &work, 0, &f, &dd, &by, &rep) == INST_E_NAME); free(d5.mem); free(d6.mem); free(d7.mem); } free(d1.mem); free(d2.mem); free(d3.mem); free(d4.mem); }
    free(dsrc_esp.mem); free(dsrc_sys.mem); free(dt.mem); free(check);
    printf("installer engine test passed\n");
    return 0;
}
