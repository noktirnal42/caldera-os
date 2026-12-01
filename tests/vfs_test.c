#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/vfs.h"

/* ---- an in-memory filesystem standing in for FAT ---- */
typedef struct { char path[CALDERA_PATH_MAX]; int used, is_dir; UINT8 *data; UINT32 size; } node;
static node fsn[32];
static node *find(const char *p) { for (int i = 0; i < 32; ++i) if (fsn[i].used && !strcmp(fsn[i].path, p)) return &fsn[i]; return 0; }
static const char *parent_of(const char *p, char *buf) { strcpy(buf, p); char *s = strrchr(buf, '/'); if (s == buf) buf[1] = 0; else *s = 0; return buf; }
static int fs_stat(void *c, const char *p, caldera_vfs_stat *st) { (void)c; if (!strcmp(p, "/")) { st->size = 0; st->is_dir = 1; return 0; } node *n = find(p); if (!n) return CALDERA_E_NOENT; st->size = n->size; st->is_dir = n->is_dir; return 0; }
static int fs_read(void *c, const char *p, UINT64 off, void *b, UINT32 len, UINT32 *done) { (void)c; node *n = find(p); if (!n) return CALDERA_E_NOENT; *done = 0; if (off >= n->size) return 0; UINT32 k = n->size - (UINT32)off < len ? n->size - (UINT32)off : len; memcpy(b, n->data + off, k); *done = k; return 0; }
static int fs_write(void *c, const char *p, UINT64 off, const void *d, UINT32 len, UINT32 *done) {
    (void)c; node *n = find(p); if (!n) return CALDERA_E_NOENT; if (n->is_dir) return CALDERA_E_ISDIR;
    if (off + len > 60000) return CALDERA_E_NOSPC;
    if (off > n->size) memset(n->data + n->size, 0, off - n->size);               /* a hole reads as zeros */
    memcpy(n->data + off, d, len); if (off + len > n->size) n->size = (UINT32)(off + len); *done = len; return 0;
}
static int fs_create(void *c, const char *p) { (void)c; node *n = find(p); if (n) { if (n->is_dir) return CALDERA_E_ISDIR; n->size = 0; return 0; }
    char pb[CALDERA_PATH_MAX]; parent_of(p, pb); if (strcmp(pb, "/") && !(find(pb) && find(pb)->is_dir)) return CALDERA_E_NOENT;
    for (int i = 0; i < 32; ++i) if (!fsn[i].used) { fsn[i].used = 1; fsn[i].is_dir = 0; fsn[i].size = 0; strcpy(fsn[i].path, p); if (!fsn[i].data) fsn[i].data = malloc(60000); return 0; }
    return CALDERA_E_NOSPC; }
static int fs_mkdir(void *c, const char *p) { (void)c; if (find(p)) return CALDERA_E_EXIST; int r = fs_create(c, p); if (r) return r; find(p)->is_dir = 1; return 0; }
static int fs_remove(void *c, const char *p) { (void)c; node *n = find(p); if (!n) return CALDERA_E_NOENT;
    if (n->is_dir) for (int i = 0; i < 32; ++i) if (fsn[i].used) { char pb[CALDERA_PATH_MAX]; if (!strcmp(parent_of(fsn[i].path, pb), p)) return CALDERA_E_INVAL; }
    n->used = 0; return 0; }
static int fs_readdir(void *c, const char *d, UINT32 idx, caldera_vfs_dirent *o) { (void)c; UINT32 k = 0;
    for (int i = 0; i < 32; ++i) if (fsn[i].used) { char pb[CALDERA_PATH_MAX]; if (!strcmp(parent_of(fsn[i].path, pb), d)) { if (k++ == idx) { strcpy(o->name, strrchr(fsn[i].path, '/') + 1); o->size = fsn[i].size; o->is_dir = fsn[i].is_dir; return 1; } } }
    return 0; }
static int fs_rename(void *c, const char *from, const char *to) { (void)c;
    node *n = find(from); if (!n) return CALDERA_E_NOENT; if (find(to)) return CALDERA_E_EXIST;
    char pb[CALDERA_PATH_MAX]; parent_of(to, pb); if (strcmp(pb, "/") && !(find(pb) && find(pb)->is_dir)) return CALDERA_E_NOENT;
    size_t fl = strlen(from);
    for (int i = 0; i < 32; ++i) if (fsn[i].used && !strncmp(fsn[i].path, from, fl) && (fsn[i].path[fl] == 0 || fsn[i].path[fl] == '/')) {   /* the object and everything below it */
        char np[CALDERA_PATH_MAX]; snprintf(np, sizeof np, "%s%s", to, fsn[i].path + fl); strcpy(fsn[i].path, np); }
    return 0; }

static char console[4096]; static UINT32 console_len;
static void con(void *c, const char *t, UINT32 n) { (void)c; memcpy(console + console_len, t, n); console_len += n; }
static const void *woken[64]; static int woken_n;
static void wk(void *c, const void *key) { (void)c; if (woken_n < 64) woken[woken_n++] = key; }

static caldera_vfs vfs;
static void fresh(void) {
    for (int i = 0; i < 32; ++i) { fsn[i].used = 0; fsn[i].size = 0; }
    caldera_vfs_ops ops = { 0, fs_stat, fs_read, fs_write, fs_create, fs_mkdir, fs_remove, fs_readdir, fs_rename };
    caldera_vfs_init(&vfs, &ops, con, wk, 0);
    console_len = 0; woken_n = 0;
}

static int rd(caldera_fdtable *t, int fd, void *b, UINT32 n) { const void *k = 0; return caldera_vfs_read(&vfs, t, fd, b, n, &k); }
static int wr(caldera_fdtable *t, int fd, const void *b, UINT32 n) { const void *k = 0; return caldera_vfs_write(&vfs, t, fd, b, n, &k); }

static void test_std_and_open(void) {
    fresh();
    caldera_fdtable t; assert(caldera_fdtable_std(&vfs, &t) == 0);
    assert(wr(&t, 1, "hello ", 6) == 6 && wr(&t, 2, "world", 5) == 5 && console_len == 11 && !memcmp(console, "hello world", 11));   /* stdout and stderr both reach the console */
    char b[8]; assert(rd(&t, 0, b, 8) == 0);                                          /* no input device: end of file */
    assert(wr(&t, 0, "x", 1) == 1);                                                   /* the console descriptors are read/write */
    assert(caldera_vfs_objects_in_use(&vfs) == 1);
    caldera_vfs_close(&vfs, &t, 1); assert(wr(&t, 1, "x", 1) == CALDERA_E_BADHANDLE && wr(&t, 2, "y", 1) == 1);           /* closing one descriptor leaves the others */
    caldera_fdtable_close_all(&vfs, &t); assert(caldera_vfs_objects_in_use(&vfs) == 0);

    /* open: creation, errors, flags */
    caldera_fdtable_init(&t);
    assert(caldera_vfs_open(&vfs, &t, "/nope", CALDERA_O_RDONLY) == CALDERA_E_NOENT);
    assert(caldera_vfs_open(&vfs, &t, "relative", CALDERA_O_RDONLY) == CALDERA_E_INVAL && caldera_vfs_open(&vfs, &t, 0, 0) == CALDERA_E_INVAL);
    char longp[300]; memset(longp, 'a', 299); longp[0] = '/'; longp[299] = 0;
    assert(caldera_vfs_open(&vfs, &t, longp, CALDERA_O_CREAT | CALDERA_O_WRONLY) == CALDERA_E_NAMETOOLONG);
    assert(caldera_vfs_open(&vfs, &t, "/f", 3) == CALDERA_E_INVAL);                   /* the access mode 3 does not exist */
    int fd = caldera_vfs_open(&vfs, &t, "/f", CALDERA_O_CREAT | CALDERA_O_RDWR);
    assert(fd == 0 && find("/f"));
    assert(caldera_vfs_open(&vfs, &t, "/f", CALDERA_O_CREAT | CALDERA_O_EXCL | CALDERA_O_RDWR) == CALDERA_E_EXIST);
    assert(caldera_vfs_open(&vfs, &t, "/f", CALDERA_O_RDONLY | CALDERA_O_DIRECTORY) == CALDERA_E_NOTDIR);
    assert(caldera_vfs_open(&vfs, &t, "/nodir/f", CALDERA_O_CREAT | CALDERA_O_RDWR) == CALDERA_E_NOENT);
    assert(caldera_vfs_mkdir(&vfs, "/d") == 0 && caldera_vfs_mkdir(&vfs, "/d") == CALDERA_E_EXIST && caldera_vfs_mkdir(&vfs, "rel") == CALDERA_E_INVAL && caldera_vfs_mkdir(&vfs, "/x/y") == CALDERA_E_NOENT);
    assert(caldera_vfs_open(&vfs, &t, "/d", CALDERA_O_WRONLY) == CALDERA_E_ISDIR && caldera_vfs_open(&vfs, &t, "/d", CALDERA_O_RDONLY | CALDERA_O_TRUNC) == CALDERA_E_ISDIR);
    assert(caldera_vfs_open(&vfs, &t, "/d/inner", CALDERA_O_CREAT | CALDERA_O_WRONLY) == 1);
    /* the per-process table limit and the system object pool */
    int n = 2; while (caldera_vfs_open(&vfs, &t, "/f", CALDERA_O_RDONLY) >= 0) ++n;
    assert(n == (int)CALDERA_MAX_FDS && caldera_vfs_open(&vfs, &t, "/f", CALDERA_O_RDONLY) == CALDERA_E_MFILE);
    caldera_fdtable_close_all(&vfs, &t);
    enum { MANY = CALDERA_VFS_OBJECTS / CALDERA_MAX_FDS + 2 };
    caldera_fdtable many[MANY]; int opened = 0;
    for (int i = 0; i < MANY; ++i) { caldera_fdtable_init(&many[i]); for (int k = 0; k < (int)CALDERA_MAX_FDS; ++k) { int r = caldera_vfs_open(&vfs, &many[i], "/f", CALDERA_O_RDONLY); if (r >= 0) ++opened; else { assert(r == CALDERA_E_MFILE); break; } } }
    assert(opened == (int)CALDERA_VFS_OBJECTS);                                       /* the pool is shared by every process */
    for (int i = 0; i < MANY; ++i) caldera_fdtable_close_all(&vfs, &many[i]);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
}

static void test_files(void) {
    fresh();
    caldera_fdtable t; caldera_fdtable_init(&t);
    int fd = caldera_vfs_open(&vfs, &t, "/data", CALDERA_O_CREAT | CALDERA_O_RDWR);
    assert(wr(&t, fd, "0123456789", 10) == 10 && caldera_vfs_lseek(&vfs, &t, fd, 0, CALDERA_SEEK_CUR) == 10);
    char b[32];
    assert(rd(&t, fd, b, 5) == 0);                                                     /* the offset is at the end */
    assert(caldera_vfs_lseek(&vfs, &t, fd, 2, CALDERA_SEEK_SET) == 2 && rd(&t, fd, b, 3) == 3 && !memcmp(b, "234", 3));
    assert(caldera_vfs_lseek(&vfs, &t, fd, -2, CALDERA_SEEK_CUR) == 3 && caldera_vfs_lseek(&vfs, &t, fd, -4, CALDERA_SEEK_END) == 6 && rd(&t, fd, b, 32) == 4 && !memcmp(b, "6789", 4));
    assert(caldera_vfs_lseek(&vfs, &t, fd, -1, CALDERA_SEEK_SET) == CALDERA_E_INVAL && caldera_vfs_lseek(&vfs, &t, fd, -11, CALDERA_SEEK_END) == CALDERA_E_INVAL);
    assert(caldera_vfs_lseek(&vfs, &t, fd, 0, 7) == CALDERA_E_INVAL && caldera_vfs_lseek(&vfs, &t, fd, 0x7FFFFFFFFFFFFFFFll, CALDERA_SEEK_CUR) == CALDERA_E_INVAL);
    assert(caldera_vfs_lseek(&vfs, &t, fd, 20, CALDERA_SEEK_SET) == 20 && wr(&t, fd, "Z", 1) == 1);     /* writing past the end leaves a hole of zeros */
    caldera_vfs_stat st; assert(caldera_vfs_fstat(&vfs, &t, fd, &st) == 0 && st.size == 21 && !st.is_dir);
    caldera_vfs_lseek(&vfs, &t, fd, 10, CALDERA_SEEK_SET); assert(rd(&t, fd, b, 10) == 10 && b[0] == 0 && b[9] == 0);
    assert(wr(&t, 9, "x", 1) == CALDERA_E_BADHANDLE && rd(&t, -1, b, 1) == CALDERA_E_BADHANDLE && caldera_vfs_close(&vfs, &t, 9) == CALDERA_E_BADHANDLE);
    assert(wr(&t, fd, 0, 5) == CALDERA_E_FAULT && rd(&t, fd, 0, 5) == CALDERA_E_FAULT && wr(&t, fd, 0, 0) == 0);
    /* access modes are enforced */
    int ro = caldera_vfs_open(&vfs, &t, "/data", CALDERA_O_RDONLY), wo = caldera_vfs_open(&vfs, &t, "/data", CALDERA_O_WRONLY);
    assert(wr(&t, ro, "x", 1) == CALDERA_E_PERM && rd(&t, wo, b, 1) == CALDERA_E_PERM && rd(&t, ro, b, 4) == 4 && !memcmp(b, "0123", 4));
    /* O_TRUNC empties; O_APPEND always writes at the end, wherever the offset is */
    int tr = caldera_vfs_open(&vfs, &t, "/data", CALDERA_O_WRONLY | CALDERA_O_TRUNC);
    assert(caldera_vfs_fstat(&vfs, &t, tr, &st) == 0 && st.size == 0);
    int ap = caldera_vfs_open(&vfs, &t, "/data", CALDERA_O_WRONLY | CALDERA_O_APPEND);
    assert(wr(&t, ap, "abc", 3) == 3 && caldera_vfs_lseek(&vfs, &t, ap, 0, CALDERA_SEEK_SET) == 0 && wr(&t, ap, "def", 3) == 3);
    assert(find("/data")->size == 6 && !memcmp(find("/data")->data, "abcdef", 6));
    int rdonly_trunc = caldera_vfs_open(&vfs, &t, "/data", CALDERA_O_RDONLY | CALDERA_O_TRUNC);   /* O_TRUNC does not apply to read-only opens */
    assert(rdonly_trunc >= 0 && find("/data")->size == 6);
    caldera_fdtable_close_all(&vfs, &t);

    /* an error from the filesystem passes through, and a failed write does not move the offset */
    caldera_fdtable_init(&t);
    fd = caldera_vfs_open(&vfs, &t, "/big", CALDERA_O_CREAT | CALDERA_O_RDWR);
    static char chunk[50000]; memset(chunk, 1, sizeof chunk);
    assert(wr(&t, fd, chunk, sizeof chunk) == (int)sizeof chunk);
    assert(wr(&t, fd, chunk, sizeof chunk) == CALDERA_E_NOSPC && caldera_vfs_lseek(&vfs, &t, fd, 0, CALDERA_SEEK_CUR) == (INT64)sizeof chunk);
    caldera_fdtable_close_all(&vfs, &t);
}

static void test_dirs(void) {
    fresh();
    caldera_fdtable t; caldera_fdtable_init(&t);
    assert(caldera_vfs_mkdir(&vfs, "/etc") == 0);
    for (int i = 0; i < 5; ++i) { char p[32]; snprintf(p, sizeof p, "/etc/f%d", i); caldera_vfs_close(&vfs, &t, caldera_vfs_open(&vfs, &t, p, CALDERA_O_CREAT | CALDERA_O_WRONLY)); }
    int d = caldera_vfs_open(&vfs, &t, "/etc", CALDERA_O_RDONLY | CALDERA_O_DIRECTORY);
    assert(d >= 0);
    caldera_vfs_dirent e; int seen = 0;
    while (caldera_vfs_readdir(&vfs, &t, d, &e) == 1) { assert(e.name[0] == 'f'); seen |= 1 << (e.name[1] - '0'); }
    assert(seen == 31 && caldera_vfs_readdir(&vfs, &t, d, &e) == 0);                   /* five entries, then the end, and it stays at the end */
    char b[4]; assert(rd(&t, d, b, 4) == CALDERA_E_ISDIR && wr(&t, d, "x", 1) == CALDERA_E_ISDIR && caldera_vfs_lseek(&vfs, &t, d, 0, 0) == CALDERA_E_ISDIR);
    int f = caldera_vfs_open(&vfs, &t, "/etc/f0", CALDERA_O_RDONLY);
    assert(caldera_vfs_readdir(&vfs, &t, f, &e) == CALDERA_E_NOTDIR && caldera_vfs_readdir(&vfs, &t, 15, &e) == CALDERA_E_BADHANDLE && caldera_vfs_readdir(&vfs, &t, d, 0) == CALDERA_E_FAULT);
    caldera_vfs_stat st; assert(caldera_vfs_fstat(&vfs, &t, d, &st) == 0 && st.is_dir);
    assert(caldera_vfs_stat_path(&vfs, "/etc", &st) == 0 && st.is_dir && caldera_vfs_stat_path(&vfs, "/", &st) == 0 && st.is_dir && caldera_vfs_stat_path(&vfs, "/zz", &st) == CALDERA_E_NOENT && caldera_vfs_stat_path(&vfs, "rel", &st) == CALDERA_E_INVAL);
    assert(caldera_vfs_unlink(&vfs, "/etc") == CALDERA_E_INVAL);                       /* not empty */
    assert(caldera_vfs_unlink(&vfs, "/") == CALDERA_E_INVAL && caldera_vfs_unlink(&vfs, "rel") == CALDERA_E_INVAL && caldera_vfs_unlink(&vfs, "/zz") == CALDERA_E_NOENT);
    for (int i = 0; i < 5; ++i) { char p[32]; snprintf(p, sizeof p, "/etc/f%d", i); assert(caldera_vfs_unlink(&vfs, p) == 0); }
    assert(caldera_vfs_unlink(&vfs, "/etc") == 0);
    caldera_fdtable_close_all(&vfs, &t);
}

static void test_pipes(void) {
    fresh();
    caldera_fdtable t; caldera_fdtable_init(&t);
    int fds[2];
    assert(caldera_vfs_make_pipe(&vfs, &t, fds) == 0 && fds[0] == 0 && fds[1] == 1);
    char b[8000]; const void *key = 0;
    assert(caldera_vfs_read(&vfs, &t, fds[0], b, 10, &key) == CALDERA_E_AGAIN && key != 0);   /* empty with a live writer: sleep on the key */
    const void *pipe_key = key; woken_n = 0;
    assert(wr(&t, fds[1], "hello", 5) == 5 && woken_n == 1 && woken[0] == pipe_key);          /* the waker is told */
    assert(rd(&t, fds[0], b, 3) == 3 && !memcmp(b, "hel", 3) && rd(&t, fds[0], b, 10) == 2 && !memcmp(b, "lo", 2));
    assert(wr(&t, fds[0], "x", 1) == CALDERA_E_PERM && rd(&t, fds[1], b, 1) == CALDERA_E_PERM);   /* each end does one thing */
    /* a full pipe blocks the writer until the reader makes room; data wraps around the ring intact */
    static char big[9000]; for (UINT32 i = 0; i < sizeof big; ++i) big[i] = (char)(i * 5);
    assert(wr(&t, fds[1], big, 4000) == 4000 && wr(&t, fds[1], big + 4000, 200) == 96);       /* only 96 bytes still fit */
    key = 0; assert(caldera_vfs_write(&vfs, &t, fds[1], big, 10, &key) == CALDERA_E_AGAIN && key == pipe_key);
    static char out[CALDERA_VFS_PIPE_BYTES + 100]; assert(rd(&t, fds[0], out, 3000) == 3000 && !memcmp(out, big, 3000));
    assert(wr(&t, fds[1], big + 4096, 3000) == 3000);                                          /* room again: this write wraps the buffer */
    assert(rd(&t, fds[0], out, 8000) == 1096 + 3000 && !memcmp(out, big + 3000, 1096) && !memcmp(out + 1096, big + 4096, 3000));
    /* end of file: only when every writer is gone, and only after the data is drained */
    wr(&t, fds[1], "tail", 4);
    caldera_vfs_close(&vfs, &t, fds[1]);
    assert(rd(&t, fds[0], b, 10) == 4 && rd(&t, fds[0], b, 10) == 0 && rd(&t, fds[0], b, 10) == 0);
    caldera_vfs_close(&vfs, &t, fds[0]);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
    /* a pipe whose reader is gone: writing is an error, not a hang */
    assert(caldera_vfs_make_pipe(&vfs, &t, fds) == 0);
    caldera_vfs_close(&vfs, &t, fds[0]);
    assert(wr(&t, fds[1], "x", 1) == CALDERA_E_PIPE);
    caldera_fdtable_close_all(&vfs, &t);

    /* shared ends: a pipe survives until the LAST holder of an end closes it */
    assert(caldera_vfs_make_pipe(&vfs, &t, fds) == 0);
    caldera_fdtable child; caldera_fdtable_inherit(&vfs, &child, &t, CALDERA_MAX_FDS);
    caldera_vfs_close(&vfs, &t, fds[1]);                                                       /* the parent closes its write end */
    key = 0; assert(caldera_vfs_read(&vfs, &t, fds[0], b, 1, &key) == CALDERA_E_AGAIN);        /* ...but the child still holds one: no EOF yet */
    assert(wr(&child, fds[1], "from child", 10) == 10 && rd(&t, fds[0], b, 20) == 10);
    woken_n = 0; caldera_vfs_close(&vfs, &child, fds[1]);
    assert(woken_n >= 1 && rd(&t, fds[0], b, 20) == 0);                                         /* now it is end of file, and blocked readers were woken */
    caldera_fdtable_close_all(&vfs, &child); caldera_fdtable_close_all(&vfs, &t);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
    /* the pipe table is finite and slots are recycled */
    for (int round = 0; round < 40; ++round) { assert(caldera_vfs_make_pipe(&vfs, &t, fds) == 0); caldera_fdtable_close_all(&vfs, &t); }
    caldera_fdtable tt[CALDERA_VFS_PIPES / 2 + 2]; int made = 0;
    for (int i = 0; i < (int)(CALDERA_VFS_PIPES / 2 + 2); ++i) { caldera_fdtable_init(&tt[i]); for (int k = 0; k < 4; ++k) { int pf[2]; int r = caldera_vfs_make_pipe(&vfs, &tt[i], pf); if (r == 0) ++made; else { assert(r == CALDERA_E_MFILE); break; } } }
    assert(made == (int)CALDERA_VFS_PIPES);
    for (int i = 0; i < (int)(CALDERA_VFS_PIPES / 2 + 2); ++i) caldera_fdtable_close_all(&vfs, &tt[i]);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
}

static void test_dup_and_inherit(void) {
    fresh();
    caldera_fdtable t; caldera_fdtable_init(&t);
    int fd = caldera_vfs_open(&vfs, &t, "/shared", CALDERA_O_CREAT | CALDERA_O_RDWR);
    assert(wr(&t, fd, "0123456789", 10) == 10);
    /* dup2 shares one offset: a read through one descriptor moves the other */
    assert(caldera_vfs_dup2(&vfs, &t, fd, 7) == 7 && caldera_vfs_lseek(&vfs, &t, fd, 2, CALDERA_SEEK_SET) == 2);
    char b[8]; assert(rd(&t, 7, b, 3) == 3 && !memcmp(b, "234", 3) && caldera_vfs_lseek(&vfs, &t, fd, 0, CALDERA_SEEK_CUR) == 5);
    assert(caldera_vfs_dup2(&vfs, &t, fd, fd) == fd && caldera_vfs_dup2(&vfs, &t, 9, 3) == CALDERA_E_BADHANDLE && caldera_vfs_dup2(&vfs, &t, fd, (int)CALDERA_MAX_FDS) == CALDERA_E_BADHANDLE && caldera_vfs_dup2(&vfs, &t, fd, -1) == CALDERA_E_BADHANDLE);
    caldera_vfs_close(&vfs, &t, fd); assert(rd(&t, 7, b, 2) == 2 && !memcmp(b, "56", 2));     /* the object lives while any descriptor does */
    assert(caldera_vfs_objects_in_use(&vfs) == 1);
    /* dup2 onto an open descriptor closes it first: here it releases the last write end, producing end-of-file */
    int p[2]; assert(caldera_vfs_make_pipe(&vfs, &t, p) == 0);
    int other = caldera_vfs_open(&vfs, &t, "/shared", CALDERA_O_RDONLY);
    caldera_vfs_dup2(&vfs, &t, other, p[1]);
    assert(rd(&t, p[0], b, 4) == 0);                                                           /* nobody holds the write end any more */
    /* the redirect trick a shell uses: point stdout at a file, run something, restore */
    fresh(); caldera_fdtable sh; caldera_fdtable_std(&vfs, &sh);
    int saved = caldera_vfs_dup2(&vfs, &sh, 1, 10);
    int out = caldera_vfs_open(&vfs, &sh, "/out.txt", CALDERA_O_CREAT | CALDERA_O_WRONLY | CALDERA_O_TRUNC);
    caldera_vfs_dup2(&vfs, &sh, out, 1); caldera_vfs_close(&vfs, &sh, out);
    caldera_fdtable child; caldera_fdtable_inherit(&vfs, &child, &sh, 3);                           /* what spawn does: only stdin, stdout and stderr */
    wr(&child, 1, "child output\n", 13);
    caldera_fdtable_close_all(&vfs, &child);
    caldera_vfs_dup2(&vfs, &sh, saved, 1); caldera_vfs_close(&vfs, &sh, saved);
    wr(&sh, 1, "back on the console\n", 20);
    assert(find("/out.txt") && find("/out.txt")->size == 13 && !memcmp(find("/out.txt")->data, "child output\n", 13));
    assert(console_len == 20 && !memcmp(console, "back on the console\n", 20));
    caldera_fdtable_close_all(&vfs, &sh);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
}

/* A random mix of operations over several tables: reference counts must stay consistent and nothing may leak. */
static UINT64 rng = 0xD1B54A32D192ED03ull;
static UINT64 rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static void invariants(caldera_fdtable *ts, int n) {
    UINT32 refs[CALDERA_VFS_OBJECTS] = {0};
    for (int i = 0; i < n; ++i) for (UINT32 k = 0; k < CALDERA_MAX_FDS; ++k) if (ts[i].obj[k] >= 0) { assert(ts[i].obj[k] < (int)CALDERA_VFS_OBJECTS); ++refs[ts[i].obj[k]]; }
    for (UINT32 o = 0; o < CALDERA_VFS_OBJECTS; ++o) { assert(vfs.objects[o].refs == refs[o]); assert((vfs.objects[o].kind == VFS_FREE) == (refs[o] == 0)); }
    for (UINT32 p = 0; p < CALDERA_VFS_PIPES; ++p) {                                          /* pipe end counts match the open pipe objects */
        UINT32 r = 0, w = 0;
        for (UINT32 o = 0; o < CALDERA_VFS_OBJECTS; ++o) if (vfs.objects[o].kind != VFS_FREE && vfs.objects[o].pipe == (int)p) { if (vfs.objects[o].kind == VFS_PIPE_READ) ++r; else if (vfs.objects[o].kind == VFS_PIPE_WRITE) ++w; }
        if (vfs.pipes[p].in_use) { assert(vfs.pipes[p].readers == r && vfs.pipes[p].writers == w); assert(vfs.pipes[p].count <= CALDERA_VFS_PIPE_BYTES); } else assert(r == 0 && w == 0);
    }
}
static void test_inherit_count(void) {
    /* Only the requested descriptors are shared. This is what lets `echo | wc` end: wc must not hold the write end of its own stdin. */
    fresh();
    caldera_fdtable parent, child; caldera_fdtable_std(&vfs, &parent);
    int p[2]; assert(caldera_vfs_make_pipe(&vfs, &parent, p) == 0 && p[0] == 3 && p[1] == 4);
    assert(caldera_fdtable_inherit(&vfs, &child, &parent, 3) == 0);
    assert(child.obj[0] >= 0 && child.obj[1] >= 0 && child.obj[2] >= 0 && child.obj[3] == -1 && child.obj[4] == -1);
    caldera_vfs_close(&vfs, &parent, p[1]);                                                  /* the parent drops the write end... */
    char b[4]; const void *k;
    assert(caldera_vfs_read(&vfs, &parent, p[0], b, 4, &k) == 0);                            /* ...and the reader sees end of file at once */
    caldera_fdtable all; assert(caldera_fdtable_inherit(&vfs, &all, &parent, 999) == 0 && all.obj[3] == parent.obj[3]);   /* counts are clamped */
    caldera_fdtable_close_all(&vfs, &all); caldera_fdtable_close_all(&vfs, &child); caldera_fdtable_close_all(&vfs, &parent);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
}

static void test_stress(void) {
    fresh();
    caldera_fdtable ts[4]; caldera_fdtable_std(&vfs, &ts[0]);
    for (int i = 1; i < 4; ++i) caldera_fdtable_init(&ts[i]);
    caldera_vfs_mkdir(&vfs, "/s");
    char buf[600]; const void *k;
    for (int iter = 0; iter < 200000; ++iter) {
        int a = (int)(rnd() % 4), fd = (int)(rnd() % 18) - 1, fd2 = (int)(rnd() % 17);
        switch (rnd() % 12) {
        case 0: { char p[32]; snprintf(p, sizeof p, "/s/f%d", (int)(rnd() % 6)); caldera_vfs_open(&vfs, &ts[a], p, (UINT32)(rnd() % 3) | (rnd() & 1 ? CALDERA_O_CREAT : 0) | (rnd() % 5 == 0 ? CALDERA_O_TRUNC : 0) | (rnd() % 5 == 0 ? CALDERA_O_APPEND : 0)); break; }
        case 1: caldera_vfs_close(&vfs, &ts[a], fd); break;
        case 2: { int p[2]; caldera_vfs_make_pipe(&vfs, &ts[a], p); break; }
        case 3: caldera_vfs_dup2(&vfs, &ts[a], fd, fd2); break;
        case 4: { int b = (int)(rnd() % 4); if (b != a) { caldera_fdtable_close_all(&vfs, &ts[b]); caldera_fdtable_inherit(&vfs, &ts[b], &ts[a], rnd() % 2 ? 3 : CALDERA_MAX_FDS); } break; }
        case 5: case 6: k = 0; caldera_vfs_read(&vfs, &ts[a], fd, buf, (UINT32)(rnd() % 600), &k); break;
        case 7: case 8: k = 0; caldera_vfs_write(&vfs, &ts[a], fd, buf, (UINT32)(rnd() % 600), &k); break;
        case 9: caldera_vfs_lseek(&vfs, &ts[a], fd, (INT64)(rnd() % 100) - 20, (int)(rnd() % 3)); break;
        case 10: { caldera_vfs_dirent e; caldera_vfs_readdir(&vfs, &ts[a], fd, &e); break; }
        case 11: { int b = (int)(rnd() % 4); if (rnd() % 3 == 0) caldera_fdtable_close_all(&vfs, &ts[b]); break; }
        }
        if (iter % 97 == 0) invariants(ts, 4);
        if (console_len > 3000) console_len = 0;
        if (woken_n > 60) woken_n = 0;
    }
    invariants(ts, 4);
    for (int i = 0; i < 4; ++i) caldera_fdtable_close_all(&vfs, &ts[i]);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
    for (UINT32 p = 0; p < CALDERA_VFS_PIPES; ++p) assert(!vfs.pipes[p].in_use);
}

static int con_ready_value, sock_events_given;
static int con_read_none(void *c, void *b, UINT32 n) { (void)c; (void)b; (void)n; return -1; }
static int con_ready(void *c) { (void)c; return con_ready_value; }
static int sock_ready(void *c, int id, UINT32 ev) { (void)c; sock_events_given = (int)ev; return id == 7 ? (int)(ev & CALDERA_POLLIN) : CALDERA_POLLHUP; }
static void test_poll(void) {
    fresh();
    caldera_fdtable t; caldera_fdtable_init(&t);
    assert(caldera_vfs_poll_ready(&vfs, &t, 0, CALDERA_POLLIN) == CALDERA_POLLNVAL && caldera_vfs_poll_ready(&vfs, &t, -1, CALDERA_POLLIN) == CALDERA_POLLNVAL && caldera_vfs_poll_ready(&vfs, &t, 99, CALDERA_POLLIN) == CALDERA_POLLNVAL);
    int fds[2]; assert(caldera_vfs_make_pipe(&vfs, &t, fds) == 0);
    const UINT32 IN = CALDERA_POLLIN, OUT = CALDERA_POLLOUT;
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[0], IN) == 0);                                   /* empty pipe: nothing to read */
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[1], OUT) == OUT && caldera_vfs_poll_ready(&vfs, &t, fds[1], IN) == 0);
    const void *k; assert(caldera_vfs_write(&vfs, &t, fds[1], "abc", 3, &k) == 3);
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[0], IN) == IN && caldera_vfs_poll_ready(&vfs, &t, fds[0], OUT) == IN * 0);
    UINT8 big[CALDERA_VFS_PIPE_BYTES]; memset(big, 1, sizeof big);
    caldera_vfs_read(&vfs, &t, fds[0], big, 3, &k);
    assert(caldera_vfs_write(&vfs, &t, fds[1], big, sizeof big, &k) == (int)sizeof big);
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[1], OUT) == 0);                                  /* full pipe: a write would block */
    assert(caldera_vfs_read(&vfs, &t, fds[0], big, 10, &k) == 10 && caldera_vfs_poll_ready(&vfs, &t, fds[1], OUT) == OUT);
    caldera_vfs_close(&vfs, &t, fds[1]);                                                         /* writer gone: data still readable, then end of stream */
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[0], IN) == (IN | CALDERA_POLLHUP));
    while (caldera_vfs_read(&vfs, &t, fds[0], big, sizeof big, &k) > 0) {}
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[0], IN) == (IN | CALDERA_POLLHUP));              /* end of stream is readable: read returns 0 */
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[0], 0) == CALDERA_POLLHUP);                      /* and reported even when not asked for */
    caldera_fdtable_close_all(&vfs, &t); caldera_fdtable_init(&t);
    assert(caldera_vfs_make_pipe(&vfs, &t, fds) == 0); caldera_vfs_close(&vfs, &t, fds[0]);      /* reader gone: writing would fail */
    assert(caldera_vfs_poll_ready(&vfs, &t, fds[1], OUT) == CALDERA_POLLERR);
    caldera_fdtable_close_all(&vfs, &t); caldera_fdtable_init(&t);
    assert(caldera_fdtable_std(&vfs, &t) == 0);                                                  /* the console */
    assert(caldera_vfs_poll_ready(&vfs, &t, 1, OUT) == OUT && caldera_vfs_poll_ready(&vfs, &t, 0, IN) == IN);   /* no input source here: read sees end of file */
    caldera_vfs_set_console_input(&vfs, con_read_none, &con_ready_value);                       /* an input source exists, so readiness comes from the hook */
    caldera_vfs_set_ready_hooks(&vfs, sock_ready, con_ready);
    con_ready_value = 0; assert(caldera_vfs_poll_ready(&vfs, &t, 0, IN) == 0 && caldera_vfs_poll_ready(&vfs, &t, 1, OUT) == OUT);
    con_ready_value = 1; assert(caldera_vfs_poll_ready(&vfs, &t, 0, IN) == IN);
    caldera_fdtable_close_all(&vfs, &t); caldera_fdtable_init(&t);
    int s7 = caldera_vfs_make_socket(&vfs, &t, 7), s3 = caldera_vfs_make_socket(&vfs, &t, 3);
    assert(s7 >= 0 && s3 >= 0);
    assert(caldera_vfs_poll_ready(&vfs, &t, s7, IN | OUT) == IN && sock_events_given == (int)(IN | OUT));   /* the socket service decides */
    assert(caldera_vfs_poll_ready(&vfs, &t, s3, IN) == CALDERA_POLLHUP);
    caldera_fdtable_close_all(&vfs, &t); caldera_fdtable_init(&t);
    int fd = caldera_vfs_open(&vfs, &t, "/", CALDERA_O_RDONLY); (void)fd;
    caldera_vfs_set_ready_hooks(&vfs, 0, 0);
}

static int sig_calls, sig_result = 1; static UINT32 sig_owner, sig_target;
static int sig_hook(void *c, UINT32 owner, UINT32 target) { (void)c; ++sig_calls; sig_owner = owner; sig_target = target; return sig_result; }
static void test_pty(void) {
    fresh();
    caldera_fdtable t; caldera_fdtable_init(&t);
    int fds[2]; const void *k = 0; char b[64];
    assert(caldera_vfs_openpty(&vfs, &t, fds) == 0 && fds[0] != fds[1]);
    int m = fds[0], sl = fds[1];
    assert(caldera_vfs_read(&vfs, &t, sl, b, 8, &k) == CALDERA_E_AGAIN && caldera_vfs_read(&vfs, &t, m, b, 8, &k) == CALDERA_E_AGAIN);
    /* master -> slave through the line discipline, with echo back to the master (a backspace removes the previous character) */
    assert(caldera_vfs_write(&vfs, &t, m, "ls\b-l\r", 7, &k) == 7);
    int n = caldera_vfs_read(&vfs, &t, sl, b, 32, &k); assert(n == 4 && !memcmp(b, "l-l\n", 4));
    n = caldera_vfs_read(&vfs, &t, m, b, 64, &k); assert(n > 0 && !memcmp(b, "ls\b \b-l\r\n", 11 < n ? 11 : n));       /* the echo, including the erase and CR LF */
    /* slave -> master, newline becomes CR LF */
    assert(caldera_vfs_write(&vfs, &t, sl, "hi\nthere", 8, &k) == 8);
    n = caldera_vfs_read(&vfs, &t, m, b, 64, &k); if (n != 9) fprintf(stderr, "n=%d\n", n); assert(n == 9 && !memcmp(b, "hi\r\nthere", 9));
    /* a full output buffer blocks the slave writer; reading the master frees room */
    static UINT8 big[CALDERA_VFS_PTY_OUT * 2]; memset(big, 'x', sizeof big);
    int w = caldera_vfs_write(&vfs, &t, sl, big, sizeof big, &k); assert(w == (int)CALDERA_VFS_PTY_OUT);
    assert(caldera_vfs_write(&vfs, &t, sl, "y", 1, &k) == CALDERA_E_AGAIN);
    assert(caldera_vfs_poll_ready(&vfs, &t, sl, CALDERA_POLLOUT) == 0 && caldera_vfs_poll_ready(&vfs, &t, m, CALDERA_POLLIN) == CALDERA_POLLIN);
    static UINT8 sink[CALDERA_VFS_PTY_OUT]; assert(caldera_vfs_read(&vfs, &t, m, sink, sizeof sink, &k) == (int)CALDERA_VFS_PTY_OUT);
    assert(caldera_vfs_poll_ready(&vfs, &t, sl, CALDERA_POLLOUT) == CALDERA_POLLOUT);
    /* Ctrl-D is end of file for the slave */
    caldera_vfs_write(&vfs, &t, m, "\x04", 1, &k); assert(caldera_vfs_read(&vfs, &t, sl, b, 8, &k) == 0);
    /* Ctrl-C: nothing without a foreground process; with one, the hook runs with owner and target; a busy target is retried */
    caldera_vfs_set_signal_hook(&vfs, sig_hook);
    caldera_vfs_write(&vfs, &t, m, "abc\x03", 4, &k); assert(sig_calls == 0);
    assert(caldera_vfs_read(&vfs, &t, sl, b, 8, &k) == CALDERA_E_AGAIN);                 /* the half-typed line was abandoned */
    assert(caldera_vfs_pty_setfg(&vfs, &t, sl, 5, 9) == 0 && caldera_vfs_pty_setfg(&vfs, &t, m, 5, 9) == CALDERA_E_INVAL && caldera_vfs_pty_setfg(&vfs, &t, 12, 5, 9) == CALDERA_E_BADHANDLE);
    caldera_vfs_write(&vfs, &t, m, "\x03", 1, &k); assert(sig_calls == 1 && sig_owner == 5 && sig_target == 9);
    sig_result = 0; caldera_vfs_write(&vfs, &t, m, "\x03", 1, &k); int c0 = sig_calls; assert(c0 >= 2);      /* target busy in the kernel: stays pending */
    caldera_vfs_poll_ready(&vfs, &t, m, CALDERA_POLLIN); assert(sig_calls > c0);                          /* poll retried it */
    c0 = sig_calls; caldera_vfs_read(&vfs, &t, m, sink, sizeof sink, &k); assert(sig_calls > c0);       /* and so did a read */
    sig_result = 1; c0 = sig_calls; caldera_vfs_poll_ready(&vfs, &t, m, CALDERA_POLLIN); assert(sig_calls == c0 + 1);   /* delivered */
    caldera_vfs_read(&vfs, &t, m, sink, sizeof sink, &k); caldera_vfs_poll_ready(&vfs, &t, m, CALDERA_POLLIN); assert(sig_calls == c0 + 1);   /* once only */
    assert(caldera_vfs_pty_setfg(&vfs, &t, sl, 5, 0) == 0); c0 = sig_calls; caldera_vfs_write(&vfs, &t, m, "\x03", 1, &k); assert(sig_calls == c0);
    caldera_vfs_set_signal_hook(&vfs, 0);
    /* hang-up: closing the slave ends the master's reads (after the data); closing the master ends the slave's */
    caldera_vfs_write(&vfs, &t, sl, "bye", 3, &k);
    assert(caldera_vfs_close(&vfs, &t, sl) == 0);
    assert(caldera_vfs_poll_ready(&vfs, &t, m, CALDERA_POLLIN) == (CALDERA_POLLIN | CALDERA_POLLHUP));
    n = caldera_vfs_read(&vfs, &t, m, sink, sizeof sink, &k); assert(n > 0); assert(caldera_vfs_read(&vfs, &t, m, sink, 8, &k) == 0);
    assert(caldera_vfs_write(&vfs, &t, m, "x", 1, &k) == CALDERA_E_PIPE);
    caldera_vfs_close(&vfs, &t, m);
    /* the other direction, and the pool is released */
    for (int round = 0; round < 3 * (int)CALDERA_VFS_PTYS; ++round) { assert(caldera_vfs_openpty(&vfs, &t, fds) == 0); caldera_vfs_close(&vfs, &t, fds[0]);
        assert(caldera_vfs_read(&vfs, &t, fds[1], b, 8, &k) == 0 && caldera_vfs_write(&vfs, &t, fds[1], "x", 1, &k) == CALDERA_E_PIPE); caldera_vfs_close(&vfs, &t, fds[1]); }
    int all[CALDERA_VFS_PTYS][2];
    for (UINT32 i = 0; i < CALDERA_VFS_PTYS; ++i) { int r = caldera_vfs_openpty(&vfs, &t, all[i]); if (r) fprintf(stderr, "openpty %u -> %d\n", i, r); assert(r == 0); }
    int extra[2]; assert(caldera_vfs_openpty(&vfs, &t, extra) == CALDERA_E_NOSPC);                       /* the pool is finite and says so */
    caldera_fdtable_close_all(&vfs, &t);
    assert(caldera_vfs_objects_in_use(&vfs) == 0);
}

static void test_rename(void) {
    fresh();
    caldera_fdtable t; caldera_fdtable_init(&t);
    char b[16];
    int f = caldera_vfs_open(&vfs, &t, "/a.txt", CALDERA_O_RDWR | CALDERA_O_CREAT); assert(f >= 0 && wr(&t, f, "hello", 5) == 5);
    assert(caldera_vfs_mkdir(&vfs, "/d") == 0 && caldera_vfs_mkdir(&vfs, "/d/sub") == 0);
    /* plain rename: the old name is gone, an open descriptor follows the file and still writes and reads it */
    { int pp[2]; caldera_fdtable t3; caldera_fdtable_init(&t3); assert(caldera_vfs_make_pipe(&vfs, &t3, pp) == 0); caldera_vfs_stat ps; memset(&ps, 0xAA, sizeof ps); assert(caldera_vfs_fstat(&vfs, &t3, pp[0], &ps) == 0 && ps.mtime == 0 && ps.ctime == 0); caldera_fdtable_close_all(&vfs, &t3); }
    assert(caldera_vfs_rename(&vfs, "/a.txt", "/b.txt", 0) == 0);
    caldera_vfs_stat st; assert(caldera_vfs_stat_path(&vfs, "/a.txt", &st) == CALDERA_E_NOENT && caldera_vfs_stat_path(&vfs, "/b.txt", &st) == 0 && st.size == 5);
    assert(wr(&t, f, "!", 1) == 1 && caldera_vfs_lseek(&vfs, &t, f, 0, CALDERA_SEEK_SET) == 0 && rd(&t, f, b, 16) == 6 && !memcmp(b, "hello!", 6));
    /* refusals: exists (also with the replace flag when a directory is involved), missing source, root, bad flags, bad paths */
    int g = caldera_vfs_open(&vfs, &t, "/c.txt", CALDERA_O_RDWR | CALDERA_O_CREAT); assert(g >= 0 && wr(&t, g, "ccc", 3) == 3);
    assert(caldera_vfs_rename(&vfs, "/b.txt", "/c.txt", 0) == CALDERA_E_EXIST);
    assert(caldera_vfs_rename(&vfs, "/b.txt", "/d", CALDERA_RENAME_REPLACE) == CALDERA_E_EXIST);               /* a file does not replace a directory */
    assert(caldera_vfs_rename(&vfs, "/d", "/b.txt", CALDERA_RENAME_REPLACE) == CALDERA_E_EXIST);               /* nor a directory a file */
    assert(caldera_vfs_rename(&vfs, "/nope", "/x", 0) == CALDERA_E_NOENT);
    assert(caldera_vfs_rename(&vfs, "/", "/x", 0) == CALDERA_E_INVAL && caldera_vfs_rename(&vfs, "/b.txt", "/", 0) == CALDERA_E_INVAL);
    assert(caldera_vfs_rename(&vfs, "/b.txt", "/x", 2) == CALDERA_E_INVAL && caldera_vfs_rename(&vfs, "b.txt", "/x", 0) == CALDERA_E_INVAL && caldera_vfs_rename(&vfs, "/b.txt", 0, 0) == CALDERA_E_INVAL);
    assert(caldera_vfs_rename(&vfs, "/b.txt", "/missingdir/x", 0) == CALDERA_E_NOENT);
    assert(caldera_vfs_rename(&vfs, "/b.txt", "/b.txt", 0) == 0);                                              /* the same path is a no-op */
    assert(caldera_vfs_rename(&vfs, "/d", "/d/sub/inner", 0) == CALDERA_E_INVAL && caldera_vfs_rename(&vfs, "/d", "/d/inner", 0) == CALDERA_E_INVAL);   /* not below itself */
    assert(caldera_vfs_rename(&vfs, "/d", "/dd", 0) == 0 && caldera_vfs_rename(&vfs, "/dd", "/d", 0) == 0);        /* but "/d" and "/dd" are different names */
    /* replace: the old target is removed, descriptors on the replaced file keep their (now unnamed) object, the source follows its new name */
    assert(caldera_vfs_rename(&vfs, "/b.txt", "/c.txt", CALDERA_RENAME_REPLACE) == 0);
    assert(caldera_vfs_stat_path(&vfs, "/b.txt", &st) == CALDERA_E_NOENT && caldera_vfs_stat_path(&vfs, "/c.txt", &st) == 0 && st.size == 6);
    assert(wr(&t, f, "?", 1) == 1);                                                                           /* f now names /c.txt */
    assert(caldera_vfs_lseek(&vfs, &t, f, 0, CALDERA_SEEK_SET) == 0 && rd(&t, f, b, 16) == 7 && !memcmp(b, "hello!?", 7));
    /* a directory: open descriptors on files below it follow, listing still works through the moved directory */
    int h = caldera_vfs_open(&vfs, &t, "/d/sub/deep.txt", CALDERA_O_RDWR | CALDERA_O_CREAT); assert(h >= 0 && wr(&t, h, "deep", 4) == 4);
    int dd = caldera_vfs_open(&vfs, &t, "/d", CALDERA_O_RDONLY | CALDERA_O_DIRECTORY); assert(dd >= 0);
    assert(caldera_vfs_mkdir(&vfs, "/e") == 0 && caldera_vfs_rename(&vfs, "/d", "/e/moved", 0) == 0);
    assert(caldera_vfs_stat_path(&vfs, "/d", &st) == CALDERA_E_NOENT && caldera_vfs_stat_path(&vfs, "/e/moved/sub/deep.txt", &st) == 0 && st.size == 4);
    assert(wr(&t, h, "er", 2) == 2 && caldera_vfs_lseek(&vfs, &t, h, 0, CALDERA_SEEK_SET) == 0 && rd(&t, h, b, 16) == 6 && !memcmp(b, "deeper", 6));
    caldera_vfs_dirent de; assert(caldera_vfs_readdir(&vfs, &t, dd, &de) == 1 && !strcmp(de.name, "sub"));
    /* a name that no longer fits a path cannot be followed: later use of the descriptor fails instead of touching another file */
    { char longp[CALDERA_PATH_MAX]; memset(longp, 'q', sizeof longp); longp[0] = '/'; longp[1] = 'e'; longp[2] = '/';
      int s2 = caldera_vfs_open(&vfs, &t, "/e/moved/sub/deep.txt", CALDERA_O_RDWR); assert(s2 >= 0);
      char target[CALDERA_PATH_MAX]; strcpy(target, "/z"); memset(target + 2, 'z', CALDERA_PATH_MAX - 4); target[CALDERA_PATH_MAX - 2] = 0;      /* 126 chars: fits as a name for /e/moved */
      assert(caldera_vfs_rename(&vfs, "/e/moved", target, 0) == 0);                                       /* the directory moves; "/zzz.../sub/deep.txt" is too long for an object path */
      assert(rd(&t, s2, b, 4) < 0);
      assert(rd(&t, h, b, 4) < 0); (void)longp;
      /* the stale name must not capture a different file that is created there later */
      assert(caldera_vfs_mkdir(&vfs, "/e/moved") == 0 && caldera_vfs_mkdir(&vfs, "/e/moved/sub") == 0);
      int imp = caldera_vfs_open(&vfs, &t, "/e/moved/sub/deep.txt", CALDERA_O_RDWR | CALDERA_O_CREAT); assert(imp >= 0 && wr(&t, imp, "other", 5) == 5);
      assert(rd(&t, s2, b, 4) < 0 && rd(&t, h, b, 4) < 0); }
    /* the longest path that still fits: 127 characters are followed, 128 are not */
    for (int len = 126; len <= 128; ++len) {
        fresh(); caldera_fdtable_init(&t);
        assert(caldera_vfs_mkdir(&vfs, "/e") == 0 && caldera_vfs_mkdir(&vfs, "/e/m") == 0);
        int x = caldera_vfs_open(&vfs, &t, "/e/m/f.txt", CALDERA_O_RDWR | CALDERA_O_CREAT); assert(x >= 0 && wr(&t, x, "data", 4) == 4);
        char target[CALDERA_PATH_MAX + 4]; memset(target, 'z', sizeof target); target[0] = '/';
        int tl = len - 6;                                             /* "/m/f.txt" is 6 characters longer than "/m" */
        target[tl] = 0;
        int rr = caldera_vfs_rename(&vfs, "/e/m", target, 0);
        if (rr != 0) continue;                                        /* the filesystem refused the long name: nothing to check */
        int fits = (int)strlen(target) + 6 + 1 <= (int)CALDERA_PATH_MAX;
        assert(caldera_vfs_lseek(&vfs, &t, x, 0, CALDERA_SEEK_SET) == 0 || !fits);
        assert((rd(&t, x, b, 4) == 4) == fits);
    }
    /* a filesystem without rename */
    { fresh(); caldera_vfs_ops ops = { 0, fs_stat, fs_read, fs_write, fs_create, fs_mkdir, fs_remove, fs_readdir, 0 }; caldera_vfs_init(&vfs, &ops, con, wk, 0);
      caldera_fdtable t2; caldera_fdtable_init(&t2); int x = caldera_vfs_open(&vfs, &t2, "/x", CALDERA_O_RDWR | CALDERA_O_CREAT); assert(x >= 0);
      assert(caldera_vfs_rename(&vfs, "/x", "/y", 0) == CALDERA_E_NOSYS); }
}

int main(void) {
    test_std_and_open();
    test_files();
    test_dirs();
    test_rename();
    test_pipes();
    test_poll();
    test_pty();
    test_dup_and_inherit();
    test_inherit_count();
    test_stress();
    puts("VFS tests passed");
    return 0;
}
