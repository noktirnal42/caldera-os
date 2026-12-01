#include "fat.h"

#define SECTOR CALDERA_SECTOR_BYTES
#define EOC 0x0FFFFFF8u
#define BAD 0x0FFFFFF7u
#define ATTR_RO 0x01
#define ATTR_HIDDEN 0x02
#define ATTR_SYSTEM 0x04
#define ATTR_VOLUME 0x08
#define ATTR_DIR 0x10
#define ATTR_LFN 0x0F

static UINT32 le16(const UINT8 *p) { return p[0] | p[1] << 8; }
static UINT32 le32(const UINT8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (UINT32)p[3] << 24; }
static void put16(UINT8 *p, UINT32 v) { p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8); }
static void put32(UINT8 *p, UINT32 v) { p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8); p[2] = (UINT8)(v >> 16); p[3] = (UINT8)(v >> 24); }

static int rd(caldera_fat *fs, UINT64 sector, void *buf) { return caldera_blockdev_read(fs->dev, sector, 1, buf) == 0 ? FAT_OK : FAT_E_IO; }
static int wr(caldera_fat *fs, UINT64 sector, const void *buf) {
    if (fs->read_only || !fs->dev->write) return FAT_E_READONLY;
    return caldera_blockdev_write(fs->dev, sector, 1, buf) == 0 ? FAT_OK : FAT_E_IO;
}
static UINT64 cluster_sector(const caldera_fat *fs, UINT32 c) { return fs->data_start + (UINT64)(c - 2) * fs->sectors_per_cluster; }
static int valid_cluster(const caldera_fat *fs, UINT32 c) { return c >= 2 && c < fs->cluster_count + 2; }

int caldera_fat_mount(caldera_fat *fs, const caldera_blockdev *dev) {
    if (!fs || !dev || !dev->read) return FAT_E_ARG;
    UINT8 *z = (UINT8 *)fs;
    for (UINT64 i = 0; i < sizeof *fs; ++i) z[i] = 0;
    fs->dev = dev;
    fs->fat_cache_sector = ~0ULL;
    fs->read_only = dev->write == 0;
    fs->date = (UINT16)(((2026 - 1980) << 9) | (11 << 5) | 29);
    fs->time = (UINT16)(12 << 11);
    UINT8 b[SECTOR];
    if (rd(fs, 0, b) != FAT_OK) return FAT_E_IO;
    if (b[510] != 0x55 || b[511] != 0xAA) return FAT_E_FORMAT;
    UINT32 bps = le16(b + 11), spc = b[13], reserved = le16(b + 14), nfats = b[16], root_entries = le16(b + 17);
    UINT32 total16 = le16(b + 19), fat16 = le16(b + 22), total32 = le32(b + 32), fat32 = le32(b + 36);
    UINT32 root_cluster = le32(b + 44), fsinfo = le16(b + 48);
    if (bps != SECTOR) return FAT_E_UNSUPPORTED;
    if (!spc || (spc & (spc - 1)) || spc > 128 || reserved < 2 || (nfats != 1 && nfats != 2)) return FAT_E_FORMAT;
    if (root_entries != 0 || fat16 != 0 || fat32 == 0) return FAT_E_FORMAT;       /* FAT12/16 layouts are not supported */
    UINT64 total = total16 ? total16 : total32;
    if (total == 0 || total > dev->sectors) return FAT_E_FORMAT;
    UINT64 data_start = reserved + (UINT64)nfats * fat32;
    if (data_start >= total) return FAT_E_FORMAT;
    UINT64 clusters = (total - data_start) / spc;
    if (clusters < 65525 || clusters > 0x0FFFFFF5) return FAT_E_FORMAT;           /* by definition this is FAT32 only above 65524 clusters */
    if ((UINT64)fat32 * (SECTOR / 4) < clusters + 2) return FAT_E_FORMAT;           /* the FAT must cover every cluster */
    if (root_cluster < 2 || root_cluster >= clusters + 2) return FAT_E_FORMAT;
    fs->sectors_per_cluster = spc; fs->reserved_sectors = reserved; fs->fat_count = nfats; fs->fat_sectors = fat32;
    fs->root_cluster = root_cluster; fs->cluster_count = (UINT32)clusters;
    fs->fat_start = reserved; fs->data_start = data_start;
    fs->fsinfo_sector = fsinfo > 0 && fsinfo < reserved ? fsinfo : 0;
    fs->next_free_hint = 2;
    return FAT_OK;
}

/* ---- FAT access ---- */
static int fat_load(caldera_fat *fs, UINT64 sector) {
    if (fs->fat_cache_sector == sector) return FAT_OK;
    int r = rd(fs, sector, fs->fat_cache);
    if (r == FAT_OK) fs->fat_cache_sector = sector;
    return r;
}

static int fat_get(caldera_fat *fs, UINT32 cluster, UINT32 *next) {
    if (!valid_cluster(fs, cluster)) return FAT_E_CORRUPT;
    UINT64 sec = fs->fat_start + (cluster * 4u) / SECTOR;
    int r = fat_load(fs, sec);
    if (r != FAT_OK) return r;
    *next = le32(fs->fat_cache + (cluster * 4u) % SECTOR) & 0x0FFFFFFF;
    return FAT_OK;
}

static int fat_set(caldera_fat *fs, UINT32 cluster, UINT32 value) {
    if (!valid_cluster(fs, cluster)) return FAT_E_CORRUPT;
    UINT64 rel = (cluster * 4u) / SECTOR;
    int r = fat_load(fs, fs->fat_start + rel);
    if (r != FAT_OK) return r;
    UINT8 *e = fs->fat_cache + (cluster * 4u) % SECTOR;
    put32(e, (le32(e) & 0xF0000000u) | (value & 0x0FFFFFFF));           /* the top four bits are reserved: keep them */
    for (UINT32 copy = 0; copy < fs->fat_count; ++copy) {
        r = wr(fs, fs->fat_start + (UINT64)copy * fs->fat_sectors + rel, fs->fat_cache);
        if (r != FAT_OK) { fs->fat_cache_sector = ~0ULL; return r; }
    }
    return FAT_OK;
}

static int is_eoc(UINT32 v) { return v >= EOC; }

/* Follow a chain one step: *next is the following cluster, 0 at the end of the chain. */
static int chain_next(caldera_fat *fs, UINT32 cluster, UINT32 *next) {
    UINT32 v;
    int r = fat_get(fs, cluster, &v);
    if (r != FAT_OK) return r;
    if (is_eoc(v)) { *next = 0; return FAT_OK; }
    if (!valid_cluster(fs, v) || v == BAD) return FAT_E_CORRUPT;
    *next = v;
    return FAT_OK;
}

static int zero_cluster(caldera_fat *fs, UINT32 c) {
    UINT8 z[SECTOR];
    for (UINT32 i = 0; i < SECTOR; ++i) z[i] = 0;
    for (UINT32 s = 0; s < fs->sectors_per_cluster; ++s) { int r = wr(fs, cluster_sector(fs, c) + s, z); if (r != FAT_OK) return r; }
    return FAT_OK;
}

/* Take a free cluster and mark it end-of-chain, linking it after `after` when nonzero. */
static int alloc_cluster(caldera_fat *fs, UINT32 after, UINT32 *out) {
    UINT32 total = fs->cluster_count, start = fs->next_free_hint;
    if (start < 2 || start >= total + 2) start = 2;
    for (UINT32 n = 0; n < total; ++n) {
        UINT32 c = 2 + (start - 2 + n) % total, v;
        int r = fat_get(fs, c, &v);
        if (r != FAT_OK) return r;
        if (v != 0) continue;
        r = fat_set(fs, c, 0x0FFFFFFF);
        if (r == FAT_OK && after) r = fat_set(fs, after, c);
        if (r != FAT_OK) return r;
        fs->next_free_hint = c + 1;
        fs->dirty_fsinfo = 1;
        *out = c;
        return FAT_OK;
    }
    return FAT_E_FULL;
}

static int free_chain(caldera_fat *fs, UINT32 first) {
    UINT32 guard = 0;
    while (first) {
        UINT32 next;
        int r = chain_next(fs, first, &next);
        if (r != FAT_OK) return r;
        r = fat_set(fs, first, 0);
        if (r != FAT_OK) return r;
        if (first < fs->next_free_hint) fs->next_free_hint = first;
        first = next;
        if (++guard > fs->cluster_count) return FAT_E_CORRUPT;   /* a loop */
    }
    fs->dirty_fsinfo = 1;
    return FAT_OK;
}

/* FSInfo free counts are hints; after we change the FAT they are stale, so mark them unknown (as the spec allows). */
static int flush_fsinfo(caldera_fat *fs) {
    if (!fs->dirty_fsinfo || !fs->fsinfo_sector) { fs->dirty_fsinfo = 0; return FAT_OK; }
    UINT8 b[SECTOR];
    int r = rd(fs, fs->fsinfo_sector, b);
    if (r != FAT_OK) return r;
    if (le32(b) == 0x41615252u && le32(b + 484) == 0x61417272u) {
        put32(b + 488, 0xFFFFFFFFu); put32(b + 492, 0xFFFFFFFFu);
        r = wr(fs, fs->fsinfo_sector, b);
        if (r != FAT_OK) return r;
    }
    fs->dirty_fsinfo = 0;
    return FAT_OK;
}

/* ---- directory iteration ---- */
typedef struct {
    UINT32 first, cluster, sector_in_cluster, index;   /* position of the loaded sector and the next entry in it */
    UINT32 entry_no;                                  /* ordinal of the entry returned last */
    UINT32 clusters_walked;                           /* guards against a directory whose chain loops */
    int loaded;
    UINT64 sector;
    UINT8 buf[SECTOR];
} diter;

static int it_open(caldera_fat *fs, diter *it, UINT32 first) {
    (void)fs;
    it->first = it->cluster = first; it->sector_in_cluster = 0; it->index = 16; it->entry_no = 0xFFFFFFFFu; it->loaded = 0; it->sector = 0; it->clusters_walked = 0;
    return FAT_OK;
}

/* Next 32-byte slot (including deleted and free ones). Returns 1 with *e set, 0 at the end of the directory. */
static int it_next(caldera_fat *fs, diter *it, UINT8 **e, int *error) {
    *error = FAT_OK;
    if (it->index >= 16) {
        if (it->loaded) {                                      /* moving past the loaded sector */
            if (++it->sector_in_cluster >= fs->sectors_per_cluster) {
                UINT32 next;
                int r = chain_next(fs, it->cluster, &next);
                if (r != FAT_OK) { *error = r; return 0; }
                if (!next) { it->loaded = 0; it->index = 16; return 0; }
                if (++it->clusters_walked > fs->cluster_count) { *error = FAT_E_CORRUPT; return 0; }
                it->cluster = next; it->sector_in_cluster = 0;
            }
        }
        it->sector = cluster_sector(fs, it->cluster) + it->sector_in_cluster;
        int r = rd(fs, it->sector, it->buf);
        if (r != FAT_OK) { *error = r; return 0; }
        it->loaded = 1; it->index = 0;
    }
    *e = it->buf + it->index * 32;
    ++it->index; ++it->entry_no;
    return 1;
}

/* ---- names ---- */
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int name_eq(const char *a, const char *b) {
    while (*a && *b) { if (upper((UINT8)*a) != upper((UINT8)*b)) return 0; ++a; ++b; }
    return *a == 0 && *b == 0;
}

static UINT8 short_checksum(const UINT8 *name11) {
    UINT8 sum = 0;
    for (int i = 0; i < 11; ++i) sum = (UINT8)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + name11[i]);
    return sum;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* `nt` is the directory entry's case byte: 0x08 shows the base name in lower case, 0x10 the extension (as Windows,
 * Linux and mtools write names such as "readme.txt" without a long-name entry). */
static void short_to_text(const UINT8 *e, UINT8 nt, char *out) {
    int n = 0;
    for (int i = 0; i < 8 && e[i] != ' '; ++i) { int c = i == 0 && e[0] == 0x05 ? 0xE5 : e[i]; out[n++] = (char)((nt & 0x08) ? lower(c) : c); }
    if (e[8] != ' ') { out[n++] = '.'; for (int i = 8; i < 11 && e[i] != ' '; ++i) out[n++] = (char)((nt & 0x10) ? lower(e[i]) : e[i]); }
    out[n] = 0;
}

/* Append UTF-16 unit as UTF-8 (BMP only); returns the new length or -1 if it does not fit. */
static int put_utf8(char *out, int n, UINT32 u) {
    if (u < 0x80) { if (n + 1 >= (int)CALDERA_FAT_NAME_MAX + 1) return -1; out[n++] = (char)u; }
    else if (u < 0x800) { if (n + 2 >= (int)CALDERA_FAT_NAME_MAX + 1) return -1; out[n++] = (char)(0xC0 | u >> 6); out[n++] = (char)(0x80 | (u & 63)); }
    else { if (n + 3 >= (int)CALDERA_FAT_NAME_MAX + 1) return -1; out[n++] = (char)(0xE0 | u >> 12); out[n++] = (char)(0x80 | ((u >> 6) & 63)); out[n++] = (char)(0x80 | (u & 63)); }
    return n;
}

static const UINT8 LFN_OFFSETS[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

/* A scan result for one directory entry, with its long name assembled. */
typedef struct {
    caldera_fat_info info;
    UINT32 first_slot, slot_count;     /* ordinals of the first LFN slot (or the short slot) and how many slots the entry uses */
    UINT32 short_slot;                 /* ordinal of the short entry */
    UINT8 short_name[11];
} found;

/* Walk a directory, calling `visit` for each live entry. visit returns nonzero to stop. */
typedef int (*visit_fn)(void *ctx, const found *f, diter *it);

static int scan_dir(caldera_fat *fs, UINT32 dir_cluster, visit_fn visit, void *ctx) {
    diter it;
    it_open(fs, &it, dir_cluster);
    UINT16 lfn[CALDERA_FAT_NAME_MAX + 13];
    UINT32 lfn_units = 0, lfn_first_slot = 0, lfn_expect = 0;
    UINT8 lfn_sum = 0;
    int have_lfn = 0, err;
    UINT8 *e;
    UINT32 steps = 0;
    while (it_next(fs, &it, &e, &err)) {
        if (++steps > 0x4000000u) return FAT_E_CORRUPT;
        if (e[0] == 0x00) return FAT_OK;                      /* end of directory */
        if (e[0] == 0xE5) { have_lfn = 0; continue; }
        if (e[11] == ATTR_LFN) {
            UINT32 seq = e[0] & 0x1F;
            if (e[0] & 0x40) { have_lfn = 1; lfn_expect = seq; lfn_sum = e[13]; lfn_first_slot = it.entry_no; lfn_units = seq * 13; }
            else if (!have_lfn || seq != lfn_expect - 1 || e[13] != lfn_sum) { have_lfn = 0; continue; }
            else lfn_expect = seq;
            if (!have_lfn || seq == 0 || seq > 20) { have_lfn = 0; continue; }
            for (UINT32 i = 0; i < 13; ++i) lfn[(seq - 1) * 13 + i] = (UINT16)le16(e + LFN_OFFSETS[i]);
            continue;
        }
        if (e[11] & ATTR_VOLUME) { have_lfn = 0; continue; }
        found f;
        for (int i = 0; i < 11; ++i) f.short_name[i] = e[i];
        f.short_slot = it.entry_no;
        f.slot_count = 1; f.first_slot = it.entry_no;
        short_to_text(e, e[12], f.info.name);
        if (have_lfn && lfn_expect == 1 && short_checksum(e) == lfn_sum) {       /* a complete, matching long name */
            int n = 0, ok = 1;
            for (UINT32 i = 0; i < lfn_units && ok; ++i) {
                if (lfn[i] == 0) break;
                if (lfn[i] == 0xFFFF) continue;
                n = put_utf8(f.info.name, n, lfn[i]);
                if (n < 0) ok = 0;
            }
            if (ok) { f.info.name[n] = 0; f.first_slot = lfn_first_slot; f.slot_count = it.entry_no - lfn_first_slot + 1; }
            else short_to_text(e, e[12], f.info.name);
        }
        have_lfn = 0;
        f.info.attr = e[11];
        f.info.size = le32(e + 28);
        f.info.first_cluster = le16(e + 26) | (UINT32)le16(e + 20) << 16;
        f.info.ctime = (UINT16)le16(e + 14); f.info.cdate = (UINT16)le16(e + 16); f.info.wtime = (UINT16)le16(e + 22); f.info.wdate = (UINT16)le16(e + 24);
        if (visit(ctx, &f, &it)) return FAT_OK;
    }
    return err;
}

/* ---- path resolution ---- */
typedef struct { const char *name; found result; int hit; } lookup_ctx;
static int lookup_visit(void *c, const found *f, diter *it) {
    (void)it;
    lookup_ctx *l = c;
    char shortname[16];
    short_to_text(f->short_name, 0, shortname);
    if (name_eq(f->info.name, l->name) || name_eq(shortname, l->name)) { l->result = *f; l->hit = 1; return 1; }
    return 0;
}

static int find_in(caldera_fat *fs, UINT32 dir, const char *name, found *out) {
    lookup_ctx l; l.name = name; l.hit = 0; { UINT8 *z = (UINT8 *)&l.result; for (UINT64 i = 0; i < sizeof l.result; ++i) z[i] = 0; }
    int r = scan_dir(fs, dir, lookup_visit, &l);
    if (r != FAT_OK) return r;
    if (!l.hit) return FAT_E_NOTFOUND;
    *out = l.result;
    return FAT_OK;
}

/* Split off the next component of a path (after leading slashes). Returns its length, 0 at the end. */
static UINT32 component(const char **p, char *out) {
    while (**p == '/') ++*p;
    UINT32 n = 0;
    while (**p && **p != '/') { if (n >= CALDERA_FAT_NAME_MAX) return 0xFFFFFFFFu; out[n++] = *(*p)++; }
    out[n] = 0;
    return n;
}

/* Resolve all but the last component; *leaf gets the last name and *parent its directory's first cluster. */
static int resolve_parent(caldera_fat *fs, const char *path, UINT32 *parent, char *leaf) {
    if (!path || path[0] != '/') return FAT_E_ARG;
    UINT32 dir = fs->root_cluster;
    const char *p = path;
    char name[CALDERA_FAT_NAME_MAX + 1], next[CALDERA_FAT_NAME_MAX + 1];
    UINT32 n = component(&p, name);
    if (n == 0xFFFFFFFFu) return FAT_E_NAME;
    if (n == 0) return FAT_E_ARG;                                  /* the root itself has no parent */
    for (;;) {
        const char *peek = p;
        UINT32 m = component(&peek, next);
        if (m == 0xFFFFFFFFu) return FAT_E_NAME;
        if (m == 0) break;                                         /* `name` was the last component */
        found f;
        int r = find_in(fs, dir, name, &f);
        if (r != FAT_OK) return r;
        if (!(f.info.attr & ATTR_DIR)) return FAT_E_NOTDIR;
        dir = f.info.first_cluster ? f.info.first_cluster : fs->root_cluster;     /* ".." to the root is stored as cluster 0 */
        for (UINT32 i = 0; i <= m; ++i) name[i] = next[i];
        p = peek;
    }
    *parent = dir;
    UINT32 k = 0;
    while (name[k]) { leaf[k] = name[k]; ++k; }
    leaf[k] = 0;
    return FAT_OK;
}

int caldera_fat_stat(caldera_fat *fs, const char *path, caldera_fat_info *info) {
    if (!fs || !fs->dev || !path || !info) return FAT_E_ARG;
    const char *p = path;
    char tmp[CALDERA_FAT_NAME_MAX + 1];
    if (path[0] == '/' && component(&p, tmp) == 0) {               /* the root directory */
        for (UINT32 i = 0; i < 2; ++i) info->name[i] = i ? 0 : '/';
        info->size = 0; info->attr = ATTR_DIR; info->first_cluster = fs->root_cluster; info->wdate = info->wtime = info->cdate = info->ctime = 0;
        return FAT_OK;
    }
    UINT32 dir;
    char leaf[CALDERA_FAT_NAME_MAX + 1];
    int r = resolve_parent(fs, path, &dir, leaf);
    if (r != FAT_OK) return r;
    found f;
    r = find_in(fs, dir, leaf, &f);
    if (r != FAT_OK) return r;
    *info = f.info;
    return FAT_OK;
}

typedef struct { caldera_fat_list_fn fn; void *ctx; } list_ctx;
static int list_visit(void *c, const found *f, diter *it) {
    (void)it;
    list_ctx *l = c;
    if (f->short_name[0] == '.' ) return 0;                        /* skip "." and ".." */
    return l->fn(l->ctx, &f->info);
}

int caldera_fat_list(caldera_fat *fs, const char *dir, caldera_fat_list_fn fn, void *ctx) {
    if (!fs || !fs->dev || !dir || !fn) return FAT_E_ARG;
    caldera_fat_info info;
    int r = caldera_fat_stat(fs, dir, &info);
    if (r != FAT_OK) return r;
    if (!(info.attr & ATTR_DIR)) return FAT_E_NOTDIR;
    list_ctx l = { fn, ctx };
    return scan_dir(fs, info.first_cluster ? info.first_cluster : fs->root_cluster, list_visit, &l);
}

int caldera_fat_read(caldera_fat *fs, const char *path, UINT64 offset, void *buffer, UINT32 length, UINT32 *done) {
    if (!fs || !fs->dev || !path || (!buffer && length) || !done) return FAT_E_ARG;
    *done = 0;
    caldera_fat_info info;
    int r = caldera_fat_stat(fs, path, &info);
    if (r != FAT_OK) return r;
    if (info.attr & ATTR_DIR) return FAT_E_ISDIR;
    if (offset >= info.size || length == 0) return FAT_OK;
    UINT64 want = info.size - offset < length ? info.size - offset : length;
    UINT32 cluster_bytes = fs->sectors_per_cluster * SECTOR;
    UINT32 cluster = info.first_cluster;
    if (!cluster) return FAT_E_CORRUPT;
    for (UINT64 skip = offset / cluster_bytes; skip; --skip) {
        UINT32 next;
        r = chain_next(fs, cluster, &next);
        if (r != FAT_OK) return r;
        if (!next) return FAT_E_CORRUPT;                           /* chain shorter than the file size says */
        cluster = next;
    }
    UINT64 pos = offset % cluster_bytes;
    UINT8 *out = buffer;
    UINT8 sec[SECTOR];
    UINT64 got = 0;
    while (got < want) {
        for (UINT32 s = (UINT32)(pos / SECTOR); s < fs->sectors_per_cluster && got < want; ++s) {
            r = rd(fs, cluster_sector(fs, cluster) + s, sec);
            if (r != FAT_OK) return r;
            UINT32 from = (UINT32)(pos % SECTOR), n = SECTOR - from;
            if (n > want - got) n = (UINT32)(want - got);
            for (UINT32 i = 0; i < n; ++i) out[got + i] = sec[from + i];
            got += n; pos += n;
        }
        pos = 0;
        if (got < want) {
            UINT32 next;
            r = chain_next(fs, cluster, &next);
            if (r != FAT_OK) return r;
            if (!next) return FAT_E_CORRUPT;
            cluster = next;
        }
    }
    *done = (UINT32)got;
    return FAT_OK;
}

/* ---- creating entries ---- */
static int valid_long_name(const char *n) {
    UINT32 len = 0;
    if (!n[0]) return 0;
    for (; n[len]; ++len) {
        UINT8 c = (UINT8)n[len];
        if (c < 0x20 || c > 0x7E || c == '"' || c == '*' || c == '/' || c == ':' || c == '<' || c == '>' || c == '?' || c == '\\' || c == '|') return 0;
        if (len >= CALDERA_FAT_NAME_MAX) return 0;
    }
    if (n[len - 1] == ' ' || n[len - 1] == '.') return 0;
    if (n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2]))) return 0;
    return 1;
}

static int short_char_ok(UINT8 c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '!' || c == '#' || c == '$' || c == '%' || c == '&' || c == '\'' ||
           c == '(' || c == ')' || c == '-' || c == '@' || c == '^' || c == '_' || c == '`' || c == '{' || c == '}' || c == '~';
}

/* Does `n` fit 8.3 as it is, using the NT case flags if a part is entirely lower case? If so fill name11 and *nt.
 * A part that mixes cases ("Readme") cannot be stored short-only and needs a long name. */
static int exact_short(const char *n, UINT8 *name11, UINT8 *nt) {
    for (int i = 0; i < 11; ++i) name11[i] = ' ';
    *nt = 0;
    UINT32 base = 0, i = 0;
    int base_lower = 0, base_upper = 0, ext_lower = 0, ext_upper = 0;
    while (n[i] && n[i] != '.') {
        UINT8 c = (UINT8)n[i];
        if (base >= 8 || !short_char_ok((UINT8)upper(c))) return 0;
        if (c >= 'a' && c <= 'z') base_lower = 1; else if (c >= 'A' && c <= 'Z') base_upper = 1;
        name11[base++] = (UINT8)upper(c); ++i;
    }
    if (base == 0) return 0;
    if (n[i] == '.') {
        ++i;
        UINT32 ext = 0;
        while (n[i]) {
            UINT8 c = (UINT8)n[i];
            if (ext >= 3 || !short_char_ok((UINT8)upper(c))) return 0;
            if (c >= 'a' && c <= 'z') ext_lower = 1; else if (c >= 'A' && c <= 'Z') ext_upper = 1;
            name11[8 + ext++] = (UINT8)upper(c); ++i;
        }
        if (ext == 0) return 0;
    }
    if ((base_lower && base_upper) || (ext_lower && ext_upper)) return 0;
    if (base_lower) *nt |= 0x08;
    if (ext_lower) *nt |= 0x10;
    return 1;
}

typedef struct { UINT8 name11[11]; int hit; } alias_ctx;
static int alias_visit(void *c, const found *f, diter *it) {
    (void)it;
    alias_ctx *a = c;
    for (int i = 0; i < 11; ++i) if (f->short_name[i] != a->name11[i]) return 0;
    a->hit = 1;
    return 1;
}

/* Build a unique "BASIS~N.EXT" alias for a long name (the convention readers expect). */
static int make_alias(caldera_fat *fs, UINT32 dir, const char *name, UINT8 *name11) {
    UINT8 base[8], ext[3];
    UINT32 nb = 0, ne = 0;
    const char *dot = 0;
    for (const char *p = name; *p; ++p) if (*p == '.') dot = p;
    for (const char *p = name; *p && p != dot; ++p) {
        UINT8 c = (UINT8)upper((UINT8)*p);
        if (c == ' ' || c == '.') continue;
        if (!short_char_ok(c)) c = '_';
        if (nb < 6) base[nb++] = c;
    }
    if (dot) for (const char *p = dot + 1; *p; ++p) {
        UINT8 c = (UINT8)upper((UINT8)*p);
        if (c == ' ') continue;
        if (!short_char_ok(c)) c = '_';
        if (ne < 3) ext[ne++] = c;
    }
    if (nb == 0) base[nb++] = '_';
    for (UINT32 tail = 1; tail < 1000000; ++tail) {
        char digits[8]; UINT32 nd = 0;
        for (UINT32 t = tail; t; t /= 10) digits[nd++] = (char)('0' + t % 10);
        UINT32 keep = 7 - nd; if (keep > nb) keep = nb;
        for (int i = 0; i < 11; ++i) name11[i] = ' ';
        UINT32 k = 0;
        for (; k < keep; ++k) name11[k] = base[k];
        name11[k++] = '~';
        while (nd) name11[k++] = (UINT8)digits[--nd];
        for (UINT32 i = 0; i < ne; ++i) name11[8 + i] = ext[i];
        alias_ctx a; for (int i = 0; i < 11; ++i) a.name11[i] = name11[i]; a.hit = 0;
        int r = scan_dir(fs, dir, alias_visit, &a);
        if (r != FAT_OK) return r;
        if (!a.hit) return FAT_OK;
    }
    return FAT_E_FULL;
}

/* Find `slots` consecutive free slots in a directory, extending it by one cluster if needed. Returns the ordinal of the first. */
static int find_slots(caldera_fat *fs, UINT32 dir, UINT32 slots, UINT32 *first_ordinal) {
    diter it;
    it_open(fs, &it, dir);
    UINT32 run = 0, run_start = 0, last_cluster = dir;
    int err;
    UINT8 *e;
    while (it_next(fs, &it, &e, &err)) {
        last_cluster = it.cluster;
        if (e[0] == 0x00 || e[0] == 0xE5) {                         /* free: deleted, or past the end marker */
            if (run == 0) run_start = it.entry_no;
            if (++run == slots) { *first_ordinal = run_start; return FAT_OK; }
        } else run = 0;
    }
    if (err != FAT_OK) return err;
    /* No room: grow the directory. The run may continue into the new cluster. */
    UINT32 fresh;
    int r = alloc_cluster(fs, last_cluster, &fresh);
    if (r != FAT_OK) return r;
    r = zero_cluster(fs, fresh);
    if (r != FAT_OK) return r;
    UINT32 per_cluster = fs->sectors_per_cluster * 16;
    UINT32 total_before = it.entry_no + 1;                           /* entries that existed before the new cluster */
    if (run == 0) run_start = total_before;
    if (run_start + slots > total_before + per_cluster) return FAT_E_FULL;
    *first_ordinal = run_start;
    return FAT_OK;
}

/* Read or write the 32-byte slot with the given ordinal in a directory. */
static int slot_access(caldera_fat *fs, UINT32 dir, UINT32 ordinal, UINT8 *entry, int write) {
    UINT32 per_cluster = fs->sectors_per_cluster * 16, cluster = dir;
    for (UINT32 skip = ordinal / per_cluster; skip; --skip) {
        UINT32 next;
        int r = chain_next(fs, cluster, &next);
        if (r != FAT_OK) return r;
        if (!next) return FAT_E_CORRUPT;
        cluster = next;
    }
    UINT32 in_cluster = ordinal % per_cluster;
    UINT64 sector = cluster_sector(fs, cluster) + in_cluster / 16;
    UINT8 buf[SECTOR];
    int r = rd(fs, sector, buf);
    if (r != FAT_OK) return r;
    UINT8 *slot = buf + (in_cluster % 16) * 32;
    if (write) { for (int i = 0; i < 32; ++i) slot[i] = entry[i]; return wr(fs, sector, buf); }
    for (int i = 0; i < 32; ++i) entry[i] = slot[i];
    return FAT_OK;
}

static int add_entry(caldera_fat *fs, UINT32 dir, const char *name, UINT8 attr, UINT32 first_cluster, UINT32 size) {
    UINT8 name11[11], nt = 0;
    UINT32 name_len = 0;
    while (name[name_len]) ++name_len;
    int need_lfn = !exact_short(name, name11, &nt);
    UINT32 lfn_slots = need_lfn ? (name_len + 12) / 13 : 0;
    if (need_lfn) { int r = make_alias(fs, dir, name, name11); if (r != FAT_OK) return r; }
    UINT32 first;
    int r = find_slots(fs, dir, lfn_slots + 1, &first);
    if (r != FAT_OK) return r;
    UINT8 sum = short_checksum(name11);
    for (UINT32 k = 0; k < lfn_slots; ++k) {                       /* long-name slots, last piece first */
        UINT32 seq = lfn_slots - k;
        UINT8 e[32];
        for (int i = 0; i < 32; ++i) e[i] = 0;
        e[0] = (UINT8)(seq | (k == 0 ? 0x40 : 0));
        e[11] = ATTR_LFN; e[13] = sum;
        for (UINT32 i = 0; i < 13; ++i) {
            UINT32 idx = (seq - 1) * 13 + i, unit = idx < name_len ? (UINT8)name[idx] : idx == name_len ? 0 : 0xFFFF;
            put16(e + LFN_OFFSETS[i], unit);
        }
        r = slot_access(fs, dir, first + k, e, 1);
        if (r != FAT_OK) return r;
    }
    UINT8 e[32];
    for (int i = 0; i < 32; ++i) e[i] = 0;
    for (int i = 0; i < 11; ++i) e[i] = name11[i];
    e[11] = attr;
    e[12] = nt;
    put16(e + 14, fs->time); put16(e + 16, fs->date); put16(e + 18, fs->date); put16(e + 22, fs->time); put16(e + 24, fs->date);
    put16(e + 20, first_cluster >> 16); put16(e + 26, first_cluster & 0xFFFF); put32(e + 28, size);
    return slot_access(fs, dir, first + lfn_slots, e, 1);
}

/* ---- file data ---- */
static int write_chain(caldera_fat *fs, const UINT8 *data, UINT32 length, UINT32 *first) {
    *first = 0;
    if (length == 0) return FAT_OK;
    UINT32 cluster_bytes = fs->sectors_per_cluster * SECTOR, prev = 0, done = 0;
    while (done < length) {
        UINT32 c;
        int r = alloc_cluster(fs, prev, &c);
        if (r != FAT_OK) { if (*first) free_chain(fs, *first); *first = 0; return r; }
        if (!*first) *first = c;
        UINT8 sec[SECTOR];
        for (UINT32 s = 0; s < fs->sectors_per_cluster; ++s) {
            UINT32 n = length - done < SECTOR ? length - done : SECTOR;
            if (done >= length) n = 0;
            for (UINT32 i = 0; i < SECTOR; ++i) sec[i] = i < n ? data[done + i] : 0;
            r = wr(fs, cluster_sector(fs, c) + s, sec);
            if (r != FAT_OK) { free_chain(fs, *first); *first = 0; return r; }
            done += n;
        }
        (void)cluster_bytes;
        prev = c;
    }
    return FAT_OK;
}

static int update_entry(caldera_fat *fs, UINT32 dir, const found *f, UINT32 first_cluster, UINT32 size) {
    UINT8 e[32];
    int r = slot_access(fs, dir, f->short_slot, e, 0);
    if (r != FAT_OK) return r;
    put16(e + 20, first_cluster >> 16); put16(e + 26, first_cluster & 0xFFFF); put32(e + 28, size);
    put16(e + 22, fs->time); put16(e + 24, fs->date);
    return slot_access(fs, dir, f->short_slot, e, 1);
}

int caldera_fat_write_file(caldera_fat *fs, const char *path, const void *data, UINT32 length) {
    if (!fs || !fs->dev || !path || (!data && length)) return FAT_E_ARG;
    if (fs->read_only) return FAT_E_READONLY;
    UINT32 dir;
    char leaf[CALDERA_FAT_NAME_MAX + 1];
    int r = resolve_parent(fs, path, &dir, leaf);
    if (r != FAT_OK) return r;
    if (!valid_long_name(leaf)) return FAT_E_NAME;
    found f;
    r = find_in(fs, dir, leaf, &f);
    UINT32 first;
    if (r == FAT_OK) {
        if (f.info.attr & ATTR_DIR) return FAT_E_ISDIR;
        if (f.info.attr & ATTR_RO) return FAT_E_READONLY;
        r = write_chain(fs, data, length, &first);                   /* new data first ... */
        if (r != FAT_OK) return r;
        r = update_entry(fs, dir, &f, first, length);
        if (r != FAT_OK) { if (first) free_chain(fs, first); return r; }
        if (f.info.first_cluster) r = free_chain(fs, f.info.first_cluster);   /* ... then release the old chain */
    } else if (r == FAT_E_NOTFOUND) {
        r = write_chain(fs, data, length, &first);
        if (r != FAT_OK) return r;
        r = add_entry(fs, dir, leaf, 0x20, first, length);
        if (r != FAT_OK && first) free_chain(fs, first);
    }
    int fr = flush_fsinfo(fs);
    return r != FAT_OK ? r : fr;
}

/* Zero or fill [from, to) of a cluster's bytes, reading and rewriting whole sectors as needed. `data` is null to write zeros. */
static int cluster_write(caldera_fat *fs, UINT32 cluster, UINT32 from, UINT32 to, const UINT8 *data) {
    UINT8 sec[SECTOR];
    while (from < to) {
        UINT32 s = from / SECTOR, in = from % SECTOR, n = SECTOR - in;
        if (n > to - from) n = to - from;
        UINT64 sector = cluster_sector(fs, cluster) + s;
        int r = in == 0 && n == SECTOR ? FAT_OK : rd(fs, sector, sec);       /* a whole sector needs no read first */
        if (r != FAT_OK) return r;
        for (UINT32 i = 0; i < n; ++i) sec[in + i] = data ? data[i] : 0;
        r = wr(fs, sector, sec);
        if (r != FAT_OK) return r;
        if (data) data += n;
        from += n;
    }
    return FAT_OK;
}

int caldera_fat_write_at(caldera_fat *fs, const char *path, UINT64 offset, const void *data, UINT32 length, UINT32 *written) {
    if (!fs || !fs->dev || !path || !written || (!data && length)) return FAT_E_ARG;
    *written = 0;
    if (fs->read_only) return FAT_E_READONLY;
    UINT32 dir;
    char leaf[CALDERA_FAT_NAME_MAX + 1];
    int r = resolve_parent(fs, path, &dir, leaf);
    if (r != FAT_OK) return r;
    found f;
    r = find_in(fs, dir, leaf, &f);
    if (r != FAT_OK) return r;
    if (f.info.attr & ATTR_DIR) return FAT_E_ISDIR;
    if (f.info.attr & ATTR_RO) return FAT_E_READONLY;
    if (length == 0) return FAT_OK;
    UINT64 old_size = f.info.size, end = offset + length;
    if (end > 0xFFFFFFFFull || end < offset) return FAT_E_FULL;
    UINT64 new_size = end > old_size ? end : old_size;
    UINT32 cb = fs->sectors_per_cluster * SECTOR;
    UINT32 need = (UINT32)((new_size + cb - 1) / cb);
    UINT32 first = f.info.first_cluster, cluster = first, tail = 0, first_new = 0, idx = 0;
    /* Walk the existing chain, extending it with zeroed clusters where the new size needs more. */
    UINT64 data_done = 0;
    UINT32 stop_idx = (UINT32)((end + cb - 1) / cb);                          /* clusters up to the last byte written */
    UINT64 zero_from = old_size < offset ? old_size : offset;                 /* the gap [old_size, offset) must read as zero */
    for (; idx < need; ++idx) {
        if (cluster == 0) {                                                   /* beyond the old chain: allocate and zero */
            UINT32 c;
            r = alloc_cluster(fs, tail, &c);
            if (r == FAT_OK) r = zero_cluster(fs, c);
            if (r != FAT_OK) goto rollback;
            if (!first) first = c;
            if (!first_new) first_new = c;
            cluster = c;
        }
        UINT64 c_lo = (UINT64)idx * cb, c_hi = c_lo + cb;
        if (idx < stop_idx && c_hi > zero_from && c_lo < end) {
            UINT64 lo = zero_from > c_lo ? zero_from : c_lo, hi = end < c_hi ? end : c_hi;
            if (lo < offset) {                                                // zero fill for the gap in this cluster
                UINT64 gap_hi = offset < hi ? offset : hi;
                r = cluster_write(fs, cluster, (UINT32)(lo - c_lo), (UINT32)(gap_hi - c_lo), 0);
                if (r != FAT_OK) goto rollback;
                lo = gap_hi;
            }
            if (lo < hi) {
                r = cluster_write(fs, cluster, (UINT32)(lo - c_lo), (UINT32)(hi - c_lo), (const UINT8 *)data + data_done);
                if (r != FAT_OK) goto rollback;
                data_done += hi - lo;
            }
        }
        UINT32 next = 0;
        if (idx + 1 < need) { r = chain_next(fs, cluster, &next); if (r != FAT_OK) goto rollback; }
        tail = cluster;
        cluster = next;
    }
    if (new_size != old_size || first != f.info.first_cluster) {
        r = update_entry(fs, dir, &f, first, (UINT32)new_size);
        if (r != FAT_OK) goto rollback;
    }
    r = flush_fsinfo(fs);
    if (r != FAT_OK) return r;
    *written = length;
    return FAT_OK;
rollback:
    if (first_new) {                                                          /* give back the clusters we added; the old chain is untouched */
        UINT32 old_tail = 0, c = f.info.first_cluster, nx;
        while (c) { old_tail = c; if (chain_next(fs, c, &nx) != FAT_OK || !nx || nx == first_new) break; c = nx; }
        if (f.info.first_cluster && old_tail) fat_set(fs, old_tail, 0x0FFFFFFF);
        free_chain(fs, first_new);
    }
    flush_fsinfo(fs);
    return r;
}

int caldera_fat_mkdir(caldera_fat *fs, const char *path) {
    if (!fs || !fs->dev || !path) return FAT_E_ARG;
    if (fs->read_only) return FAT_E_READONLY;
    UINT32 dir;
    char leaf[CALDERA_FAT_NAME_MAX + 1];
    int r = resolve_parent(fs, path, &dir, leaf);
    if (r != FAT_OK) return r;
    if (!valid_long_name(leaf)) return FAT_E_NAME;
    found f;
    r = find_in(fs, dir, leaf, &f);
    if (r == FAT_OK) return FAT_E_EXISTS;
    if (r != FAT_E_NOTFOUND) return r;
    UINT32 c;
    r = alloc_cluster(fs, 0, &c);
    if (r != FAT_OK) return r;
    r = zero_cluster(fs, c);
    UINT8 sec[SECTOR];
    for (UINT32 i = 0; i < SECTOR; ++i) sec[i] = 0;
    if (r == FAT_OK) {
        for (int k = 0; k < 2; ++k) {                                 /* "." and ".." */
            UINT8 *e = sec + k * 32;
            for (int i = 0; i < 11; ++i) e[i] = ' ';
            e[0] = '.'; if (k) e[1] = '.';
            e[11] = ATTR_DIR;
            UINT32 target = k == 0 ? c : (dir == fs->root_cluster ? 0 : dir);   /* the root is cluster 0 in ".." */
            put16(e + 22, fs->time); put16(e + 24, fs->date); put16(e + 16, fs->date);
            put16(e + 20, target >> 16); put16(e + 26, target & 0xFFFF);
        }
        r = wr(fs, cluster_sector(fs, c), sec);
    }
    if (r == FAT_OK) r = add_entry(fs, dir, leaf, ATTR_DIR, c, 0);
    if (r != FAT_OK) free_chain(fs, c);
    int fr = flush_fsinfo(fs);
    return r != FAT_OK ? r : fr;
}

typedef struct { int live; } empty_ctx;
static int empty_visit(void *c, const found *f, diter *it) {
    (void)it;
    if (f->short_name[0] == '.') return 0;            /* "." and ".." do not count */
    ((empty_ctx *)c)->live = 1;
    return 1;                                         /* found a real entry: not empty, stop */
}

int caldera_fat_remove(caldera_fat *fs, const char *path) {
    if (!fs || !fs->dev || !path) return FAT_E_ARG;
    if (fs->read_only) return FAT_E_READONLY;
    UINT32 dir;
    char leaf[CALDERA_FAT_NAME_MAX + 1];
    int r = resolve_parent(fs, path, &dir, leaf);
    if (r != FAT_OK) return r;
    found f;
    r = find_in(fs, dir, leaf, &f);
    if (r != FAT_OK) return r;
    if (f.info.attr & ATTR_RO) return FAT_E_READONLY;
    if (f.info.attr & ATTR_DIR) {
        empty_ctx e = {0};
        r = scan_dir(fs, f.info.first_cluster, empty_visit, &e);
        if (r != FAT_OK) return r;
        if (e.live) return FAT_E_NOTEMPTY;
    }
    for (UINT32 k = 0; k < f.slot_count; ++k) {                       /* mark the long-name and short slots deleted */
        UINT8 e[32];
        r = slot_access(fs, dir, f.first_slot + k, e, 0);
        if (r != FAT_OK) return r;
        e[0] = 0xE5;
        r = slot_access(fs, dir, f.first_slot + k, e, 1);
        if (r != FAT_OK) return r;
    }
    if (f.info.first_cluster) r = free_chain(fs, f.info.first_cluster);
    int fr = flush_fsinfo(fs);
    return r != FAT_OK ? r : fr;
}


/* ---- time stamps ---- */
static INT64 days_from_civil(INT64 y, UINT32 m, UINT32 d) {
    y -= m <= 2;
    INT64 era = (y >= 0 ? y : y - 399) / 400;
    UINT32 yoe = (UINT32)(y - era * 400), doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (INT64)doe - 719468;
}
INT64 caldera_fat_dos_to_unix(UINT16 date, UINT16 time) {
    if (!date) return 0;
    UINT32 y = 1980u + (date >> 9), m = (date >> 5) & 15, d = date & 31;
    if (m < 1 || m > 12 || d < 1) return 0;
    return days_from_civil(y, m, d) * 86400 + (INT64)(time >> 11) * 3600 + (INT64)((time >> 5) & 63) * 60 + (INT64)(time & 31) * 2;
}
void caldera_fat_unix_to_dos(INT64 t, UINT16 *date, UINT16 *time) {
    if (t < 315532800) t = 315532800;                                   /* 1980-01-01 */
    if (t > 4354819198LL) t = 4354819198LL;                             /* 2107-12-31 23:59:58 */
    INT64 days = t / 86400, rem = t % 86400;
    INT64 z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    UINT32 doe = (UINT32)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    INT64 y = (INT64)yoe + era * 400;
    UINT32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    *date = (UINT16)(((y - 1980) << 9) | (m << 5) | d);
    *time = (UINT16)(((rem / 3600) << 11) | (((rem / 60) % 60) << 5) | ((rem % 60) / 2));
}
void caldera_fat_set_time(caldera_fat *fs, INT64 t) {
    if (!fs) return;
    if (t <= 0) { fs->date = (UINT16)(((2026 - 1980) << 9) | (11 << 5) | 29); fs->time = (UINT16)(12 << 11); return; }
    caldera_fat_unix_to_dos(t, &fs->date, &fs->time);
}

/* ---- rename ---- */
static int is_inside(caldera_fat *fs, UINT32 dir, UINT32 victim) {        /* is `dir` the directory `victim` or below it? (walks ".." to the root) */
    for (UINT32 depth = 0; depth < 4096; ++depth) {
        if (dir == victim) return 1;
        if (dir == fs->root_cluster) return 0;
        found up;
        int r = find_in(fs, dir, "..", &up);
        if (r != FAT_OK) return 1;                                         /* unreadable: refuse rather than risk a loop */
        dir = up.info.first_cluster ? up.info.first_cluster : fs->root_cluster;
    }
    return 1;
}
static int free_slots(caldera_fat *fs, UINT32 dir, const found *f) {
    for (UINT32 k = 0; k < f->slot_count; ++k) {
        UINT8 e[32];
        int r = slot_access(fs, dir, f->first_slot + k, e, 0);
        if (r != FAT_OK) return r;
        e[0] = 0xE5;
        r = slot_access(fs, dir, f->first_slot + k, e, 1);
        if (r != FAT_OK) return r;
    }
    return FAT_OK;
}
static int set_dotdot(caldera_fat *fs, UINT32 dir_cluster, UINT32 parent) {
    UINT8 sec[SECTOR];
    UINT64 sector = cluster_sector(fs, dir_cluster);
    int r = rd(fs, sector, sec);
    if (r != FAT_OK) return r;
    UINT32 target = parent == fs->root_cluster ? 0 : parent;
    put16(sec + 32 + 20, target >> 16); put16(sec + 32 + 26, target & 0xFFFF);
    return wr(fs, sector, sec);
}
int caldera_fat_rename(caldera_fat *fs, const char *from, const char *to) {
    if (!fs || !fs->dev || !from || !to) return FAT_E_ARG;
    if (fs->read_only) return FAT_E_READONLY;
    UINT32 odir, ndir;
    char oleaf[CALDERA_FAT_NAME_MAX + 1], nleaf[CALDERA_FAT_NAME_MAX + 1];
    int r = resolve_parent(fs, from, &odir, oleaf);
    if (r != FAT_OK) return r;
    r = resolve_parent(fs, to, &ndir, nleaf);
    if (r != FAT_OK) return r;
    if (!valid_long_name(nleaf)) return FAT_E_NAME;
    found src, dst;
    r = find_in(fs, odir, oleaf, &src);
    if (r != FAT_OK) return r;
    if (src.info.attr & ATTR_RO) return FAT_E_READONLY;
    if (src.short_name[0] == '.') return FAT_E_ARG;
    int is_dir = (src.info.attr & ATTR_DIR) != 0;
    if (is_dir && is_inside(fs, ndir, src.info.first_cluster)) return FAT_E_ARG;
    r = find_in(fs, ndir, nleaf, &dst);
    int same = 0;
    if (r == FAT_OK) {
        if (ndir == odir && dst.short_slot == src.short_slot) same = 1;     /* the same entry: only a change of letter case is allowed */
        else return FAT_E_EXISTS;
    } else if (r != FAT_E_NOTFOUND) return r;
    UINT8 old[32];
    r = slot_access(fs, odir, src.short_slot, old, 0);
    if (r != FAT_OK) return r;
    if (same) {                                                             /* free the old name first so its short alias can be reused */
        r = free_slots(fs, odir, &src);
        if (r != FAT_OK) return r;
    }
    r = add_entry(fs, ndir, nleaf, src.info.attr, src.info.first_cluster, src.info.size);
    if (r != FAT_OK) {
        if (same) add_entry(fs, odir, oleaf, src.info.attr, src.info.first_cluster, src.info.size);   /* best effort to restore */
        return r;
    }
    found moved;
    r = find_in(fs, ndir, nleaf, &moved);
    if (r != FAT_OK) return r;
    UINT8 e[32];
    r = slot_access(fs, ndir, moved.short_slot, e, 0);
    if (r != FAT_OK) return r;
    for (int i = 13; i < 20; ++i) e[i] = old[i];                            /* creation time and last-access date */
    for (int i = 22; i < 26; ++i) e[i] = old[i];                            /* last-write time and date */
    r = slot_access(fs, ndir, moved.short_slot, e, 1);
    if (r != FAT_OK) return r;
    if (is_dir && ndir != odir) { r = set_dotdot(fs, src.info.first_cluster, ndir); if (r != FAT_OK) return r; }
    if (!same) { r = free_slots(fs, odir, &src); if (r != FAT_OK) return r; }
    return flush_fsinfo(fs);
}

/* ---- consistency checker ---- */
typedef struct { caldera_fat *fs; UINT8 *bits; caldera_fat_report *rep; int bad; UINT32 depth; } check_ctx;
static int bit_test(const UINT8 *b, UINT32 i) { return (b[i >> 3] >> (i & 7)) & 1; }
static void bit_set(UINT8 *b, UINT32 i) { b[i >> 3] |= (UINT8)(1u << (i & 7)); }

static int check_dir(check_ctx *c, UINT32 dir_cluster, UINT32 depth);
typedef struct { check_ctx *c; UINT32 depth; int result; } cv_ctx;

/* Mark every cluster of a chain, returning its length, or a negative error if it loops, leaves the volume, or meets another file's cluster. */
static INT64 mark_chain(check_ctx *c, UINT32 first) {
    INT64 n = 0;
    UINT32 cluster = first;
    while (cluster) {
        if (!valid_cluster(c->fs, cluster)) return FAT_E_CORRUPT;
        UINT32 idx = cluster - 2;
        if (bit_test(c->bits, idx)) return FAT_E_CORRUPT;            /* cross-linked, or a loop */
        bit_set(c->bits, idx);
        ++n; ++c->rep->used_clusters;
        UINT32 next;
        int r = chain_next(c->fs, cluster, &next);
        if (r != FAT_OK) return r;
        cluster = next;
    }
    return n;
}

static int check_visit(void *ctx, const found *f, diter *it) {
    (void)it;
    cv_ctx *v = ctx;
    check_ctx *c = v->c;
    if (f->short_name[0] == '.') return 0;
    UINT32 cb = c->fs->sectors_per_cluster * SECTOR;
    if (f->info.attr & ATTR_DIR) {
        ++c->rep->directories;
        INT64 n = f->info.first_cluster ? mark_chain(c, f->info.first_cluster) : FAT_E_CORRUPT;
        if (n <= 0) { v->result = n < 0 ? (int)n : FAT_E_CORRUPT; return 1; }
        if (v->depth > 64) { v->result = FAT_E_CORRUPT; return 1; }
        int r = check_dir(c, f->info.first_cluster, v->depth + 1);
        if (r != FAT_OK) { v->result = r; return 1; }
        return 0;
    }
    ++c->rep->files;
    if (f->info.size == 0) {
        if (f->info.first_cluster != 0) { v->result = FAT_E_CORRUPT; return 1; }   /* an empty file owns no clusters */
        return 0;
    }
    INT64 n = f->info.first_cluster ? mark_chain(c, f->info.first_cluster) : FAT_E_CORRUPT;
    if (n <= 0) { v->result = n < 0 ? (int)n : FAT_E_CORRUPT; return 1; }
    UINT64 need = ((UINT64)f->info.size + cb - 1) / cb;
    if ((UINT64)n != need) { v->result = FAT_E_CORRUPT; return 1; }                 /* chain length must match the size */
    return 0;
}

static int check_dir(check_ctx *c, UINT32 dir_cluster, UINT32 depth) {
    cv_ctx v = { c, depth, FAT_OK };
    int r = scan_dir(c->fs, dir_cluster, check_visit, &v);
    return r != FAT_OK ? r : v.result;
}

int caldera_fat_check(caldera_fat *fs, UINT8 *scratch, UINT64 scratch_bytes, caldera_fat_report *report) {
    if (!fs || !fs->dev || !scratch || !report) return FAT_E_ARG;
    if (scratch_bytes < (fs->cluster_count + 7u) / 8u) return FAT_E_UNSUPPORTED;
    for (UINT64 i = 0; i < scratch_bytes; ++i) scratch[i] = 0;
    report->files = report->directories = report->used_clusters = report->free_clusters = 0;
    check_ctx c = { fs, scratch, report, 0, 0 };
    INT64 n = mark_chain(&c, fs->root_cluster);                        /* the root directory's own chain */
    if (n <= 0) return n < 0 ? (int)n : FAT_E_CORRUPT;
    int r = check_dir(&c, fs->root_cluster, 0);
    if (r != FAT_OK) return r;
    /* Every allocated cluster in the FAT must be reachable (no leaks), every reachable one allocated, and the copies equal. */
    UINT8 a[SECTOR], b[SECTOR];
    for (UINT32 cl = 2; cl < fs->cluster_count + 2; ++cl) {
        UINT32 v;
        r = fat_get(fs, cl, &v);
        if (r != FAT_OK) return r;
        int used = bit_test(scratch, cl - 2);
        if (v == 0) { if (used) return FAT_E_CORRUPT; ++report->free_clusters; }
        else if (v == BAD) { if (used) return FAT_E_CORRUPT; }
        else if (!used) return FAT_E_CORRUPT;                          /* allocated but nobody owns it: a leak */
    }
    UINT32 used_fat_sectors = (fs->cluster_count + 2 + 127) / 128;       /* sectors that hold entries for real clusters */
    for (UINT32 s = 0; fs->fat_count == 2 && s < used_fat_sectors; ++s) {
        if (rd(fs, fs->fat_start + s, a) != FAT_OK || rd(fs, fs->fat_start + fs->fat_sectors + s, b) != FAT_OK) return FAT_E_IO;
        for (UINT32 i = 0; i < SECTOR; ++i) if (a[i] != b[i]) return FAT_E_CORRUPT;
    }
    return FAT_OK;
}
