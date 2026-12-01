#include "libc.h"
#include "crypto/sha256.h"
#include "update_manifest.h"
#include "update_trust.h"
#include "crypto/ed25519.h"
/* update check | apply | status | rollback | auto [-q]       (see docs/UPDATES.md)
 * If /ETC/UPDATE.KEY (64 hex digits: the vendor's Ed25519 public key) exists, every manifest MUST carry a valid `sig` line over the text above it; an unsigned or wrongly signed manifest is rejected before anything is downloaded. Without the key file the client runs unauthenticated and says so.
 * Reads /ETC/UPDATE.CFG:   server=http(s)://HOST[:PORT]/PREFIX   layout=flat (GitHub release assets: /files/BIN/X.ELF is the asset BIN-X.ELF)   resolve=IP (connect there, for tests)   manifest=NAME (default manifest.txt)   channel=NAME   auto=off|check|apply
 * Files are fetched from  SERVER/NAME  (the manifest)  and  SERVER/files/BIN/ECHO.ELF  (a file), checked against the manifest's SHA-256 and
 * size, staged in /UPDATE/STAGE, and only then swapped in, one by one, with the old copies kept in /UPDATE/OLD so that a failure at any point
 * (or an interrupted run, found by /UPDATE/JOURNAL on the next start) puts everything back.
 * Exit codes: 0 up to date / done, 10 an update is available (check), 1 failure, 2 usage, 3 no permission. Needs the network and spawn rights. */
#define CFG "/ETC/UPDATE.CFG"
#define KEYFILE "/ETC/UPDATE.KEY"
#define STATE "/ETC/UPDATE.STA"
#define MANIFEST_LOCAL "/UPDATE/MANIFEST"
#define JOURNAL "/UPDATE/JOURNAL"
#define INDEX "/UPDATE/OLD/INDEX"

static int quiet;
static caldera_trust T; static int have_trust;
static char server[160], manifest_name[40] = "manifest.txt", channel[16], resolve_ip[20]; static int layout_flat;
static caldera_manifest M;
static char textbuf[CALDERA_MANIFEST_MAX_BYTES + 1];

#define SAY(...) do { if (!quiet) printf(__VA_ARGS__); } while (0)

static int64_t read_all(const char *path, char *buf, size_t cap) {          /* bytes read, or negative; the buffer is NUL-terminated */
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) return fd;
    size_t n = 0;
    for (;;) {
        if (n + 1 >= cap) { sys_close((int)fd); return CALDERA_E_NOSPC; }
        int64_t r = sys_read((int)fd, buf + n, cap - 1 - n);
        if (r < 0) { sys_close((int)fd); return r; }
        if (r == 0) break;
        n += (size_t)r;
    }
    sys_close((int)fd);
    buf[n] = 0;
    return (int64_t)n;
}
static int write_file(const char *path, const char *data, size_t n) {
    int64_t fd = sys_open(path, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
    if (fd < 0) return -1;
    int r = write_all((int)fd, data, n);
    sys_close((int)fd);
    return r == 0 ? 0 : -1;
}
static int copy_file(const char *from, const char *to) {
    static char buf[2048];
    int64_t in = sys_open(from, CALDERA_O_RDONLY);
    if (in < 0) return -1;
    int64_t out = sys_open(to, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
    if (out < 0) { sys_close((int)in); return -1; }
    int rc = 0;
    for (;;) { int64_t r = sys_read((int)in, buf, sizeof buf); if (r < 0) { rc = -1; break; } if (r == 0) break; if (write_all((int)out, buf, (size_t)r)) { rc = -1; break; } }
    sys_close((int)in); sys_close((int)out);
    return rc;
}
/* SHA-256 and size of a file; returns 0, or -1 if it cannot be read. */
static int hash_file(const char *path, uint8_t digest[32], uint64_t *size) {
    static char buf[2048];
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) return -1;
    caldera_sha256_ctx c; caldera_sha256_init(&c);
    uint64_t total = 0;
    for (;;) { int64_t r = sys_read((int)fd, buf, sizeof buf); if (r < 0) { sys_close((int)fd); return -1; } if (r == 0) break; caldera_sha256_update(&c, buf, (size_t)r); total += (uint64_t)r; }
    sys_close((int)fd);
    caldera_sha256_final(&c, digest);
    *size = total;
    return 0;
}
static int matches(const caldera_manifest_file *f) {                          /* is the installed file exactly what the manifest says? */
    uint8_t d[32]; uint64_t sz;
    return hash_file(f->path, d, &sz) == 0 && sz == f->size && caldera_digest_equal(d, f->sha256, 32);
}
static void numname(char *out, const char *prefix, unsigned n) { size_t l = strlen(prefix); memcpy(out, prefix, l); char d[8]; int k = 0; do { d[k++] = (char)('0' + n % 10); n /= 10; } while (n); while (k) out[l++] = d[--k]; out[l] = 0; }

static void ensure_dirs(void) { sys_mkdir("/UPDATE"); sys_mkdir("/UPDATE/STAGE"); sys_mkdir("/UPDATE/OLD"); }

static int load_config(void) {
    static char cfg[1024];
    int64_t n = read_all(CFG, cfg, sizeof cfg);
    if (n < 0) { eprintf("update: no configuration (%s): create it with a line  server=http://HOST[:PORT]/PREFIX\n", CFG); return -1; }
    for (char *l = cfg; *l; ) {
        char *e = l; while (*e && *e != '\n') ++e;
        size_t len = (size_t)(e - l); if (len && l[len - 1] == '\r') --len;
        if (len > 7 && !strncmp(l, "server=", 7) && len - 7 < sizeof server) { memcpy(server, l + 7, len - 7); server[len - 7] = 0; }
        else if (len > 9 && !strncmp(l, "manifest=", 9) && len - 9 < sizeof manifest_name) { memcpy(manifest_name, l + 9, len - 9); manifest_name[len - 9] = 0; }
        else if (len > 8 && !strncmp(l, "resolve=", 8) && len - 8 < sizeof resolve_ip) { memcpy(resolve_ip, l + 8, len - 8); resolve_ip[len - 8] = 0; }
        else if (len == 11 && !strncmp(l, "layout=flat", 11)) layout_flat = 1;
        else if (len > 8 && !strncmp(l, "channel=", 8) && len - 8 < sizeof channel) { memcpy(channel, l + 8, len - 8); channel[len - 8] = 0; }
        l = *e ? e + 1 : e;
    }
    int https = !strncmp(server, "https://", 8);
    if (!https && strncmp(server, "http://", 7)) { eprintf("update: %s needs a server=http://… or https://… line\n", CFG); return -1; }
    size_t sl = strlen(server); while (sl > 8 && server[sl - 1] == '/') server[--sl] = 0;
    return 0;
}
static const char *cfg_value(const char *key) {                                 /* a value from the config file, for auto= */
    static char cfg[1024], val[16];
    if (read_all(CFG, cfg, sizeof cfg) < 0) return "";
    size_t kl = strlen(key); val[0] = 0;
    for (char *l = cfg; *l; ) { char *e = l; while (*e && *e != '\n') ++e; size_t len = (size_t)(e - l); if (len && l[len - 1] == '\r') --len; if (len > kl && !strncmp(l, key, kl) && l[kl] == '=' && len - kl - 1 < sizeof val) { memcpy(val, l + kl + 1, len - kl - 1); val[len - kl - 1] = 0; } l = *e ? e + 1 : e; }
    return val;
}
static uint64_t current_serial(void) {
    static char st[64];
    if (read_all(STATE, st, sizeof st) < 0) return 0;
    return !strncmp(st, "serial=", 7) ? (uint64_t)atoi(st + 7) : 0;
}
static int save_serial(uint64_t serial) {
    char b[40]; memcpy(b, "serial=", 7); size_t k = 7; char d[24]; int n = 0; uint64_t v = serial; do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) b[k++] = d[--n]; b[k++] = '\n';
    return write_file(STATE, b, k);
}
static int http_get(const char *path_suffix, const char *dest) {              /* server + path_suffix -> dest; 0 on success */
    char url[260];
    size_t a = strlen(server), b = strlen(path_suffix);
    if (a + b + 1 > sizeof url) return -1;
    memcpy(url, server, a); memcpy(url + a, path_suffix, b + 1);
    if (layout_flat && !strncmp(path_suffix, "/files/", 7)) { for (size_t k = a + 7; url[k]; ++k) if (url[k] == '/') url[k] = '-'; memmove(url + a + 1, url + a + 7, strlen(url + a + 7) + 1); }   /* GitHub release assets are flat: /files/BIN/X.ELF is the asset BIN-X.ELF */
    char *argv[] = { "fetch", "-T", "20", "-o", (char *)dest, url, 0 };
    if (resolve_ip[0]) { argv[1] = "-R"; argv[2] = resolve_ip; }
    int64_t pid = sys_spawn("/BIN/FETCH.ELF", argv, CALDERA_CAP_NET);
    if (pid < 0) { eprintf("update: cannot start fetch (error %d)\n", (int)pid); return -1; }
    int64_t st = 0; int64_t wr = sys_wait(pid, &st);
    if (wr != 0 || st != 0) eprintf("update: fetch %s (wait %d, status %d)\n", wr == 1 ? "crashed" : "failed", (int)wr, (int)st);
    return wr == 0 && st == 0 ? 0 : -1;
}

/* Put back what an interrupted or failed apply replaced. Safe to run when there is nothing to restore. */
static int rollback_files(void) {
    static char idx[4096];
    int64_t n = read_all(INDEX, idx, sizeof idx);
    if (n < 0) return -1;
    int failed = 0; uint64_t prev = 0; int have_prev = 0;
    for (char *l = idx; *l; ) {
        char *e = l; while (*e && *e != '\n') ++e;
        char saved = *e; *e = 0;
        if (!strncmp(l, "prev ", 5)) { prev = (uint64_t)atoi(l + 5); have_prev = 1; }
        else if (!strncmp(l, "file ", 5)) {                                     /* file N EXISTED PATH */
            const char *p = l + 5; unsigned i = (unsigned)atoi(p); while (*p && *p != ' ') ++p; if (*p) ++p;
            int existed = *p == '1'; while (*p && *p != ' ') ++p; if (*p) ++p;
            char old[32]; numname(old, "/UPDATE/OLD/F", i);
            if (existed) { if (copy_file(old, p) != 0) { eprintf("update: could not restore %s\n", p); failed = 1; } }
            else sys_unlink(p);
        }
        *e = saved; l = saved ? e + 1 : e;
    }
    if (have_prev) save_serial(prev);
    return failed ? -1 : 0;
}
static void clean_stage(void) { char n[32]; for (unsigned i = 0; i < CALDERA_MANIFEST_MAX_FILES; ++i) { numname(n, "/UPDATE/STAGE/F", i); sys_unlink(n); } }

static int recover_interrupted(void) {
    caldera_user_stat st;
    if (sys_stat(JOURNAL, &st) != 0) return 0;
    eprintf("update: an earlier update was interrupted; restoring the previous files\n");
    int r = rollback_files();
    sys_unlink(JOURNAL);
    clean_stage();
    return r;
}

/* Fetch and parse the manifest. Returns 0 and fills M, or -1. */
static int get_manifest(void) {
    ensure_dirs();
    char suffix[64]; suffix[0] = '/'; memcpy(suffix + 1, manifest_name, strlen(manifest_name) + 1);
    if (http_get(suffix, MANIFEST_LOCAL) != 0) { eprintf("update: cannot download the manifest from %s\n", server); return -1; }
    int64_t n = read_all(MANIFEST_LOCAL, textbuf, sizeof textbuf);
    if (n <= 0) { eprintf("update: the manifest is empty or unreadable\n"); return -1; }
    int r = caldera_manifest_parse(textbuf, (size_t)n, &M);
    if (r != MANIFEST_OK) { eprintf("update: bad manifest: %s\n", caldera_manifest_error(r)); return -1; }
    {   /* authenticity: with a key file installed, the manifest must be signed by a trusted, non-revoked key */
        static char keytext[1400]; int64_t kn = read_all(KEYFILE, keytext, sizeof keytext - 1);
        have_trust = 0;
        if (kn >= 0) {
            int tr = caldera_trust_parse(keytext, (size_t)kn, &T);
            if (tr != TRUST_OK) { eprintf("update: %s is unusable: %s\n", KEYFILE, caldera_trust_error(tr)); return -1; }
            have_trust = 1;
            if (!M.has_signature) { eprintf("update: the manifest is not signed, and this system requires signed updates (%s exists)\n", KEYFILE); return -1; }
            if (!caldera_trust_verify(&T, textbuf, M.signed_length, M.signature, 0)) { eprintf("update: the manifest signature does not verify against any trusted key in %s: refusing it\n", KEYFILE); return -1; }
            SAY("update: manifest signature verified\n");
        } else if (!quiet) eprintf("update: warning: no %s, so manifests are not authenticated\n", KEYFILE);
        if ((M.ntrust || M.nrevoke) && !have_trust) { eprintf("update: the manifest changes trusted keys but this system has no %s: refusing it\n", KEYFILE); return -1; }
    }
    if (channel[0] && strcmp(channel, M.channel)) { eprintf("update: the manifest is for channel '%s', this system follows '%s'\n", M.channel, channel); return -1; }
    return 0;
}

/* Apply the verified manifest's key changes and save the key file (before any file is installed). Returns 0, or -1 with nothing changed. */
static int apply_key_changes(void) {
    if (!M.ntrust && !M.nrevoke) return 0;
    caldera_trust next = T;
    int r = caldera_trust_apply(&next, &M);
    if (r != TRUST_OK) { eprintf("update: refusing the key changes in this manifest: %s\n", caldera_trust_error(r)); return -1; }
    static char out[1400];
    size_t n = caldera_trust_serialize(&next, out, sizeof out);
    if (!n || write_file(KEYFILE, out, n) != 0) { eprintf("update: cannot save %s; nothing was changed\n", KEYFILE); return -1; }
    T = next;
    SAY("update: trusted keys changed: %d trusted, %d revoked\n", (int)T.n_active, (int)T.n_revoked);
    return 0;
}

/* A boot loader in the manifest: download it, check size and SHA-256, and have the kernel replace \EFI\BOOT\BOOTAA64.EFI on the ESP (needs the BOOT right and ESP access). */
#define LOADER_NEW "/UPDATE/LOADER.NEW"
static int fetch_loader(void) {          /* phase 1, with the other downloads: BEFORE any program is replaced */
    uint8_t d[32]; uint64_t sz;
    if (http_get("/files/LOADER.EFI", LOADER_NEW) != 0 || hash_file(LOADER_NEW, d, &sz) != 0) { eprintf("update: could not download the boot loader\n"); return -1; }
    if (sz != M.loader_size || !caldera_digest_equal(d, M.loader_sha256, 32)) { eprintf("update: the boot loader does not match the manifest (size or SHA-256)\n"); sys_unlink(LOADER_NEW); return -1; }
    SAY("  downloaded and verified the boot loader (%d bytes)\n", (int)sz);
    return 0;
}
static int stage_loader(void) {          /* phase 2 */
    int64_t r = sys_bootslot(CALDERA_BOOT_STAGE_LOADER, (uint64_t)LOADER_NEW, 0);
    sys_unlink(LOADER_NEW);
    if (r == CALDERA_E_PERM) { eprintf("update: this program may not update the boot loader\n"); return -1; }
    if (r == CALDERA_E_NOSYS) { eprintf("update: the kernel has no access to the EFI System Partition, so the boot loader cannot be updated\n"); return -1; }
    if (r < 0) { eprintf("update: updating the boot loader failed (error %d); a backup of the old one is at \\EFI\\BOOT\\BOOTAA64.BAK\n", (int)r); return -1; }
    SAY("update: boot loader updated (backup kept at \\EFI\\BOOT\\BOOTAA64.BAK); restart to use it\n");
    return 0;
}

/* A kernel in the manifest: download it, check size and SHA-256, and have the kernel stage it in the inactive boot slot (needs the BOOT right and ESP access). */
#define KERNEL_NEW "/UPDATE/KERNEL.NEW"
static int fetch_kernel(void) {          /* phase 1, with the other downloads: BEFORE any program is replaced (the downloader itself may be one of them) */
    uint8_t d[32]; uint64_t sz;
    if (http_get("/files/KERNEL.BIN", KERNEL_NEW) != 0 || hash_file(KERNEL_NEW, d, &sz) != 0) { eprintf("update: could not download the kernel\n"); return -1; }
    if (sz != M.kernel_size || !caldera_digest_equal(d, M.kernel_sha256, 32)) { eprintf("update: the kernel does not match the manifest (size or SHA-256)\n"); sys_unlink(KERNEL_NEW); return -1; }
    SAY("  downloaded and verified the kernel (%d bytes)\n", (int)sz);
    return 0;
}
static int stage_kernel(void) {          /* phase 2: hand the verified file to the kernel */
    int64_t r = sys_bootslot(CALDERA_BOOT_STAGE, (uint64_t)KERNEL_NEW, 3);
    sys_unlink(KERNEL_NEW);
    if (r == CALDERA_E_PERM) { eprintf("update: this program may not stage kernels\n"); return -1; }
    if (r == CALDERA_E_NOSYS) { eprintf("update: the kernel has no access to the EFI System Partition, so a new kernel cannot be staged\n"); return -1; }
    if (r < 0) { eprintf("update: staging the kernel failed (error %d)\n", (int)r); return -1; }
    SAY("update: kernel staged in slot %c on trial for 3 boots: restart to try it (it confirms itself when init finishes cleanly, and rolls back if it does not)\n", (char)r);
    return 0;
}

static int cmd_check(int apply) {
    if (load_config() != 0) return 1;
    if (get_manifest() != 0) return 1;
    uint64_t have = current_serial();
    if (M.serial < have) { eprintf("update: the server offers serial %d but %d is installed: refusing to go back\n", (int)M.serial, (int)have); return 1; }
    unsigned changed[CALDERA_MANIFEST_MAX_FILES], nchanged = 0;
    for (unsigned i = 0; i < M.count; ++i) if (!matches(&M.files[i])) changed[nchanged++] = i;
    int key_changes = (M.ntrust || M.nrevoke) && (M.serial > have);
    if (key_changes && !apply) { SAY("update: version %s (serial %d) changes the trusted update keys: run 'update apply'\n", M.version, (int)M.serial); return 10; }
    int kernel_pending = M.has_kernel && M.serial > have;
    int loader_flag = M.has_loader && M.serial > have;
    if (kernel_pending && !apply) { SAY("update: version %s (serial %d) includes a new kernel (%d bytes): run 'update apply'\n", M.version, (int)M.serial, (int)M.kernel_size); if (!nchanged) return 10; }
    if (loader_flag && !apply) { SAY("update: version %s (serial %d) includes a new boot loader (%d bytes): run 'update apply'\n", M.version, (int)M.serial, (int)M.loader_size); if (!nchanged && !kernel_pending) return 10; }
    if (nchanged == 0 && (kernel_pending || loader_flag) && apply) {
        if (key_changes && apply_key_changes() != 0) return 1;
        if (kernel_pending && (fetch_kernel() != 0 || stage_kernel() != 0)) return 1;
        if (loader_flag && (fetch_loader() != 0 || stage_loader() != 0)) return 1;
        save_serial(M.serial); return 0;
    }
    if (nchanged == 0) { if (key_changes && apply_key_changes() != 0) return 1; if (M.serial > have) save_serial(M.serial); SAY("update: up to date (version %s, serial %d)\n", M.version, (int)M.serial); return 0; }
    SAY("update: version %s (serial %d) is available: %d file(s) differ\n", M.version, (int)M.serial, (int)nchanged);
    for (unsigned k = 0; k < nchanged; ++k) SAY("  %s (%d bytes)\n", M.files[changed[k]].path, (int)M.files[changed[k]].size);
    if (!apply) return 10;

    /* 1. download and verify everything before touching the system */
    for (unsigned k = 0; k < nchanged; ++k) {
        caldera_manifest_file *f = &M.files[changed[k]];
        char stage[32], suffix[CALDERA_MANIFEST_PATH_MAX + 8];
        numname(stage, "/UPDATE/STAGE/F", k);
        memcpy(suffix, "/files", 6); memcpy(suffix + 6, f->path, strlen(f->path) + 1);
        uint8_t d[32]; uint64_t sz;
        if (http_get(suffix, stage) != 0 || hash_file(stage, d, &sz) != 0) { eprintf("update: could not download %s; nothing was changed\n", f->path); clean_stage(); return 1; }
        if (sz != f->size || !caldera_digest_equal(d, f->sha256, 32)) { eprintf("update: %s does not match the manifest (size or SHA-256); nothing was changed\n", f->path); clean_stage(); return 1; }
        SAY("  downloaded and verified %s\n", f->path);
    }
    if (kernel_pending && fetch_kernel() != 0) { clean_stage(); return 1; }
    if (loader_flag && fetch_loader() != 0) { clean_stage(); sys_unlink(KERNEL_NEW); return 1; }
    if (key_changes && apply_key_changes() != 0) { clean_stage(); sys_unlink(KERNEL_NEW); return 1; }
    /* 2. journal, back up, swap, verify; any failure restores */
    if (write_file(JOURNAL, "applying\n", 9) != 0) { eprintf("update: cannot write the journal\n"); clean_stage(); return 1; }
    static char idx[4096]; size_t il = 0;
    { char b[48]; memcpy(b, "prev ", 5); size_t k = 5; char dgt[24]; int dn = 0; uint64_t v = have; do { dgt[dn++] = (char)('0' + v % 10); v /= 10; } while (v); while (dn) b[k++] = dgt[--dn]; b[k++] = '\n'; memcpy(idx, b, k); il = k; }
    int ok = 1;
    for (unsigned k = 0; k < nchanged && ok; ++k) {
        caldera_manifest_file *f = &M.files[changed[k]];
        char old[32]; numname(old, "/UPDATE/OLD/F", k);
        caldera_user_stat st; int existed = sys_stat(f->path, &st) == 0;
        if (existed && copy_file(f->path, old) != 0) { eprintf("update: cannot back up %s\n", f->path); ok = 0; break; }
        char line[CALDERA_MANIFEST_PATH_MAX + 32]; int ln = 0;
        memcpy(line, "file ", 5); ln = 5; char dgt[8]; int dn = 0; unsigned v = k; do { dgt[dn++] = (char)('0' + v % 10); v /= 10; } while (v); while (dn) line[ln++] = dgt[--dn];
        line[ln++] = ' '; line[ln++] = existed ? '1' : '0'; line[ln++] = ' '; memcpy(line + ln, f->path, strlen(f->path)); ln += (int)strlen(f->path); line[ln++] = '\n';
        if (il + (size_t)ln >= sizeof idx) { eprintf("update: too many files\n"); ok = 0; break; }
        memcpy(idx + il, line, (size_t)ln); il += (size_t)ln;
        if (write_file(INDEX, idx, il) != 0) { eprintf("update: cannot write the restore index\n"); ok = 0; break; }          /* written before the file is touched */
        char stage[32]; numname(stage, "/UPDATE/STAGE/F", k);
        if (copy_file(stage, f->path) != 0 || !matches(f)) { eprintf("update: could not install %s\n", f->path); ok = 0; }
    }
    if (ok && kernel_pending && stage_kernel() != 0) ok = 0;
    if (ok && loader_flag && stage_loader() != 0) ok = 0;
    if (!ok) { eprintf("update: restoring the previous files\n"); int r = rollback_files(); sys_unlink(JOURNAL); clean_stage(); return r == 0 ? 1 : 1; }
    save_serial(M.serial);
    sys_unlink(JOURNAL);
    clean_stage();
    sys_unlink(KERNEL_NEW);
    SAY("update: now at version %s (serial %d). Programs already running keep the old code until they are restarted.\n", M.version, (int)M.serial);
    return 0;
}
static int cmd_rollback(void) {
    caldera_user_stat st;
    if (sys_stat(INDEX, &st) != 0) { eprintf("update: nothing to roll back\n"); return 1; }
    if (rollback_files() != 0) return 1;
    sys_unlink(INDEX);
    printf("update: the previous files were restored\n");
    return 0;
}
static int cmd_status(void) {
    printf("installed serial: %d\n", (int)current_serial());
    caldera_user_stat st;
    printf("interrupted update pending: %s\n", sys_stat(JOURNAL, &st) == 0 ? "yes" : "no");
    printf("rollback available: %s\n", sys_stat(INDEX, &st) == 0 ? "yes" : "no");
    { caldera_bootslot_status bs;
      if (sys_bootslot(CALDERA_BOOT_STATUS, (uint64_t)&bs, 0) == 0) {
          printf("boot slots: running %c%s, active %c", bs.running, bs.running_trial ? " (trial)" : "", bs.active);
          if (bs.trial) printf(", trial %c with %d boot(s) left", bs.trial, (int)bs.tries);
          if (bs.failed) printf(", last failed trial %c", bs.failed);
          printf("%s\n", bs.esp_available ? "" : " (no ESP access: staging unavailable)");
      } }
    printf("automatic updates: %s\n", cfg_value("auto")[0] ? cfg_value("auto") : "off");
    return 0;
}
int main(int argc, char **argv) {
    int i = 1;
    if (i < argc && !strcmp(argv[i], "-q")) { quiet = 1; ++i; }
    if (i >= argc) { eprintf("usage: update [-q] check|apply|status|rollback|auto\n"); return 2; }
    const char *cmd = argv[i];
    if (!strcmp(cmd, "status")) return cmd_status();
    ensure_dirs();
    if (recover_interrupted() != 0) return 1;
    if (!strcmp(cmd, "check")) return cmd_check(0);
    if (!strcmp(cmd, "apply")) return cmd_check(1);
    if (!strcmp(cmd, "rollback")) return cmd_rollback();
    if (!strcmp(cmd, "auto")) {
        const char *mode = cfg_value("auto");
        if (!strcmp(mode, "apply")) return cmd_check(1);
        if (!strcmp(mode, "check")) { int r = cmd_check(0); return r == 10 ? 0 : r; }
        return 0;                                                               /* off, absent or unknown: do nothing */
    }
    eprintf("update: unknown command %s\n", cmd);
    return 2;
}
