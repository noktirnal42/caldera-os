#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/net.h"
/* Plays tools/gen_net6_script.py's conversation against the IPv6 code: every `rx` frame is fed in, every `tx` line must be exactly the next frame the stack sends. */
static UINT8 sent[64][1600]; static UINT32 sent_len[64]; static int nsent, next_read;
static int tx(void *c, const UINT8 *f, UINT32 n) { (void)c; assert(nsent < 64 && n <= 1600); memcpy(sent[nsent], f, n); sent_len[nsent++] = n; return 0; }
static UINT32 unhex(const char *s, UINT8 *o, UINT32 cap) { UINT32 n = (UINT32)strlen(s) / 2; assert(n <= cap); for (UINT32 i = 0; i < n; ++i) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[i] = (UINT8)v; } return n; }
static void hexdump(const UINT8 *p, UINT32 n) { for (UINT32 i = 0; i < n; ++i) fprintf(stderr, "%02x", p[i]); fprintf(stderr, "\n"); }
int main(int argc, char **argv) {
    assert(argc == 2); FILE *f = fopen(argv[1], "r"); assert(f);
    static caldera_net net; static const UINT8 mac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 }; caldera_net_init(&net, mac, tx, 0);
    static char line[6000]; UINT64 now = 0; int tconn = -1, lconn = -1, udp = -1, lineno = 0, rxn = 0, txn = 0;
    while (fgets(line, sizeof line, f)) {
        char *t[8]; int nt = 0; ++lineno; for (char *p = strtok(line, " \n"); p && nt < 8; p = strtok(0, " \n")) t[nt++] = p;
        if (!nt) continue;
        static UINT8 buf[1700];
        if (!strcmp(t[0], "time")) { now = strtoull(t[1], 0, 10); caldera_net_tick(&net, now); }
        else if (!strcmp(t[0], "start")) caldera_net6_start(&net, now);
        else if (!strcmp(t[0], "rx")) { UINT32 n = unhex(t[1], buf, sizeof buf); caldera_net_input(&net, buf, n, now); ++rxn; }
        else if (!strcmp(t[0], "tx")) {
            UINT32 n = unhex(t[1], buf, sizeof buf);
            if (next_read >= nsent || sent_len[next_read] != n || memcmp(sent[next_read], buf, n)) { fprintf(stderr, "line %d: expected frame\n  ", lineno); hexdump(buf, n); fprintf(stderr, "got %s\n", next_read < nsent ? "" : "nothing"); if (next_read < nsent) { fprintf(stderr, "  "); hexdump(sent[next_read], sent_len[next_read]); } return 1; }
            ++next_read; ++txn;
        }
        else if (!strcmp(t[0], "notx")) { if (next_read != nsent) { fprintf(stderr, "line %d: unexpected frame ", lineno); hexdump(sent[next_read], sent_len[next_read]); return 1; } }
        else if (!strcmp(t[0], "ping6")) { UINT8 d[16]; unhex(t[1], d, 16); (void)caldera_net6_ping(&net, d, (UINT16)atoi(t[2]), (UINT16)atoi(t[3]), (UINT32)atoi(t[4])); }
        else if (!strcmp(t[0], "pingok")) { UINT64 rtt; if (!caldera_net6_ping_result(&net, &rtt)) { fprintf(stderr, "line %d: no ping reply\n", lineno); return 1; } }
        else if (!strcmp(t[0], "pingnone")) { UINT64 rtt; if (caldera_net6_ping_result(&net, &rtt)) { fprintf(stderr, "line %d: unexpected ping reply\n", lineno); return 1; } }
        else if (!strcmp(t[0], "udpopen")) { udp = caldera_udp6_open(&net, (UINT16)atoi(t[1])); assert(udp >= 0 && caldera_udp6_open(&net, (UINT16)atoi(t[1])) == -1); }
        else if (!strcmp(t[0], "udpsend")) { UINT8 d[16], data[100]; unhex(t[1], d, 16); UINT32 n = unhex(t[3], data, sizeof data); assert(caldera_udp6_send(&net, udp, d, (UINT16)atoi(t[2]), data, n) == (int)n); }
        else if (!strcmp(t[0], "udprecv")) { UINT8 src[16], want[16], data[1300], wd[100]; UINT16 sp; int n = caldera_udp6_recv(&net, udp, data, sizeof data, src, &sp); unhex(t[1], want, 16); UINT32 wn = t[3] ? unhex(t[3], wd, sizeof wd) : 0;
            if (n != (int)wn || memcmp(src, want, 16) || sp != atoi(t[2]) || (wn && memcmp(data, wd, wn))) { fprintf(stderr, "line %d: datagram mismatch (n=%d)\n", lineno, n); return 1; } }
        else if (!strcmp(t[0], "udpnone")) { UINT8 src[16], data[1300]; UINT16 sp; if (caldera_udp6_recv(&net, udp, data, sizeof data, src, &sp) != 0) { fprintf(stderr, "line %d: unexpected datagram\n", lineno); return 1; } }
        else if (!strcmp(t[0], "tcpconnect")) { UINT8 d[16]; unhex(t[1], d, 16); tconn = caldera_tcp_connect6(&net, d, (UINT16)atoi(t[2])); assert(tconn >= 0); }
        else if (!strcmp(t[0], "tcplisten")) { lconn = caldera_tcp_listen(&net, (UINT16)atoi(t[1])); assert(lconn >= 0); }
        else if (!strcmp(t[0], "lstate")) {
            static const char *names[] = { "CLOSED", "LISTEN", "SYN_SENT", "SYN_RECEIVED", "ESTABLISHED", "FIN_WAIT_1", "FIN_WAIT_2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT" };
            const char *got = names[caldera_tcp_get_state(&net, lconn)]; if (strcmp(got, t[1])) { fprintf(stderr, "line %d: listener state %s, wanted %s\n", lineno, got, t[1]); return 1; } }
        else if (!strcmp(t[0], "lread")) { UINT8 d[200], w[200]; UINT32 wn = unhex(t[1], w, sizeof w); int n = caldera_tcp_read(&net, lconn, d, sizeof d); if (n != (int)wn || memcmp(d, w, wn)) { fprintf(stderr, "line %d: listener read %d bytes, wanted %u\n", lineno, n, wn); return 1; } }
        else if (!strcmp(t[0], "tcpstate")) {
            static const char *names[] = { "CLOSED", "LISTEN", "SYN_SENT", "SYN_RECEIVED", "ESTABLISHED", "FIN_WAIT_1", "FIN_WAIT_2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT" };
            const char *got = names[caldera_tcp_get_state(&net, tconn)]; if (strcmp(got, t[1])) { fprintf(stderr, "line %d: tcp state %s, wanted %s\n", lineno, got, t[1]); return 1; } }
        else if (!strcmp(t[0], "tcpwrite")) { UINT8 d[200]; UINT32 n = unhex(t[1], d, sizeof d); assert(caldera_tcp_write(&net, tconn, d, n) == (int)n); }
        else if (!strcmp(t[0], "tcpread")) { UINT8 d[200], w[200]; UINT32 wn = unhex(t[1], w, sizeof w); int n = caldera_tcp_read(&net, tconn, d, sizeof d); if (n != (int)wn || memcmp(d, w, wn)) { fprintf(stderr, "line %d: tcp read %d bytes, wanted %u\n", lineno, n, wn); return 1; } }
        else if (!strcmp(t[0], "tcpnone")) { UINT8 d[200]; if (caldera_tcp_read(&net, tconn, d, sizeof d) != 0) { fprintf(stderr, "line %d: unexpected tcp data\n", lineno); return 1; } }
        else if (!strcmp(t[0], "tcpclose")) caldera_tcp_close(&net, tconn);
        else if (!strcmp(t[0], "stat")) {
            UINT64 v = !strcmp(t[1], "ra_in") ? net.v6.stats.ra_in : !strcmp(t[1], "ns_in") ? net.v6.stats.ns_in : !strcmp(t[1], "na_in") ? net.v6.stats.na_in : !strcmp(t[1], "bad_checksum") ? net.v6.stats.bad_checksum : net.v6.stats.dropped;
            if (v < strtoull(t[2], 0, 10) || (!strcmp(t[2], "0") && v != 0)) { fprintf(stderr, "line %d: stat %s = %llu, wanted %s\n", lineno, t[1], (unsigned long long)v, t[2]); return 1; } }
        else { fprintf(stderr, "line %d: unknown command %s\n", lineno, t[0]); return 1; }
    }
    assert(next_read == nsent);
    /* garbage never crashes it */
    srand(4); for (int i = 0; i < 200000; ++i) { UINT8 g[200]; UINT32 n = (UINT32)(rand() % 200); for (UINT32 k = 0; k < n; ++k) g[k] = (UINT8)rand(); if (n > 14 && i % 2) { g[12] = 0x86; g[13] = 0xDD; if (n > 14) g[14] = 0x60; g[0] = i % 4 == 1 ? 0x52 : 0x33; if (g[0] == 0x52) { memcpy(g, mac, 6); } else g[1] = 0x33; } caldera_net_input(&net, g, n, now); nsent = 0; next_read = 0; }
    printf("ipv6: %d frames in and %d frames out matched the independent Python script; 200000 random frames handled\n", rxn, txn);
    return 0;
}
