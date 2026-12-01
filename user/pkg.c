#include "libc.h"
#include "crypto/sha256.h"
#include "update_trust.h"
#include "crypto/ed25519.h"
#include "pkg.h"
/* pkg: the Caldera package manager (user space; pure parsing is kernel/pkg.c, see its header for the .cap format).
 *   pkg install FILE.CAP   verify the signature against /ETC/PKG.KEY, check every file's SHA-256 while staging it, then swap it in under /APPS/NAME
 *   pkg list               installed packages (name, version, files)
 *   pkg info NAME          the installed manifest
 *   pkg verify NAME        re-check the record's signature and every installed file against it (finds modified or missing files)
 *   pkg remove NAME        delete the package's files and its record
 *   pkg run NAME [ARGS]    verify the package (signature and every file), then start /APPS/NAME/NAME.ELF with exactly the capabilities its signed manifest declares (and no more than pkg itself has)
 * The record /ETC/PKG/NAME.REC is the exact signed header + manifest + signature that was installed. Honest limits: the swap is a rename of directories, not a
 * transaction (a power cut between the two renames leaves /APPS/NAME.OLD beside /APPS/NAME.NEW; the next install or remove cleans both up); declared capabilities are
 * recorded and shown, but programs are not yet launched with only those capabilities; an installed package cannot be told to run itself (no launcher yet). */
#define KEYFILE "/ETC/PKG.KEY"
#define RECDIR "/ETC/PKG"
static char *strcpy(char *d, const char *s) { size_t i = 0; while ((d[i] = s[i])) ++i; return d; }
static char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
static pkg_manifest M;
static caldera_trust T;
static uint8_t head[8 + PKG_MAX_MANIFEST + 64];          /* the archive prefix: "CAPP", length, manifest, signature */
static uint32_t mlen;

static int64_t read_n(int fd, void *p, size_t n) { char *c = p; size_t have = 0; while (have < n) { int64_t r = sys_read(fd, c + have, n - have); if (r < 0) return r; if (r == 0) break; have += (size_t)r; } return (int64_t)have; }
static int64_t read_file(const char *path, void *buf, size_t cap) { int64_t fd = sys_open(path, CALDERA_O_RDONLY); if (fd < 0) return fd; int64_t n = read_n((int)fd, buf, cap); sys_close((int)fd); return n; }
static int exists(const char *path) { caldera_user_stat st; return sys_stat(path, &st) == 0; }
static int join(char *out, size_t cap, const char *a, const char *b) { size_t la = strlen(a), lb = strlen(b); if (la + lb + 1 > cap) return -1; memcpy(out, a, la); memcpy(out + la, b, lb + 1); return 0; }

/* Remove a directory tree: files first, then the directories. Depth is bounded (a package has at most 3 path levels plus its own folder). */
static void rmtree(const char *path, int depth) {
    caldera_user_stat st; if (sys_stat(path, &st) < 0) return;
    if (!st.is_dir) { sys_unlink(path); return; }
    if (depth > 5) return;
    char names[40][16]; unsigned n = 0, isdir[40];
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd >= 0) { caldera_user_dirent e; while (n < 40 && sys_readdir(fd, &e) == 1) { if (!strcmp(e.name, ".") || !strcmp(e.name, "..") || strlen(e.name) >= 16) continue; strcpy(names[n], e.name); isdir[n] = e.is_dir; ++n; } sys_close((int)fd); }
    for (unsigned i = 0; i < n; ++i) { char sub[CALDERA_PATH_MAX]; size_t l = strlen(path); if (l + 1 + strlen(names[i]) + 1 > sizeof sub) continue; memcpy(sub, path, l); sub[l] = '/'; strcpy(sub + l + 1, names[i]); if (isdir[i]) rmtree(sub, depth + 1); else sys_unlink(sub); }
    sys_unlink(path);
}
static void app_dir(char *out, const char *name, const char *suffix) { strcpy(out, "/APPS/"); strcat(out, name); strcat(out, suffix); }
static void rec_path(char *out, const char *name) { strcpy(out, RECDIR "/"); strcat(out, name); strcat(out, ".REC"); }
static void mkdirs_for(const char *base, const char *rel) {           /* create every directory between base and the file rel */
    char p[CALDERA_PATH_MAX]; size_t bl = strlen(base); memcpy(p, base, bl); p[bl] = '/'; size_t n = bl + 1;
    for (const char *c = rel; *c; ++c) { if (*c == '/') { p[n] = 0; sys_mkdir(p); } p[n++] = *c; }
}

static int load_keys(void) {
    static char key[1400]; int64_t n = read_file(KEYFILE, key, sizeof key - 1);
    if (n < 0) { eprintf("pkg: no %s: this system trusts no package signers, so nothing can be installed\n", KEYFILE); return -1; }
    int r = caldera_trust_parse(key, (size_t)n, &T);
    if (r != TRUST_OK) { eprintf("pkg: %s is unusable: %s\n", KEYFILE, caldera_trust_error(r)); return -1; }
    return 0;
}
/* Read and check the first bytes of an archive (or a record): header, manifest syntax, signature by a trusted key. */
static int load_and_verify_head(int fd, const char *what) {              /* reads and verifies the header, manifest and signature from fd */
    if (read_n(fd, head, 8) != 8 || pkg_archive_header(head, 8, &mlen) != PKG_OK) { eprintf("pkg: %s is not a Caldera package (bad header)\n", what); return -1; }
    if (read_n(fd, head + 8, mlen + 64) != (int64_t)mlen + 64) { eprintf("pkg: %s is truncated\n", what); return -1; }
    int r = pkg_parse((const char *)head + 8, mlen, &M);
    if (r != PKG_OK) { static const char *why[] = { "", "syntax error", "bad package name", "bad version", "bad file path", "bad size", "too many files", "duplicate file", "bad capability list", "no files", "bad archive" }; eprintf("pkg: %s: invalid manifest (%s)\n", what, why[-r]); return -1; }
    if (!caldera_trust_verify(&T, head + 8, mlen, head + 8 + mlen, 0)) { eprintf("pkg: %s: the signature does not verify against any key in %s: refusing it\n", what, KEYFILE); return -1; }
    return 0;
}
static const char *cap_text(uint32_t caps, char *out) { static const struct { const char *n; uint32_t b; } c[] = { { "debug", 1 }, { "spawn", 2 }, { "net", 4 }, { "time", 16 }, { "gui", 32 }, { "screen", 128 } }; out[0] = 0; for (unsigned i = 0; i < 6; ++i) if (caps & c[i].b) { if (out[0]) strcat(out, ","); strcat(out, c[i].n); } if (!out[0]) strcpy(out, "none"); return out; }

static int installed_version(const char *name, uint32_t *version) {      /* 0 and the version if a record exists and still verifies; -1 otherwise */
    static uint8_t save_head[sizeof head]; static pkg_manifest save_m; uint32_t save_len = mlen;   /* the package being installed lives in the globals: put them back */
    char rp[CALDERA_PATH_MAX]; rec_path(rp, name); int64_t fd = sys_open(rp, CALDERA_O_RDONLY); if (fd < 0) return -1;
    memcpy(save_head, head, sizeof head); save_m = M; int r = -1;
    if (load_and_verify_head((int)fd, "the installed record") == 0) { *version = M.version; r = 0; }
    sys_close((int)fd); memcpy(head, save_head, sizeof head); M = save_m; mlen = save_len; return r;
}

static int do_install(const char *file) {
    if (load_keys()) return 1;
    int64_t fd = sys_open(file, CALDERA_O_RDONLY); if (fd < 0) { eprintf("pkg: %s: cannot open\n", file); return 1; }
    if (load_and_verify_head((int)fd, file)) { sys_close((int)fd); return 1; }
    uint32_t have;
    if (installed_version(M.name, &have) == 0) {
        if (M.version == have) { eprintf("pkg: %s version %u is already installed\n", M.name, (unsigned)have); sys_close((int)fd); return 1; }
        if (M.version < have) { eprintf("pkg: refusing to downgrade %s from version %u to %u\n", M.name, (unsigned)have, (unsigned)M.version); sys_close((int)fd); return 1; }
    }
    char app[CALDERA_PATH_MAX], stage[CALDERA_PATH_MAX], old[CALDERA_PATH_MAX], rp[CALDERA_PATH_MAX], tmp[CALDERA_PATH_MAX];
    app_dir(app, M.name, ""); app_dir(stage, M.name, ".NEW"); app_dir(old, M.name, ".OLD"); rec_path(rp, M.name);
    sys_mkdir("/APPS"); sys_mkdir(RECDIR);
    rmtree(stage, 0); rmtree(old, 0);                                    /* leftovers of an interrupted install */
    if (sys_mkdir(stage) < 0) { eprintf("pkg: cannot create %s\n", stage); sys_close((int)fd); return 1; }
    static char buf[2048]; int bad = 0;
    for (unsigned i = 0; i < M.nfiles && !bad; ++i) {
        const pkg_file *f = &M.f[i]; char dst[CALDERA_PATH_MAX]; if (join(dst, sizeof dst, stage, "/") || strlen(dst) + strlen(f->path) + 1 > sizeof dst) { bad = 1; break; }
        mkdirs_for(stage, f->path); strcat(dst, f->path);
        int64_t out = sys_open(dst, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (out < 0) { eprintf("pkg: cannot create %s\n", dst); bad = 1; break; }
        caldera_sha256_ctx c; caldera_sha256_init(&c); uint32_t left = f->size;
        while (left) { size_t want = left < sizeof buf ? left : sizeof buf; int64_t r = read_n((int)fd, buf, want); if (r != (int64_t)want) { eprintf("pkg: the package ends inside %s\n", f->path); bad = 1; break; } caldera_sha256_update(&c, buf, want); if (write_all((int)out, buf, want)) { eprintf("pkg: cannot write %s (disk full?)\n", dst); bad = 1; break; } left -= (uint32_t)want; }
        sys_close((int)out);
        if (!bad) { uint8_t d[32]; caldera_sha256_final(&c, d); if (!caldera_digest_equal(d, f->sha, 32)) { eprintf("pkg: %s does not match the signed manifest (SHA-256): refusing the package, nothing was installed\n", f->path); bad = 1; } }
    }
    if (!bad) { char extra; if (read_n((int)fd, &extra, 1) != 0) { eprintf("pkg: the package has data after its last file: refusing it\n"); bad = 1; } }
    sys_close((int)fd);
    if (bad) { rmtree(stage, 0); return 1; }
    if (exists(app) && sys_rename(app, old, 0) < 0) { eprintf("pkg: cannot move the old %s aside\n", M.name); rmtree(stage, 0); return 1; }
    if (sys_rename(stage, app, 0) < 0) { eprintf("pkg: cannot put the new %s in place\n", M.name); if (exists(old)) sys_rename(old, app, 0); rmtree(stage, 0); return 1; }
    strcpy(tmp, RECDIR "/NEW.TMP"); int64_t rf = sys_open(tmp, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
    if (rf < 0 || write_all((int)rf, head, 8 + mlen + 64) || (sys_close((int)rf), sys_rename(tmp, rp, CALDERA_RENAME_REPLACE) < 0)) { eprintf("pkg: installed, but the record %s could not be written\n", rp); return 1; }
    rmtree(old, 0);
    char caps[40]; printf("pkg: installed %s version %u (%u files, %u bytes, wants: %s)\n", M.name, (unsigned)M.version, M.nfiles, (unsigned)M.total, cap_text(M.caps, caps));
    return 0;
}
static int open_record(const char *name) {
    if (!pkg_valid_name(name)) { eprintf("pkg: %s is not a package name\n", name); return -1; }
    char rp[CALDERA_PATH_MAX]; rec_path(rp, name); int64_t fd = sys_open(rp, CALDERA_O_RDONLY);
    if (fd < 0) { eprintf("pkg: %s is not installed\n", name); return -1; }
    return (int)fd;
}
static int do_verify(const char *name) {
    if (load_keys()) return 1;
    int fd = open_record(name); if (fd < 0) return 1;
    int r = load_and_verify_head(fd, "the installed record"); sys_close(fd); if (r) return 1;
    unsigned bad = 0; static char buf[2048];
    for (unsigned i = 0; i < M.nfiles; ++i) {
        char p[CALDERA_PATH_MAX]; app_dir(p, M.name, "/"); if (strlen(p) + strlen(M.f[i].path) + 1 > sizeof p) { ++bad; continue; } strcat(p, M.f[i].path);
        int64_t f = sys_open(p, CALDERA_O_RDONLY); if (f < 0) { printf("pkg: MISSING %s\n", M.f[i].path); ++bad; continue; }
        caldera_sha256_ctx c; caldera_sha256_init(&c); uint64_t total = 0; int64_t n;
        while ((n = sys_read((int)f, buf, sizeof buf)) > 0) { caldera_sha256_update(&c, buf, (size_t)n); total += (uint64_t)n; }
        sys_close((int)f); uint8_t d[32]; caldera_sha256_final(&c, d);
        if (total != M.f[i].size || !caldera_digest_equal(d, M.f[i].sha, 32)) { printf("pkg: MODIFIED %s\n", M.f[i].path); ++bad; }
    }
    if (bad) { printf("pkg: %s FAILED verification: %u of %u files differ from the signed manifest\n", M.name, bad, M.nfiles); return 1; }
    printf("pkg: %s version %u verified: %u files match the signed manifest\n", M.name, (unsigned)M.version, M.nfiles); return 0;
}
static int do_remove(const char *name) {
    if (load_keys()) return 1;
    int fd = open_record(name); if (fd < 0) return 1;
    int r = load_and_verify_head(fd, "the installed record"); sys_close(fd); if (r) return 1;
    char app[CALDERA_PATH_MAX], rp[CALDERA_PATH_MAX]; app_dir(app, M.name, ""); rec_path(rp, M.name);
    rmtree(app, 0);
    { char x[CALDERA_PATH_MAX]; app_dir(x, M.name, ".NEW"); rmtree(x, 0); app_dir(x, M.name, ".OLD"); rmtree(x, 0); }
    sys_unlink(rp);
    printf("pkg: removed %s\n", M.name); return 0;
}
static int do_run(const char *name, char **args) {
    if (do_verify(name) != 0) { eprintf("pkg: not starting %s: it does not verify\n", name); return 1; }          /* M holds the verified manifest now */
    char path[CALDERA_PATH_MAX]; app_dir(path, M.name, "/"); strcat(path, M.name); strcat(path, ".ELF");
    caldera_user_stat st; if (sys_stat(path, &st) < 0) { eprintf("pkg: %s has no %s.ELF to run\n", M.name, M.name); return 1; }
    char caps[40]; printf("pkg: starting %s with capabilities: %s\n", path, cap_text(M.caps, caps));
    int64_t pid = sys_spawn(path, args, M.caps), status = -1;
    if (pid <= 0) { eprintf("pkg: could not start %s (error %d)\n", path, (int)pid); return 1; }
    sys_wait((uint64_t)pid, &status); printf("pkg: %s exited with status %d\n", M.name, (int)status); return (int)status;
}
static int do_info(const char *name) {
    if (load_keys()) return 1;
    int fd = open_record(name); if (fd < 0) return 1;
    int r = load_and_verify_head(fd, "the installed record"); sys_close(fd); if (r) return 1;
    char caps[40]; printf("%s version %u, wants: %s\n", M.name, (unsigned)M.version, cap_text(M.caps, caps));
    for (unsigned i = 0; i < M.nfiles; ++i) printf("  %8u  /APPS/%s/%s\n", (unsigned)M.f[i].size, M.name, M.f[i].path);
    return 0;
}
static int do_list(void) {
    int64_t fd = sys_open(RECDIR, CALDERA_O_RDONLY); if (fd < 0) { printf("pkg: no packages installed\n"); return 0; }
    char names[32][16]; unsigned n = 0; caldera_user_dirent e;
    while (n < 32 && sys_readdir(fd, &e) == 1) { size_t l = strlen(e.name); if (e.is_dir || l < 5 || l - 4 > 8 || strcmp(e.name + l - 4, ".REC")) continue; memcpy(names[n], e.name, l - 4); names[n][l - 4] = 0; ++n; }
    sys_close((int)fd);
    if (!n) { printf("pkg: no packages installed\n"); return 0; }
    if (load_keys()) return 1;
    for (unsigned i = 0; i < n; ++i) {
        char rp[CALDERA_PATH_MAX]; rec_path(rp, names[i]); int64_t f = sys_open(rp, CALDERA_O_RDONLY); if (f < 0) continue;
        int ok = load_and_verify_head((int)f, names[i]) == 0; sys_close((int)f);
        if (ok) { printf("%-8s version %-10u %u files\n", M.name, (unsigned)M.version, M.nfiles); } else printf("%-8s (record does not verify)\n", names[i]);
    }
    return 0;
}
int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "install")) return do_install(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "verify")) return do_verify(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "remove")) return do_remove(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "info")) return do_info(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "run")) { char *a[8]; int n = 0; a[n++] = argv[2]; for (int i = 3; i < argc && n < 7; ++i) a[n++] = argv[i]; a[n] = 0; return do_run(argv[2], a); }
    if (argc == 2 && !strcmp(argv[1], "list")) return do_list();
    eprintf("usage: pkg install FILE.CAP | list | info NAME | verify NAME | run NAME [ARGS] | remove NAME\n");
    return 2;
}
