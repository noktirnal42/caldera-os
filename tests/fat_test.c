#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../kernel/fat.h"

static int fd;
static UINT64 inject_after = ~0ULL, io_ops;                      /* fault injection: fail every I/O once this many have happened */
static int dev_read(void *c, UINT64 s, UINT32 n, void *b) { (void)c; if (++io_ops > inject_after) return -1; return pread(fd, b, (size_t)n * 512, (off_t)(s * 512)) == (ssize_t)(n * 512) ? 0 : -1; }
static int dev_write(void *c, UINT64 s, UINT32 n, const void *b) { (void)c; if (++io_ops > inject_after) return -1; return pwrite(fd, b, (size_t)n * 512, (off_t)(s * 512)) == (ssize_t)(n * 512) ? 0 : -1; }

static UINT8 pat(UINT64 seed, UINT64 i) { return (UINT8)((seed * 31 + i * 7 + (i >> 8) * 13) & 0xFF); }
static void fill(UINT8 *p, UINT64 seed, UINT32 n) { for (UINT32 i = 0; i < n; ++i) p[i] = pat(seed, i); }

typedef struct { char path[320]; UINT32 size; UINT64 seed; } entry;
static entry manifest[200]; static int manifest_n;
static entry written[400]; static int written_n;
static char deleted[200][320]; static int deleted_n;

static UINT8 scratch[1 << 20];
static caldera_fat fs;
static caldera_blockdev dev;

static int read_all(const char *path, UINT8 *buf, UINT32 cap, UINT32 *n) { return caldera_fat_read(&fs, path, 0, buf, cap, n); }
static void expect_file(const char *path, UINT32 size, UINT64 seed) {
    static UINT8 buf[400000], want[400000];
    UINT32 n = 0;
    assert(size <= sizeof buf);
    int r = read_all(path, buf, sizeof buf, &n);
    if (r != FAT_OK || n != size) { printf("read %s -> %d, got %u want %u\n", path, r, n, size); abort(); }
    fill(want, seed, size);
    if (memcmp(buf, want, size)) { printf("content mismatch in %s\n", path); abort(); }
}
static void check_clean(void) {
    caldera_fat_report rep;
    int r = caldera_fat_check(&fs, scratch, sizeof scratch, &rep);
    if (r != FAT_OK) { printf("fsck failed: %d\n", r); abort(); }
}

typedef struct { char names[300][256]; int n; } listing;
static int collect(void *c, const caldera_fat_info *i) { listing *l = c; strcpy(l->names[l->n++], i->name); return 0; }
static int has(const listing *l, const char *name) { for (int i = 0; i < l->n; ++i) if (!strcmp(l->names[i], name)) return 1; return 0; }

static void test_read(void) {
    caldera_fat_info info;
    for (int i = 0; i < manifest_n; ++i) {
        char p[330]; snprintf(p, sizeof p, "/%s", manifest[i].path);
        expect_file(p, manifest[i].size, manifest[i].seed);
        assert(caldera_fat_stat(&fs, p, &info) == FAT_OK && info.size == manifest[i].size && !(info.attr & 0x10));
    }
    /* partial reads at awkward offsets, including cluster (512 B) boundaries and the end of the file */
    static UINT8 buf[5000]; UINT32 n;
    static const UINT64 offs[] = { 0, 1, 511, 512, 513, 1023, 1024, 4095, 4096, 100000, 299999, 300000, 300001, 300002, 999999 };
    for (unsigned k = 0; k < sizeof offs / sizeof offs[0]; ++k) {
        assert(caldera_fat_read(&fs, "/big.bin", offs[k], buf, 1500, &n) == FAT_OK);
        UINT32 want = offs[k] >= 300001 ? 0 : (300001 - offs[k] < 1500 ? (UINT32)(300001 - offs[k]) : 1500);
        assert(n == want);
        for (UINT32 i = 0; i < n; ++i) assert(buf[i] == pat(6, offs[k] + i));
    }
    assert(caldera_fat_read(&fs, "/empty.txt", 0, buf, 10, &n) == FAT_OK && n == 0);
    assert(caldera_fat_read(&fs, "/HELLO.TXT", 0, buf, 0, &n) == FAT_OK && n == 0);
    assert(caldera_fat_read(&fs, "/HELLO.TXT", 6, buf, 100, &n) == FAT_OK && n == 8 && !memcmp(buf, buf, n));
    /* names: case-insensitive, long and short, nested, with and without trailing slash */
    expect_file("/hello.txt", 14, 1);
    expect_file("/A LONG FILE NAME WITH SPACES.TXT", 1000, 2);
    expect_file("/mixedcase.name.DAT", 513, 3);
    expect_file("/DOCS/Deep/DEEPER/file.bin", 70000, 8);
    expect_file("//docs///readme.md", 2500, 7);
    assert(caldera_fat_stat(&fs, "/docs/", &info) == FAT_OK && (info.attr & 0x10));
    assert(caldera_fat_stat(&fs, "/", &info) == FAT_OK && (info.attr & 0x10));
    /* listings, including a directory that spans many clusters */
    listing *l = calloc(1, sizeof *l);
    assert(caldera_fat_list(&fs, "/", collect, l) == FAT_OK && has(l, "HELLO.TXT") && has(l, "A long file name with spaces.txt") && has(l, "MixedCase.Name.dat") && has(l, "docs") && has(l, "many"));
    assert(!has(l, ".") && !has(l, ".."));
    memset(l, 0, sizeof *l);
    assert(caldera_fat_list(&fs, "/many", collect, l) == FAT_OK && l->n == 60);
    for (int i = 0; i < 60; ++i) { char nm[64]; snprintf(nm, sizeof nm, "file%03d with a longer name.txt", i); assert(has(l, nm)); }
    memset(l, 0, sizeof *l);
    assert(caldera_fat_list(&fs, "/docs/deep", collect, l) == FAT_OK && l->n == 1 && has(l, "deeper"));
    free(l);
    /* errors */
    assert(caldera_fat_stat(&fs, "/nope.txt", &info) == FAT_E_NOTFOUND && caldera_fat_stat(&fs, "/docs/nope/x", &info) == FAT_E_NOTFOUND);
    assert(caldera_fat_stat(&fs, "/HELLO.TXT/x", &info) == FAT_E_NOTDIR);
    assert(caldera_fat_read(&fs, "/docs", 0, buf, 10, &n) == FAT_E_ISDIR && caldera_fat_list(&fs, "/HELLO.TXT", collect, buf) == FAT_E_NOTDIR);
    assert(caldera_fat_stat(&fs, "relative", &info) == FAT_E_ARG && caldera_fat_stat(&fs, 0, &info) == FAT_E_ARG && caldera_fat_stat(&fs, "/", 0) == FAT_E_ARG);
    char longname[400]; memset(longname, 'a', 300); longname[0] = '/'; longname[300] = 0;
    assert(caldera_fat_stat(&fs, longname, &info) == FAT_E_NAME);
    check_clean();                                                 /* the checker accepts a filesystem mtools built */
}

static void record(const char *path, UINT32 size, UINT64 seed) {
    for (int i = 0; i < written_n; ++i) if (!strcmp(written[i].path, path)) { written[i].size = size; written[i].seed = seed; return; }
    snprintf(written[written_n].path, sizeof written[0].path, "%s", path + 1); written[written_n].size = size; written[written_n++].seed = seed;
}
static void put(const char *path, UINT32 size, UINT64 seed) {
    static UINT8 buf[400000];
    fill(buf, seed, size);
    int r = caldera_fat_write_file(&fs, path, buf, size);
    if (r != FAT_OK) { printf("write %s -> %d\n", path, r); abort(); }
    record(path, size, seed);
    expect_file(path, size, seed);
}

static UINT64 free_clusters(void) { caldera_fat_report r; assert(caldera_fat_check(&fs, scratch, sizeof scratch, &r) == FAT_OK); return r.free_clusters; }

static void test_write(void) {
    UINT64 free0 = free_clusters();
    /* new files: pure 8.3, needing a long name, mixed case, and with an alias that must not collide */
    put("/NEW.TXT", 100, 20);
    put("/new file with a long name.txt", 5000, 21);
    put("/lowercase.dat", 700, 22);
    put("/Mixed.Case.Name.bin", 1, 23);
    put("/longfilename_one.txt", 10, 24); put("/longfilename_two.txt", 11, 25); put("/longfilename_three.txt", 12, 26);  /* LONGFI~1, ~2, ~3 */
    put("/docs/added.txt", 300, 27);
    put("/big2.bin", 250000, 28);
    check_clean();
    /* replace: larger, smaller, to empty, from empty */
    put("/NEW.TXT", 9000, 30);
    put("/new file with a long name.txt", 20, 31);
    put("/big2.bin", 0, 32);
    put("/empty.txt", 1234, 33);
    put("/HELLO.TXT", 0, 34);
    check_clean();
    /* directories, including nesting and growth beyond one cluster */
    assert(caldera_fat_mkdir(&fs, "/newdir") == FAT_OK && caldera_fat_mkdir(&fs, "/newdir/sub dir with spaces") == FAT_OK);
    assert(caldera_fat_mkdir(&fs, "/newdir") == FAT_E_EXISTS && caldera_fat_mkdir(&fs, "/missing/dir") == FAT_E_NOTFOUND);
    assert(caldera_fat_mkdir(&fs, "/HELLO.TXT/x") == FAT_E_NOTDIR);
    put("/newdir/sub dir with spaces/inner.bin", 40000, 40);
    for (int i = 0; i < 70; ++i) { char p[96]; snprintf(p, sizeof p, "/newdir/generated file number %03d.dat", i); put(p, 1 + i * 13, 500 + i); }
    check_clean();
    listing *l = calloc(1, sizeof *l);
    assert(caldera_fat_list(&fs, "/newdir", collect, l) == FAT_OK && l->n == 71 && has(l, "sub dir with spaces") && has(l, "generated file number 069.dat"));
    free(l);
    /* names the format cannot hold, and misuse */
    assert(caldera_fat_write_file(&fs, "/bad:name.txt", "x", 1) == FAT_E_NAME && caldera_fat_write_file(&fs, "/trailing.", "x", 1) == FAT_E_NAME);
    assert(caldera_fat_write_file(&fs, "/..", "x", 1) == FAT_E_NAME && caldera_fat_write_file(&fs, "/q?.txt", "x", 1) == FAT_E_NAME);
    assert(caldera_fat_write_file(&fs, "/docs", "x", 1) == FAT_E_ISDIR && caldera_fat_write_file(&fs, "/", "x", 1) == FAT_E_ARG);
    assert(caldera_fat_write_file(&fs, "/HELLO.TXT/x", "x", 1) == FAT_E_NOTDIR && caldera_fat_write_file(&fs, "/nodir/x.txt", "x", 1) == FAT_E_NOTFOUND);
    assert(caldera_fat_write_file(&fs, "/x.txt", 0, 5) == FAT_E_ARG);
    char toolong[400]; memset(toolong, 'a', 257); toolong[0] = '/'; toolong[257] = 0;     /* 256 characters: one too many */
    assert(caldera_fat_write_file(&fs, toolong, "x", 1) == FAT_E_NAME);
    memset(toolong, 'b', 256); toolong[0] = '/'; toolong[256] = 0;      /* exactly 255: the longest legal name */
    put(toolong, 17, 99); assert(caldera_fat_remove(&fs, toolong) == FAT_OK); strcpy(deleted[deleted_n++], toolong + 1);
    for (int k = 0; k < written_n; ++k) if (!strcmp(written[k].path, toolong + 1)) written[k].size = 0xFFFFFFFFu;
    /* removal: files, then empty directories; a non-empty directory is refused */
    { int a = caldera_fat_remove(&fs, "/newdir"), b = caldera_fat_remove(&fs, "/nothing"); if (a != FAT_E_NOTEMPTY || b != FAT_E_NOTFOUND) { printf("remove newdir=%d nothing=%d\n", a, b); abort(); } }
    for (int i = 0; i < 70; i += 2) { char p[96]; snprintf(p, sizeof p, "/newdir/generated file number %03d.dat", i); assert(caldera_fat_remove(&fs, p) == FAT_OK); strcpy(deleted[deleted_n++], p + 1); for (int k = 0; k < written_n; ++k) if (!strcmp(written[k].path, p + 1)) written[k].size = 0xFFFFFFFFu; }
    check_clean();
    put("/newdir/reuses a freed slot.txt", 50, 600);                      /* lands in a deleted slot */
    check_clean();
    for (int i = 1; i < 70; i += 2) { char p[96]; snprintf(p, sizeof p, "/newdir/generated file number %03d.dat", i); assert(caldera_fat_remove(&fs, p) == FAT_OK); strcpy(deleted[deleted_n++], p + 1); for (int k = 0; k < written_n; ++k) if (!strcmp(written[k].path, p + 1)) written[k].size = 0xFFFFFFFFu; }
    assert(caldera_fat_remove(&fs, "/newdir/reuses a freed slot.txt") == FAT_OK);
    strcpy(deleted[deleted_n++], "newdir/reuses a freed slot.txt");
    assert(caldera_fat_remove(&fs, "/newdir/sub dir with spaces") == FAT_E_NOTEMPTY);
    assert(caldera_fat_remove(&fs, "/newdir/sub dir with spaces/inner.bin") == FAT_OK); strcpy(deleted[deleted_n++], "newdir/sub dir with spaces/inner.bin");
    assert(caldera_fat_remove(&fs, "/newdir/sub dir with spaces") == FAT_OK && caldera_fat_remove(&fs, "/newdir") == FAT_OK);
    strcpy(deleted[deleted_n++], "newdir");
    assert(caldera_fat_remove(&fs, "/mixedcase.NAME.dat") == FAT_OK); strcpy(deleted[deleted_n++], "MixedCase.Name.dat");  /* an mtools-made long-name entry */
    assert(caldera_fat_remove(&fs, "/UPPER.DAT") == FAT_OK); strcpy(deleted[deleted_n++], "UPPER.DAT");
    assert(caldera_fat_remove(&fs, "/docs/deep/deeper/file.bin") == FAT_OK); strcpy(deleted[deleted_n++], "docs/deep/deeper/file.bin");
    assert(caldera_fat_remove(&fs, "/docs/deep/deeper") == FAT_OK && caldera_fat_remove(&fs, "/docs/deep") == FAT_OK);
    strcpy(deleted[deleted_n++], "docs/deep");
    check_clean();
    /* gone from the listing and from lookups */
    caldera_fat_info info;
    assert(caldera_fat_stat(&fs, "/UPPER.DAT", &info) == FAT_E_NOTFOUND && caldera_fat_stat(&fs, "/docs/deep", &info) == FAT_E_NOTFOUND);
    /* everything still readable after all that churn */
    for (int i = 0; i < manifest_n; ++i) {
        char p[330]; snprintf(p, sizeof p, "/%s", manifest[i].path);
        if (!strcmp(manifest[i].path, "UPPER.DAT") || !strcmp(manifest[i].path, "MixedCase.Name.dat") || !strcmp(manifest[i].path, "docs/deep/deeper/file.bin") || !strcmp(manifest[i].path, "empty.txt") || !strcmp(manifest[i].path, "HELLO.TXT")) continue;
        expect_file(p, manifest[i].size, manifest[i].seed);
    }
    (void)free0;
}

/* ---- positional writes ---- */
typedef struct { char path[96]; UINT8 *model; UINT32 size; } model_file;
static model_file models[4]; static int model_n;
static UINT64 wrng = 0x1234567887654321ull;
static UINT64 wr_rnd(void) { wrng ^= wrng << 13; wrng ^= wrng >> 7; wrng ^= wrng << 17; return wrng; }

static void model_check(const model_file *m) {
    static UINT8 got[200000];
    UINT32 n = 0xFFFF;
    assert(m->size <= sizeof got);
    int r = caldera_fat_read(&fs, m->path, 0, got, sizeof got, &n);
    if (r != FAT_OK || n != m->size || memcmp(got, m->model, m->size)) { printf("write_at model mismatch in %s: r=%d size %u vs %u\n", m->path, r, n, m->size); abort(); }
}

static void model_write(model_file *m, UINT64 off, const UINT8 *data, UINT32 len) {
    UINT32 w = 0xFFFF;
    int r = caldera_fat_write_at(&fs, m->path, off, data, len, &w);
    if (r != FAT_OK || w != len) { printf("write_at %s off=%llu len=%u -> %d (%u)\n", m->path, (unsigned long long)off, len, r, w); abort(); }
    if (off > m->size) memset(m->model + m->size, 0, off - m->size);                 /* the gap is zeros */
    memcpy(m->model + off, data, len);
    if (off + len > m->size) m->size = (UINT32)(off + len);
}

static void test_write_at(void) {
    caldera_fat_info info; UINT32 w;
    /* errors first: nothing is created or changed */
    assert(caldera_fat_write_at(&fs, "/no such file.bin", 0, "x", 1, &w) == FAT_E_NOTFOUND && w == 0);
    assert(caldera_fat_write_at(&fs, "/docs", 0, "x", 1, &w) == FAT_E_ISDIR && caldera_fat_write_at(&fs, "/HELLO.TXT", 0, 0, 5, &w) == FAT_E_ARG);
    assert(caldera_fat_write_at(&fs, "/HELLO.TXT", 0xFFFFFFF0ull, "0123456789abcdef0", 17, &w) == FAT_E_FULL);   /* would pass 4 GiB */
    assert(caldera_fat_write_at(&fs, "/HELLO.TXT", 0, "", 0, &w) == FAT_OK && w == 0);
    UINT64 free0 = free_clusters();

    /* a file written entirely through write_at, checked against a model after every operation */
    model_file *m = &models[model_n++];
    strcpy(m->path, "/positional writes.bin"); m->model = calloc(1, 200000); m->size = 0;
    assert(caldera_fat_write_file(&fs, m->path, "", 0) == FAT_OK);
    static UINT8 buf[4000];
    for (int i = 0; i < 4000; ++i) buf[i] = (UINT8)(i * 7 + 3);
    model_write(m, 0, buf, 1); model_check(m);                                         /* the first byte allocates the first cluster */
    model_write(m, 1, buf, 511); model_check(m);                                       /* exactly fills the cluster */
    model_write(m, 512, buf, 1); model_check(m);                                       /* the first byte of the second cluster */
    model_write(m, 511, buf, 2); model_check(m);                                       /* straddles two clusters */
    model_write(m, 100, buf, 50); model_check(m);                                      /* overwrite in the middle */
    model_write(m, 5000, buf, 100); model_check(m);                                    /* a hole: bytes 513..4999 must read as zero */
    assert(m->size == 5100 && m->model[4999] == 0 && m->model[2000] == 0);
    model_write(m, 5100, buf, 3000); model_check(m);                                   /* append across many clusters */
    model_write(m, 0, buf, 4000); model_check(m);                                      /* a big overwrite from the start */
    for (int i = 0; i < 2000; ++i) { UINT8 b = (UINT8)i; model_write(m, m->size, &b, 1); }   /* 2000 single-byte appends */
    model_check(m);
    for (int iter = 0; iter < 300; ++iter) {                                           /* random offsets (some far past the end), random lengths */
        UINT64 off = wr_rnd() % 3 == 0 ? m->size + wr_rnd() % 3000 : wr_rnd() % (m->size + 1);
        UINT32 len = 1 + (UINT32)(wr_rnd() % 2500);
        if (off + len > 150000) continue;
        for (UINT32 i = 0; i < len; ++i) buf[i % 4000] = (UINT8)wr_rnd();
        model_write(m, off, buf, len > 4000 ? 4000 : len);
        if (iter % 25 == 0) model_check(m);
    }
    model_check(m);
    check_clean();
    assert(caldera_fat_stat(&fs, m->path, &info) == FAT_OK && info.size == m->size);

    /* a file that started life with mtools-style content, extended with a hole, and a short file that grows from empty */
    put("/grow from existing.bin", 700, 61);
    for (int k = 0; k < written_n; ++k) if (!strcmp(written[k].path, "grow from existing.bin")) written[k].size = 0xFFFFFFFFu;   /* verified through its model instead */
    model_file *g = &models[model_n++];
    strcpy(g->path, "/grow from existing.bin"); g->model = calloc(1, 200000); g->size = 700;
    for (UINT32 i = 0; i < 700; ++i) g->model[i] = pat(61, i);
    model_write(g, 650, buf, 400); model_check(g);                                      /* partly overwrites, partly extends */
    model_write(g, 3000, buf, 10); model_check(g);                                      /* then a hole */
    check_clean();

    /* One call that cannot fit is atomic: it fails with FULL and the file, the free space and the FAT are exactly as before. */
    caldera_fat_report rep; assert(caldera_fat_check(&fs, scratch, sizeof scratch, &rep) == FAT_OK);
    UINT64 before = rep.free_clusters;
    UINT32 too_big = (UINT32)((rep.free_clusters + 20) * 512);
    UINT8 *huge = malloc(too_big); assert(huge); memset(huge, 0xAB, too_big);
    assert(caldera_fat_write_at(&fs, g->path, 4000, huge, too_big, &w) == FAT_E_FULL && w == 0);
    free(huge);
    assert(free_clusters() == before);                                                  /* every cluster it grabbed was given back */
    model_check(g);                                                                     /* contents and size unchanged */
    check_clean();
    /* ...and the same when the file starts empty, so the half-built chain has no predecessor to repair */
    assert(caldera_fat_write_file(&fs, "/empty target.bin", "", 0) == FAT_OK);
    huge = malloc(too_big); memset(huge, 0xCD, too_big);
    assert(caldera_fat_write_at(&fs, "/empty target.bin", 0, huge, too_big, &w) == FAT_E_FULL && w == 0);
    free(huge);
    caldera_fat_info ei; assert(caldera_fat_stat(&fs, "/empty target.bin", &ei) == FAT_OK && ei.size == 0 && ei.first_cluster == 0);
    assert(free_clusters() == before);
    assert(caldera_fat_remove(&fs, "/empty target.bin") == FAT_OK);
    check_clean();
    (void)free0;
}

static void test_space_accounting(void) {
    UINT64 before = free_clusters();
    UINT32 size = 100000;
    put("/space1.bin", size, 70);
    UINT64 after = free_clusters();
    assert(before - after == (size + 511) / 512);                  /* exactly the clusters needed, 512-byte clusters here */
    put("/space1.bin", 1, 71);
    assert(before - free_clusters() == 1);                          /* shrinking returns the rest */
    assert(caldera_fat_remove(&fs, "/space1.bin") == FAT_OK); strcpy(deleted[deleted_n++], "space1.bin");
    for (int k = 0; k < written_n; ++k) if (!strcmp(written[k].path, "space1.bin")) written[k].size = 0xFFFFFFFFu;
    assert(free_clusters() == before);                               /* and deleting returns everything */
}

static void test_full_disk(void) {
    /* fill the volume: the last write fails with FULL, leaves no leak, and the old contents survive */
    caldera_fat_report rep; assert(caldera_fat_check(&fs, scratch, sizeof scratch, &rep) == FAT_OK);
    UINT64 free_bytes = rep.free_clusters * 512;
    static UINT8 *big; big = malloc(free_bytes + 100000);
    assert(big);
    fill(big, 90, (UINT32)(free_bytes > 0xFFFFFFFFu ? 0xFFFFFFF0u : free_bytes + 100000));
    put("/HELLO.TXT", 14, 1);
    UINT64 before = free_clusters();
    assert(caldera_fat_write_file(&fs, "/too big.bin", big, (UINT32)(free_bytes + 100000)) == FAT_E_FULL);
    assert(free_clusters() == before);                               /* the failed write released everything it took */
    caldera_fat_info info; assert(caldera_fat_stat(&fs, "/too big.bin", &info) == FAT_E_NOTFOUND);
    assert(caldera_fat_write_file(&fs, "/HELLO.TXT", big, (UINT32)(free_bytes + 100000)) == FAT_E_FULL);  /* replacing fails safely too */
    expect_file("/HELLO.TXT", 14, 1);
    check_clean();
    free(big);
}

/* Copy the image to an unlinked temporary file. */
static int clone_image(int from) {
    char tmpl[] = "/tmp/caldera-fat-clone.XXXXXX";
    int to = mkstemp(tmpl);
    assert(to >= 0);
    unlink(tmpl);
    static char buf[1 << 20];
    off_t off = 0; ssize_t n;
    while ((n = pread(from, buf, sizeof buf, off)) > 0) { assert(pwrite(to, buf, (size_t)n, off) == n); off += n; }
    return to;
}

static void test_io_errors(void) {
    /* An I/O error anywhere must surface as an error code, never a crash or a hang, at every possible failing operation.
     * A failed write may leak clusters (cleanup I/O fails too; there is no journal), so this runs on a throwaway copy. */
    int real = fd;
    fd = clone_image(real);
    static UINT8 data[3000]; fill(data, 5, sizeof data);
    for (UINT64 k = 0; k < 60; ++k) {
        io_ops = 0; inject_after = k;
        int r = caldera_fat_write_file(&fs, "/io victim.dat", data, sizeof data);
        UINT32 n; caldera_fat_info info;
        int r2 = caldera_fat_read(&fs, "/big.bin", 0, data, 100, &n);
        int r3 = caldera_fat_stat(&fs, "/docs/readme.md", &info);
        inject_after = ~0ULL;
        assert(r == FAT_OK || r == FAT_E_IO);
        assert(r2 == FAT_OK || r2 == FAT_E_IO);
        assert(r3 == FAT_OK || r3 == FAT_E_IO);
        if (r != FAT_OK) { caldera_fat_remove(&fs, "/io victim.dat"); }
        caldera_fat_mount(&fs, &dev);                                  /* a fresh mount sees whatever reached the disk */
    }
    inject_after = ~0ULL;
    close(fd);
    fd = real;
    assert(caldera_fat_mount(&fs, &dev) == FAT_OK);                  /* back to the real image, untouched by the injections */
}

static void test_mount_rejects(void) {
    caldera_fat other;
    UINT8 *copy = malloc(512);
    assert(pread(fd, copy, 512, 0) == 512);
    UINT8 sector[512]; memcpy(sector, copy, 512);
    #define BREAK(offset, value) do { memcpy(copy, sector, 512); copy[offset] = value; assert(pwrite(fd, copy, 512, 0) == 512); caldera_fat_mount(&other, &dev); } while (0)
    BREAK(510, 0);       assert(caldera_fat_mount(&other, &dev) == FAT_E_FORMAT);   /* no boot signature */
    BREAK(12, 4);        assert(caldera_fat_mount(&other, &dev) == FAT_E_UNSUPPORTED); /* 1024-byte sectors */
    BREAK(13, 3);        assert(caldera_fat_mount(&other, &dev) == FAT_E_FORMAT);   /* sectors per cluster not a power of two */
    BREAK(16, 0);        assert(caldera_fat_mount(&other, &dev) == FAT_E_FORMAT);   /* no FATs */
    BREAK(17, 1);        assert(caldera_fat_mount(&other, &dev) == FAT_E_FORMAT);   /* a FAT16 root directory */
    BREAK(44, 1);        assert(caldera_fat_mount(&other, &dev) == FAT_E_FORMAT);   /* root cluster 1 */
    BREAK(32, 0xFF);     /* total sectors claims more than the device holds */
    memcpy(copy, sector, 512); copy[35] = 0x7F; assert(pwrite(fd, copy, 512, 0) == 512);
    assert(caldera_fat_mount(&other, &dev) == FAT_E_FORMAT);
    assert(caldera_fat_mount(&other, 0) == FAT_E_ARG && caldera_fat_mount(0, &dev) == FAT_E_ARG);
    memcpy(copy, sector, 512); assert(pwrite(fd, copy, 512, 0) == 512);           /* restore */
    assert(caldera_fat_mount(&other, &dev) == FAT_OK);
    caldera_blockdev ro = dev; ro.write = 0;                                      /* a read-only device mounts and refuses writes */
    assert(caldera_fat_mount(&other, &ro) == FAT_OK && caldera_fat_write_file(&other, "/x.txt", "x", 1) == FAT_E_READONLY);
    assert(caldera_fat_mkdir(&other, "/d") == FAT_E_READONLY && caldera_fat_remove(&other, "/HELLO.TXT") == FAT_E_READONLY);
    free(copy);
}

int main(int argc, char **argv) {
    assert(argc == 4);                                                            /* image, manifest, written.txt output prefix */
    fd = open(argv[1], O_RDWR);
    assert(fd >= 0);
    FILE *m = fopen(argv[2], "r");
    assert(m);
    char line[400];
    while (fgets(line, sizeof line, m)) {
        entry *e = &manifest[manifest_n++];
        char *sp2 = strrchr(line, ' '); *sp2 = 0; char *sp1 = strrchr(line, ' '); *sp1 = 0;
        strcpy(e->path, line); e->size = (UINT32)atoi(sp1 + 1); e->seed = (UINT64)atoi(sp2 + 1);
    }
    fclose(m);
    off_t bytes = lseek(fd, 0, SEEK_END);
    dev.read = dev_read; dev.write = dev_write; dev.sectors = (UINT64)bytes / 512; dev.ctx = 0;
    assert(caldera_fat_mount(&fs, &dev) == FAT_OK);
    printf("mounted: %u sectors/cluster, %u clusters\n", fs.sectors_per_cluster, fs.cluster_count);
    int small_clusters = fs.sectors_per_cluster == 1;
    test_read();
    if (small_clusters) {
        test_write();
        test_space_accounting();
        test_write_at();
        test_io_errors();
        test_mount_rejects();
        if (argc == 4 && strcmp(argv[3], "full") == 0) test_full_disk();
    } else {                                                                      /* big clusters: reads, plus a light write pass */
        put("/cluster4k.bin", 100000, 77); put("/docs/added.txt", 3, 78);
        assert(caldera_fat_mkdir(&fs, "/dir") == FAT_OK);
        put("/dir/a long name in a new directory.txt", 9000, 79);
        check_clean();
    }
    /* hand the results to mtools for independent verification */
    char path[512];
    snprintf(path, sizeof path, "%s.written", argv[1]);
    FILE *w = fopen(path, "w");
    int expected_files = 0;
    for (int i = written_n - 1; i >= 0; --i) {                                    /* the last write to each path is what is on disk */
        if (written[i].size == 0xFFFFFFFFu) continue;
        int later = 0, gone = 0;
        for (int k = i + 1; k < written_n; ++k) if (!strcmp(written[k].path, written[i].path)) later = 1;
        for (int k = 0; k < deleted_n; ++k) if (!strcmp(deleted[k], written[i].path)) gone = 1;
        if (later || gone) continue;
        fprintf(w, "%s %u %llu\n", written[i].path, written[i].size, (unsigned long long)written[i].seed);
        ++expected_files;
    }
    fclose(w);
    snprintf(path, sizeof path, "%s.models", argv[1]);
    FILE *mf = fopen(path, "w");
    for (int i = 0; i < model_n; ++i) {
        char mp[512]; snprintf(mp, sizeof mp, "%s.model%d", argv[1], i);
        FILE *o = fopen(mp, "wb"); fwrite(models[i].model, 1, models[i].size, o); fclose(o);
        fprintf(mf, "%s\t%s\n", models[i].path + 1, mp);
    }
    fclose(mf);
    snprintf(path, sizeof path, "%s.deleted", argv[1]);
    FILE *dl = fopen(path, "w");
    for (int i = 0; i < deleted_n; ++i) fprintf(dl, "%s\n", deleted[i]);
    fclose(dl);
    close(fd);
    printf("FAT32 driver tests passed (%d files left on disk, %d removed)\n", expected_files, deleted_n);
    return 0;
}
