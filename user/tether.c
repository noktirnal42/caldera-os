#include "tetherio.h"
#include "crypto/ed25519.h"
/* tether [-p PORT] [-i KEYFILE] [-y] HOST COMMAND...   run a command on a Tether server (docs/TETHER.md); HOST is a dotted IPv4 address.
 * tether -g [KEYFILE]                                  create a user key (default /ETC/TETHER/USER.KEY) from the kernel's hardware-seeded generator and print its public key.
 * Host keys are remembered in /ETC/TETHER/KNOWN as "ADDRESS:PORT PUBLIC-KEY-HEX". A known host whose key changed is refused with a loud warning (exit 5).
 * An unknown host is refused unless -y (accept and remember) is given; the key is printed so it can be compared out of band.
 * The command's output goes to stdout and the exit status is the command's. Other exit codes: 1 failure, 2 usage, 3 no network right, 4 no random source,
 * 5 host key changed or refused, 6 authentication refused. */
static tether_t T; static tio_t IO;
static uint8_t rec[TETHER_MAX_DATA + 8], known_key[32];

static int parse_ip(const char *s, uint32_t *ip) {
    uint32_t v = 0; int parts = 0;
    for (;;) {
        if (*s < '0' || *s > '9') return 0;
        int64_t n = 0; while (*s >= '0' && *s <= '9') { n = n * 10 + (*s++ - '0'); if (n > 255) return 0; }
        v = v << 8 | (uint32_t)n; ++parts;
        if (!*s) break;
        if (*s++ != '.') return 0;
    }
    if (parts != 4) return 0;
    *ip = v; return 1;
}

/* Look up "ADDRESS:PORT" in the known-hosts file. */
static int find_known(const char *id) {
    static char text[4096];
    int64_t n = tio_read_file(TETHER_KNOWN, text, sizeof text - 1);
    if (n <= 0) return 0;
    text[n] = 0; size_t il = strlen(id);
    for (char *p = text; *p;) {
        char *e = p; while (*e && *e != '\n') ++e;
        if ((size_t)(e - p) >= il + 1 + 64 && !strncmp(p, id, il) && p[il] == ' ' && unhex(p + il + 1, known_key, 32)) return 1;
        p = *e ? e + 1 : e;
    }
    return 0;
}

int main(int argc, char **argv) {
    int accept_new = 0, gen = 0, shell = 0, i = 1; int64_t port = 2222; const char *keyfile = TETHER_USER_KEY;
    for (; i < argc && argv[i][0] == '-'; ++i) {
        if (!strcmp(argv[i], "-y")) accept_new = 1;
        else if (!strcmp(argv[i], "-g")) gen = 1;
        else if (!strcmp(argv[i], "-s")) shell = 1;
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-i") && i + 1 < argc) keyfile = argv[++i];
        else { eprintf("tether: unknown option %s\n", argv[i]); return 2; }
    }
    if (gen) {
        if (i < argc) keyfile = argv[i];
        uint8_t seed[32], pub[32]; char hex[65];
        sys_mkdir(TETHER_DIR);
        if (tio_random(seed, 32)) { eprintf("tether: the kernel has no hardware random source; refusing to create a key\n"); return 4; }
        if (tio_write_file(keyfile, seed, 32, 0)) { eprintf("tether: cannot write %s\n", keyfile); return 1; }
        caldera_ed25519_pubkey(pub, seed); tohex(pub, 32, hex);
        for (int k = 0; k < 32; ++k) seed[k] = 0;
        printf("%s\n", hex);
        return 0;
    }
    if (argc - i < (shell ? 1 : 2) || port < 1 || port > 65535) { eprintf("usage: tether [-p PORT] [-i KEYFILE] [-y] HOST COMMAND...\n       tether -s [-p PORT] [-i KEYFILE] [-y] HOST     (interactive shell; ~c = Ctrl-C, ~. = leave)\n       tether -g [KEYFILE]\n"); return 2; }
    uint32_t ip;
    if (!parse_ip(argv[i], &ip)) { eprintf("tether: HOST must be a dotted IPv4 address\n"); return 2; }
    char id[48]; { size_t l = strlen(argv[i]); if (l > 15) return 2; memcpy(id, argv[i], l); id[l] = ':'; char d[8]; int dn = 0; int64_t v = port; do { d[dn++] = (char)('0' + v % 10); v /= 10; } while (v); size_t o = l + 1; while (dn) id[o++] = d[--dn]; id[o] = 0; }
    char cmd[TETHER_MAX_DATA]; size_t cl = 1; cmd[0] = shell ? 's' : 'x';
    for (int k = i + 1; !shell && k < argc; ++k) { size_t l = strlen(argv[k]); if (cl + l + 1 >= sizeof cmd) { eprintf("tether: command too long\n"); return 2; } if (k > i + 1) cmd[cl++] = ' '; memcpy(cmd + cl, argv[k], l); cl += l; }

    uint8_t useed[32], eseed[32];
    if (tio_read_file(keyfile, useed, 32) != 32) { eprintf("tether: no user key at %s (create one with: tether -g)\n", keyfile); return 1; }
    if (tio_random(eseed, 32)) { eprintf("tether: the kernel has no hardware random source; refusing to connect\n"); return 4; }
    int have_known = find_known(id);

    int64_t fd = sys_socket(CALDERA_SOCK_TCP);
    if (fd == CALDERA_E_PERM) { eprintf("tether: this program may not use the network\n"); return 3; }
    if (fd < 0 || sys_connect((int)fd, ip, (uint64_t)port) < 0) { eprintf("tether: cannot connect to %s\n", id); return 1; }
    sys_socktimeout((int)fd, 20000);
    tether_client_init(&T, eseed, useed, have_known ? known_key : 0);
    for (int k = 0; k < 32; ++k) { eseed[k] = 0; useed[k] = 0; }
    IO.fd = (int)fd;
    tether_start(&T);
    while (!tether_is_established(&T)) {
        if (tio_flush(&T, (int)fd)) { eprintf("tether: connection lost\n"); return 1; }
        if (T.state == TETHER_S_C_WAIT_HOST_DECISION) {
            char hex[65]; tohex(tether_peer_host(&T), 32, hex);
            if (!accept_new) { eprintf("tether: the authenticity of %s cannot be established.\n  host key: %s\n  Compare it with the server's, then repeat the command with -y to trust it.\n", id, hex); return 5; }
            char line[160]; size_t l = strlen(id); memcpy(line, id, l); line[l++] = ' '; memcpy(line + l, hex, 64); l += 64; line[l++] = '\n';
            if (tio_write_file(TETHER_KNOWN, line, l, 1)) eprintf("tether: warning: could not record the host key\n");
            eprintf("tether: trusting %s (host key %s) and remembering it\n", id, hex);
            if (tether_host_decision(&T, 1)) return 1;
            continue;
        }
        int rc = tio_feed(&T, &IO);
        if (rc == TETHER_E_HOSTKEY) { eprintf("tether: WARNING: THE HOST KEY FOR %s HAS CHANGED. Someone may be impersonating it; refusing to connect.\n", id); return 5; }
        if (rc == TETHER_E_AUTH) { eprintf("tether: the server refused our user key\n"); return 6; }
        if (rc == TETHER_E_HOSTSIG) { eprintf("tether: the server's identity signature is invalid\n"); return 5; }
        if (rc < 0 && rc != TETHER_E_BUSY) { eprintf("tether: handshake failed (%d)\n", rc); return 1; }
    }
    if (tio_send(&T, (int)fd, cmd, cl)) { eprintf("tether: send failed\n"); return 1; }
    int status = 1, got_status = 0;
    size_t len;
    if (shell) {
        /* Interactive: the local console is line-buffered, so lines are sent whole. "~c" sends Ctrl-C to the remote foreground command, "~." leaves. */
        static char line[300]; int stdin_eof = 0, idle = 0;
        for (;;) {
            caldera_pollfd pf[2] = { { (int)fd, CALDERA_POLLIN, 0 }, { stdin_eof ? -1 : 0, CALDERA_POLLIN, 0 } };
            int net_ready = tio_pending(&T, &IO);
            if (!net_ready) { sys_poll(pf, 2, 1000); net_ready = pf[0].revents != 0; if (!net_ready && !pf[1].revents && stdin_eof && ++idle >= 10) break; }      /* input ended: wait a little for the server to finish */
            if (net_ready) {
                int rc = tio_feed(&T, &IO);
                if (rc == TETHER_E_CLOSED || rc == TIO_CLOSED_BY_TRANSPORT) break;
                if (rc < 0 && rc != TETHER_E_BUSY) { eprintf("tether: connection error (%d)\n", rc); break; }
                while (tether_read(&T, rec, sizeof rec, &len) == 1) {
                    if (len >= 1 && rec[0] == 'o') write_all(1, rec + 1, len - 1);
                    else if (len >= 2 && rec[0] == 'e') { status = 0; for (size_t k = 1; k < len; ++k) status = status * 10 + (rec[k] - '0'); got_status = 1; }
                }
                if (got_status) break;
            }
            if (!net_ready && pf[1].revents) {
                int64_t r = sys_read(0, line + 1, sizeof line - 1);
                if (r <= 0) { stdin_eof = 1; continue; }                 /* end of input (a script): keep reading the server's answers */
                line[0] = 'i';
                if (r >= 2 && line[1] == '~' && line[2] == '.') break;
                if (r >= 2 && line[1] == '~' && line[2] == 'c') { line[1] = 3; r = 1; }
                if (tio_send(&T, (int)fd, line, (size_t)r + 1)) break;
            }
        }
        sys_close((int)fd);
        return got_status ? status : 0;
    }
    for (;;) {
        int r = tio_recv(&T, &IO, rec, &len);
        if (r <= 0) break;
        if (len >= 1 && rec[0] == 'o') write_all(1, rec + 1, len - 1);
        else if (len >= 2 && rec[0] == 'e') { status = 0; for (size_t k = 1; k < len; ++k) status = status * 10 + (rec[k] - '0'); got_status = 1; }
    }
    sys_close((int)fd);
    if (!got_status) { eprintf("tether: the connection ended without an exit status\n"); return 1; }
    return status;
}
