#include "tetherio.h"
#include "crypto/ed25519.h"
/* tetherd [-1] [-g] [-p PORT]: the Tether server (docs/TETHER.md). Listens on PORT (default 2222), authenticates users by the public keys in
 * /ETC/TETHER/AUTHORIZED (one 64-hex-digit Ed25519 key per line, # comments) and runs one command per connection ("exec" channel):
 * the first record is 'x' + a command line; the reply is 'o' + output records, then 'e' + the exit status, then CLOSE. A first record of 's' opens an
 * interactive shell on a pseudo-terminal instead (client 'i' + typed bytes, including Ctrl-C = 0x03; server 'o' + terminal output).
 * -1 serves one connection and exits (-n N: N connections); -g creates /ETC/TETHER/HOST.KEY (from the kernel's hardware-seeded generator) if missing and prints the public key.
 * Refuses to run when the kernel has no hardware random source. Exit: 0 ok, 1 setup failure, 3 no network right, 4 no random source, 5 no host key. */
static uint8_t authorized[16 * 32]; static size_t n_auth;
static tether_t T; static tio_t IO;
static uint8_t rec[TETHER_MAX_DATA + 8], out[TETHER_MAX_DATA];

static void load_authorized(void) {
    static char text[2048];
    int64_t n = tio_read_file(TETHER_AUTHORIZED, text, sizeof text - 1);
    if (n <= 0) return;
    text[n] = 0;
    for (char *p = text; *p && n_auth < 16;) {
        char *e = p; while (*e && *e != '\n') ++e;
        size_t len = (size_t)(e - p); while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) --len;
        if (len >= 64 && p[0] != '#' && unhex(p, authorized + 32 * n_auth, 32)) ++n_auth;
        p = *e ? e + 1 : e;
    }
}

static int send_stream(int fd, char tag, const uint8_t *d, size_t n) {
    while (n) {
        size_t k = n > TETHER_MAX_DATA - 1 ? TETHER_MAX_DATA - 1 : n;
        out[0] = (uint8_t)tag; memcpy(out + 1, d, k);
        if (tio_send(&T, fd, out, k + 1)) return -1;
        d += k; n -= k;
    }
    return 0;
}

static void run_command(int fd, char *cmd) {
    char *argv[9]; int argc = 0;
    for (char *p = cmd; *p && argc < 8;) { while (*p == ' ') ++p; if (!*p) break; argv[argc++] = p; while (*p && *p != ' ') ++p; if (*p) *p++ = 0; }
    argv[argc] = 0;
    char path[CALDERA_PATH_MAX];
    if (argc == 0) { send_stream(fd, 'o', (const uint8_t *)"tetherd: empty command\n", 23); out[0] = 'e'; out[1] = '1'; tio_send(&T, fd, out, 2); return; }
    if (argv[0][0] == '/') { if (strlen(argv[0]) >= sizeof path) return; memcpy(path, argv[0], strlen(argv[0]) + 1); }
    else { size_t l = strlen(argv[0]); if (l > 40) return; memcpy(path, "/BIN/", 5); for (size_t i = 0; i < l; ++i) { char c = argv[0][i]; path[5 + i] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c; } memcpy(path + 5 + l, ".ELF", 5); }
    int p[2];
    int64_t pid = -1;
    if (sys_pipe(p) == 0) {
        sys_dup2(1, 15); sys_dup2(p[1], 1);
        pid = sys_spawn(path, argv, 0);                              /* children get no network or spawn rights */
        sys_dup2(15, 1); sys_close(15); sys_close(p[1]);
    }
    int64_t status = 127;
    if (pid > 0) {
        int64_t r;
        static uint8_t chunk[512];
        while ((r = sys_read(p[0], chunk, sizeof chunk)) > 0) if (send_stream(fd, 'o', chunk, (size_t)r)) break;
        sys_close(p[0]);
        if (sys_wait(pid, &status) != 0) status = 128;
    } else send_stream(fd, 'o', (const uint8_t *)"tetherd: cannot run that command\n", 33);
    char num[16]; int k = 0; int64_t v = status < 0 ? 255 : status; char d[16]; int dn = 0;
    do { d[dn++] = (char)('0' + v % 10); v /= 10; } while (v);
    num[k++] = 'e'; while (dn) num[k++] = d[--dn];
    tio_send(&T, fd, num, (size_t)k);
}

/* Interactive shell channel: a pty with /BIN/SH.ELF on the slave side. Client 'i' records are typed input (Ctrl-C = 0x03 interrupts the
 * foreground command through the pty), server 'o' records are terminal output; the session ends with 'e' + the shell's status. */
static void run_shell(int fd) {
    int pty[2];
    if (sys_openpty(pty) < 0) { send_stream(fd, 'o', (const uint8_t *)"tetherd: no terminal available\n", 31); out[0] = 'e'; out[1] = '1'; tio_send(&T, fd, out, 2); return; }
    char *sh[] = { "sh", "-i", 0 };
    sys_dup2(0, 12); sys_dup2(1, 13); sys_dup2(2, 14);
    sys_dup2(pty[1], 0); sys_dup2(pty[1], 1); sys_dup2(pty[1], 2);
    int64_t pid = sys_spawn("/BIN/SH.ELF", sh, CALDERA_CAP_NET | CALDERA_CAP_SPAWN);
    sys_dup2(12, 0); sys_dup2(13, 1); sys_dup2(14, 2); sys_close(12); sys_close(13); sys_close(14);
    sys_close(pty[1]);                                                  /* the shell holds the only slave end now */
    int live = pid > 0;
    while (live) {
        caldera_pollfd pf[2] = { { fd, CALDERA_POLLIN, 0 }, { pty[0], CALDERA_POLLIN, 0 } };
        if (!tio_pending(&T, &IO)) sys_poll(pf, 2, 1000); else pf[0].revents = CALDERA_POLLIN;
        if (pf[0].revents) {
            int rc = tio_feed(&T, &IO);
            if (rc == TETHER_E_CLOSED || rc == TIO_CLOSED_BY_TRANSPORT) break;
            if (rc < 0 && rc != TETHER_E_BUSY) break;
            size_t n;
            while (tether_read(&T, rec, sizeof rec, &n) == 1) {
                if (n >= 2 && rec[0] == 'i') { size_t off = 1; while (off < n) { int64_t w = sys_write(pty[0], rec + off, n - off); if (w <= 0) { live = 0; break; } off += (size_t)w; } }
            }
        }
        if (pf[1].revents & (CALDERA_POLLIN | CALDERA_POLLHUP)) {
            static uint8_t chunk[400];
            int64_t r = sys_read(pty[0], chunk, sizeof chunk);
            if (r <= 0) break;                                          /* the shell exited and everything it wrote has been relayed */
            if (send_stream(fd, 'o', chunk, (size_t)r)) break;
        }
    }
    sys_close(pty[0]);                                                  /* the shell, if still running, sees a hang-up */
    int64_t status = 1;
    if (pid > 0) { sys_kill((uint64_t)pid); if (sys_wait(pid, &status) < 0) status = 1; }
    char num[16]; int k = 0; int64_t v = status < 0 ? 255 : status; char d[16]; int dn = 0;
    do { d[dn++] = (char)('0' + v % 10); v /= 10; } while (v);
    num[k++] = 'e'; while (dn) num[k++] = d[--dn];
    tio_send(&T, fd, num, (size_t)k);
}

static int serve(int fd) {
    uint8_t es[32], hs[32];
    if (tio_read_file(TETHER_HOST_KEY, hs, 32) != 32) return 5;
    if (tio_random(es, 32)) return 4;
    tether_server_init(&T, es, hs, authorized, n_auth);
    for (int i = 0; i < 32; ++i) { es[i] = 0; hs[i] = 0; }
    memset(&IO, 0, sizeof IO); IO.fd = fd;
    tether_start(&T);
    while (!tether_is_established(&T)) {
        if (tio_flush(&T, fd)) return -1;
        int rc = tio_feed(&T, &IO);
        if (rc == TETHER_E_AUTH) { tio_flush(&T, fd); printf("tetherd: authentication refused\n"); return -2; }
        if (rc < 0 && rc != TETHER_E_BUSY) { printf("tetherd: handshake failed (%d)\n", rc); return -2; }
    }
    tio_flush(&T, fd);
    char hexid[65]; tohex(tether_session_id(&T), 32, hexid);
    printf("tetherd: session %s established for user key %x%x\n", hexid, tether_peer_user(&T)[0], tether_peer_user(&T)[1]);
    size_t len;
    if (tio_recv(&T, &IO, rec, &len) == 1 && len >= 2 && rec[0] == 'x' && len < sizeof rec) { rec[len] = 0; run_command(fd, (char *)rec + 1); }
    else if (len == 1 && rec[0] == 's') { sys_socktimeout(fd, 0); run_shell(fd); }
    if (tether_is_established(&T)) { tether_close(&T); tio_flush(&T, fd); }
    return 0;
}

int main(int argc, char **argv) {
    int64_t limit = 0; int gen = 0; int64_t port = 2222;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-1")) limit = 1;
        else if (!strcmp(argv[i], "-n") && i + 1 < argc) limit = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-g")) gen = 1;
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else { eprintf("usage: tetherd [-1] [-n N] [-g] [-p PORT]\n"); return 2; }
    }
    uint8_t probe[8];
    if (sys_getrandom(probe, 8, 0) == CALDERA_E_NORANDOM) { eprintf("tetherd: the kernel has no hardware random source; refusing to run (keys must not come from a weak generator)\n"); return 4; }
    sys_mkdir(TETHER_DIR);
    uint8_t seed[32], pub[32]; char hex[65];
    if (tio_read_file(TETHER_HOST_KEY, seed, 32) != 32) {
        if (!gen) { eprintf("tetherd: no host key (%s); run with -g to create one\n", TETHER_HOST_KEY); return 5; }
        if (tio_random(seed, 32) || tio_write_file(TETHER_HOST_KEY, seed, 32, 0)) { eprintf("tetherd: cannot create the host key\n"); return 1; }
    }
    caldera_ed25519_pubkey(pub, seed);
    for (int i = 0; i < 32; ++i) seed[i] = 0;
    tohex(pub, 32, hex);
    printf("tetherd: host key %s\n", hex);
    load_authorized();
    printf("tetherd: %d authorised key(s)\n", (int)n_auth);
    int64_t ls = sys_socket(CALDERA_SOCK_TCP);
    if (ls == CALDERA_E_PERM) { eprintf("tetherd: this program may not use the network\n"); return 3; }
    if (ls < 0 || sys_listen((int)ls, (uint64_t)port) < 0) { eprintf("tetherd: cannot listen on port %d\n", (int)port); return 1; }
    sys_socktimeout((int)ls, 30000);
    printf("tetherd: listening on port %d\n", (int)port);
    for (;;) {
        int64_t c = sys_accept((int)ls);
        if (c == CALDERA_E_TIMEDOUT) { printf("tetherd: idle, stopping\n"); break; }
        if (c < 0) { eprintf("tetherd: accept failed (%d)\n", (int)c); return 1; }
        sys_socktimeout((int)c, 20000);
        int rc = serve((int)c);
        sys_close((int)c);
        printf("tetherd: connection done (%d)\n", rc);
        if (rc == 4 || rc == 5) return rc;
        if (limit && --limit == 0) break;
    }
    return 0;
}
