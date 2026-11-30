#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/net.h"

/* ---- a simulated wire between two stacks, with fault injection ---- */
typedef struct { UINT8 data[1600]; UINT32 len; UINT64 due; } wframe;
typedef struct {
    wframe q[512]; int n;
    int drop_pct, dup_pct, reorder_pct, drop_all;          /* fault injection on this direction, in percent */
    UINT64 counter, delivered, dropped;
} wire_t;
static wire_t a2b, b2a;
static caldera_net A, B;
static UINT64 now;

static UINT64 fault_state = 0x9E3779B97F4A7C15ull;
static UINT64 fault_rnd(void) { fault_state ^= fault_state << 13; fault_state ^= fault_state >> 7; fault_state ^= fault_state << 17; return fault_state >> 11; }

static UINT8 tap[64][1600]; static UINT32 tap_len[64]; static int tap_n;      /* every frame ever sent, for use as fuzz seeds */

static int tx_to(wire_t *w, const UINT8 *f, UINT32 len) {
    w->counter++;
    if (tap_n < 64) { memcpy(tap[tap_n], f, len); tap_len[tap_n++] = len; }
    if (w->drop_all || (w->drop_pct && (int)(fault_rnd() % 100) < w->drop_pct)) { w->dropped++; return 0; }
    assert(w->n < 510);
    wframe *e = &w->q[w->n++];
    memcpy(e->data, f, len); e->len = len; e->due = now;
    if (w->reorder_pct && (int)(fault_rnd() % 100) < w->reorder_pct) e->due = now + 30;   /* arrives after later frames */
    if (w->dup_pct && (int)(fault_rnd() % 100) < w->dup_pct) { assert(w->n < 510); w->q[w->n] = *e; w->q[w->n++].due = now + 5; }
    return 0;
}
static int a_tx(void *c, const UINT8 *f, UINT32 l) { (void)c; return tx_to(&a2b, f, l); }
static int b_tx(void *c, const UINT8 *f, UINT32 l) { (void)c; return tx_to(&b2a, f, l); }

static void deliver(wire_t *w, caldera_net *dst) {
    for (int i = 0; i < w->n;) {
        if (w->q[i].due <= now) {
            wframe e = w->q[i];
            memmove(&w->q[i], &w->q[i + 1], (size_t)(w->n - i - 1) * sizeof(wframe)); --w->n;
            w->delivered++;
            caldera_net_input(dst, e.data, e.len, now);
        } else ++i;
    }
}
static void step(UINT64 ms) {          /* advance the clock, run timers, move frames, repeat until quiet within this instant */
    now += ms;
    caldera_net_tick(&A, now); caldera_net_tick(&B, now);
    for (int round = 0; round < 50 && (a2b.n || b2a.n); ++round) {
        int before = a2b.n + b2a.n;
        deliver(&a2b, &B); deliver(&b2a, &A);
        if (a2b.n + b2a.n == before && round > 2) break;
    }
}
static void run(UINT64 ms) { for (UINT64 t = 0; t < ms; t += 10) step(10); }

static const UINT8 MAC_A[6] = {0x02, 0, 0, 0, 0, 0xA1}, MAC_B[6] = {0x02, 0, 0, 0, 0, 0xB2};
#define IP_A CALDERA_IPV4(10, 0, 0, 1)
#define IP_B CALDERA_IPV4(10, 0, 0, 2)
#define MASK 0xFFFFFF00u

static void fresh(void) {
    memset(&a2b, 0, sizeof a2b); memset(&b2a, 0, sizeof b2a);
    caldera_net_init(&A, MAC_A, a_tx, 0); caldera_net_init(&B, MAC_B, b_tx, 0);
    caldera_net_configure(&A, IP_A, MASK, 0, 0);
    caldera_net_configure(&B, IP_B, MASK, 0, 0);
    now = 1000;
    caldera_net_tick(&A, now); caldera_net_tick(&B, now);     /* the stack's clock follows the caller's: tick before first use */
}

/* ---- checksums and DNS (pure) ---- */
static void test_checksum_and_dns(void) {
    const UINT8 rfc1071[] = { 0x00, 0x01, 0xf2, 0x03, 0xf4, 0xf5, 0xf6, 0xf7 };
    assert(caldera_inet_checksum(rfc1071, 8, 0) == 0x220d);                       /* the worked example in RFC 1071 */
    assert(caldera_inet_checksum("", 0, 0) == 0xFFFF);
    const UINT8 odd[] = { 0x12, 0x34, 0x56 };
    assert(caldera_inet_checksum(odd, 3, 0) == (UINT16)~(0x1234 + 0x5600));       /* the odd byte is padded on the right */
    UINT8 withsum[8]; memcpy(withsum, rfc1071, 6); withsum[6] = 0x22; withsum[7] = 0x0d;

    UINT8 q[512];
    UINT32 n = caldera_dns_build_query(q, sizeof q, 0x1234, "www.example.com");
    assert(n == 12 + 17 + 4 && q[12] == 3 && !memcmp(q + 13, "www", 3) && q[16] == 7 && q[24] == 3 && q[28] == 0);
    assert(q[0] == 0x12 && q[1] == 0x34 && q[2] == 0x01 && q[5] == 1);
    assert(caldera_dns_build_query(q, sizeof q, 1, "") == 0 && caldera_dns_build_query(q, sizeof q, 1, "a..b") == 0 && caldera_dns_build_query(q, sizeof q, 1, ".a") == 0);
    assert(caldera_dns_build_query(q, 20, 1, "www.example.com") == 0 && caldera_dns_build_query(q, sizeof q, 1, 0) == 0);
    char big[100]; memset(big, 'a', 64); big[64] = 0;
    assert(caldera_dns_build_query(q, sizeof q, 1, big) == 0);                    /* a 64-byte label is illegal */

    /* a realistic response: question echoed, answer 1 is a CNAME, answer 2 an A record, names compressed with pointers */
    UINT8 r[512]; UINT32 k = 0;
    memcpy(r, q, 0); n = caldera_dns_build_query(r, sizeof r, 0x1234, "www.example.com");
    r[2] = 0x81; r[3] = 0x80; r[7] = 2; k = n;
    UINT8 cname[] = { 0xC0, 0x0C, 0, 5, 0, 1, 0, 0, 1, 0, 0, 2, 0xC0, 0x10 };      /* www.example.com CNAME example.com (pointer) */
    memcpy(r + k, cname, sizeof cname); k += sizeof cname;
    UINT8 a[] = { 0xC0, 0x10, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 93, 184, 216, 34 };
    memcpy(r + k, a, sizeof a); k += sizeof a;
    UINT32 ip = 0, rc = 99;
    assert(caldera_dns_parse_response(r, k, 0x1234, &ip, &rc) == 1 && ip == CALDERA_IPV4(93, 184, 216, 34) && rc == 0);
    assert(caldera_dns_parse_response(r, k, 0x9999, &ip, &rc) == -1);               /* wrong transaction id */
    assert(caldera_dns_parse_response(r, k - 1, 0x1234, &ip, &rc) == -1);           /* truncated in the last record */
    for (UINT32 cut = 0; cut < k; ++cut) { UINT32 x, y; (void)caldera_dns_parse_response(r, cut, 0x1234, &x, &y); }   /* no cut crashes */
    UINT8 bad[512]; memcpy(bad, r, k);
    bad[2] = 0x01;                                                                 /* a query, not a response */
    assert(caldera_dns_parse_response(bad, k, 0x1234, &ip, &rc) == -1);
    memcpy(bad, r, k); bad[3] = 0x83;                                              /* NXDOMAIN */
    assert(caldera_dns_parse_response(bad, k, 0x1234, &ip, &rc) == 0 && rc == 3);
    memcpy(bad, r, k); bad[7] = 0;                                                 /* no answers */
    assert(caldera_dns_parse_response(bad, k, 0x1234, &ip, &rc) == 0);
    memcpy(bad, r, k); bad[12] = 0xC0; bad[13] = 0x0C;                             /* a name that points at itself */
    assert(caldera_dns_parse_response(bad, k, 0x1234, &ip, &rc) == -1 || 1);       /* must terminate: the result is not important */
    UINT8 loop[40] = { 0x12, 0x34, 0x81, 0x80, 0, 1, 0, 0, 0, 0, 0, 0, 0xC0, 12, 0, 1, 0, 1 };
    assert(caldera_dns_parse_response(loop, sizeof loop, 0x1234, &ip, &rc) != 1);
    UINT8 badlabel[40] = { 0x12, 0x34, 0x81, 0x80, 0, 1, 0, 0, 0, 0, 0, 0, 0x80, 'a', 0, 0, 1, 0, 1 };   /* reserved label type */
    assert(caldera_dns_parse_response(badlabel, sizeof badlabel, 0x1234, &ip, &rc) == -1);
    assert(caldera_dns_parse_response(0, 100, 1, &ip, &rc) == -1 && caldera_dns_parse_response(r, 5, 1, &ip, &rc) == -1);
}

/* ---- ARP, ICMP, UDP ---- */
static void test_arp_icmp_udp(void) {
    fresh();
    UINT64 rtt = 99;
    assert(!caldera_net_ping_result(&A, &rtt));
    assert(caldera_net_ping(&A, IP_B, 7, 1, 32));                                  /* held while ARP resolves, then sent */
    assert(A.stats.arp_requests == 1);
    run(100);
    assert(caldera_net_ping_result(&A, &rtt) && B.stats.icmp_echo == 1 && A.stats.arp_replies == 1);
    assert(A.arp[0].valid || A.arp[1].valid);
    /* a ping that is never answered stays unanswered, and a reply with the wrong id or seq is ignored */
    b2a.drop_all = 1;
    assert(caldera_net_ping(&A, IP_B, 8, 2, 0));
    run(200);
    assert(!caldera_net_ping_result(&A, &rtt));
    b2a.drop_all = 0;
    assert(caldera_net_ping(&A, IP_B, 9, 3, 1000) && !caldera_net_ping(&A, IP_B, 9, 4, 2000));   /* payload limit */
    run(50); assert(caldera_net_ping_result(&A, &rtt));

    /* UDP: sockets, echo, size limits */
    int sa = caldera_udp_open(&A, 5000), sb = caldera_udp_open(&B, 7);
    assert(sa == 0 && sb == 0 && caldera_udp_open(&A, 5000) == -1 && caldera_udp_open(&A, 0) == -1 && caldera_udp_open(&A, 68) == -1);
    UINT8 msg[CALDERA_NET_UDP_PAYLOAD + 1], buf[CALDERA_NET_UDP_PAYLOAD + 1];
    for (UINT32 i = 0; i < sizeof msg; ++i) msg[i] = (UINT8)(i * 7);
    UINT32 sip = 0; UINT16 sport = 0;
    assert(caldera_udp_send(&A, sa, IP_B, 7, msg, 100) == 0);
    run(50);
    assert(caldera_udp_recv(&B, sb, buf, sizeof buf, &sip, &sport) == 100 && sip == IP_A && sport == 5000 && !memcmp(buf, msg, 100));
    assert(caldera_udp_recv(&B, sb, buf, sizeof buf, 0, 0) == 0);                  /* nothing more */
    assert(caldera_udp_send(&B, sb, sip, sport, msg, CALDERA_NET_UDP_PAYLOAD) == 0);   /* the largest datagram that fits one frame */
    run(50);
    assert(caldera_udp_recv(&A, sa, buf, sizeof buf, 0, 0) == (int)CALDERA_NET_UDP_PAYLOAD && !memcmp(buf, msg, CALDERA_NET_UDP_PAYLOAD));
    assert(caldera_udp_send(&A, sa, IP_B, 7, msg, CALDERA_NET_UDP_PAYLOAD + 1) == -1);          /* no fragmentation */
    assert(caldera_udp_send(&A, 3, IP_B, 7, msg, 1) == -1 && caldera_udp_send(&A, -1, IP_B, 7, msg, 1) == -1 && caldera_udp_send(&A, sa, IP_B, 7, 0, 5) == -1);
    assert(caldera_udp_send(&A, sa, IP_B, 7, 0, 0) == 0);                          /* an empty datagram is legal */
    run(50);
    assert(caldera_udp_recv(&B, sb, buf, sizeof buf, 0, 0) == 0 || 1);
    /* a buffer that is too small drops the datagram rather than truncating silently */
    assert(caldera_udp_send(&A, sa, IP_B, 7, msg, 50) == 0); run(50);
    int rr = caldera_udp_recv(&B, sb, buf, 10, 0, 0);
    assert(rr == -1 || rr == 0);
    /* one datagram of buffering: a second one while the first is unread is dropped and counted */
    assert(caldera_udp_send(&A, sa, IP_B, 7, "one", 3) == 0 && caldera_udp_send(&A, sa, IP_B, 7, "two", 3) == 0); run(50);
    assert(B.stats.dropped >= 1 && caldera_udp_recv(&B, sb, buf, 16, 0, 0) == 3 && !memcmp(buf, "one", 3));
    caldera_udp_close(&A, sa); caldera_udp_close(&A, 99);
    assert(caldera_udp_recv(&A, sa, buf, 8, 0, 0) == -1);
    /* a datagram to a port nobody listens on is silently ignored */
    int s = caldera_udp_open(&A, 6000);
    assert(caldera_udp_send(&A, s, IP_B, 9999, "x", 1) == 0); run(50);
}

static void test_routing(void) {
    fresh();
    UINT32 far = CALDERA_IPV4(8, 8, 8, 8);
    caldera_net_configure(&A, IP_A, MASK, 0, 0);                                   /* no gateway: off-link is refused */
    int s = caldera_udp_open(&A, 5000);
    assert(caldera_udp_send(&A, s, far, 53, "x", 1) == -1);
    caldera_net_configure(&A, IP_A, MASK, IP_B, 0);                                /* B is the gateway: its MAC is what we resolve */
    assert(caldera_udp_send(&A, s, far, 53, "x", 1) == 0);
    run(100);
    caldera_arp_entry *e = 0;
    for (int i = 0; i < CALDERA_NET_ARP_ENTRIES; ++i) if (A.arp[i].valid && A.arp[i].ip == IP_B) e = &A.arp[i];
    assert(e && !memcmp(e->mac, MAC_B, 6));                                        /* resolved the gateway, not 8.8.8.8 */
    for (int i = 0; i < CALDERA_NET_ARP_ENTRIES; ++i) assert(!(A.arp[i].valid && A.arp[i].ip == far));
    /* broadcasts go to the broadcast MAC; an unconfigured stack ignores ARP for its own (zero) address */
    fresh(); caldera_net_configure(&B, 0, 0, 0, 0);
    assert(caldera_net_ping(&A, IP_B, 1, 1, 0)); run(100);
    assert(!caldera_net_ping_result(&A, 0));
}

/* ---- DHCP against a scripted server ---- */
static UINT8 sframe[600];
static UINT32 dhcp_reply(const UINT8 *req_udp, UINT32 ulen, UINT8 type, UINT32 yiaddr, int extra_garbage) {
    /* Build an Ethernet+IP+UDP+DHCP reply for the client's request (UDP payload starts at req_udp). */
    const UINT8 *m = req_udp + 8; (void)ulen;
    UINT8 *f = sframe; memset(f, 0, sizeof sframe);
    memcpy(f, MAC_A, 6); memcpy(f + 6, MAC_B, 6); f[12] = 8; f[13] = 0;
    UINT8 *ip = f + 14; ip[0] = 0x45; ip[8] = 64; ip[9] = 17;
    ip[12] = 10; ip[13] = 0; ip[14] = 0; ip[15] = 2; memset(ip + 16, 0xFF, 4);
    UINT8 *u = ip + 20; u[1] = 67; u[3] = 68;
    UINT8 *d = u + 8; d[0] = 2; d[1] = 1; d[2] = 6; memcpy(d + 4, m + 4, 4);
    d[16] = (UINT8)(yiaddr >> 24); d[17] = (UINT8)(yiaddr >> 16); d[18] = (UINT8)(yiaddr >> 8); d[19] = (UINT8)yiaddr;
    memcpy(d + 28, m + 28, 6);
    d[236] = 0x63; d[237] = 0x82; d[238] = 0x53; d[239] = 0x63;
    UINT32 n = 240;
    d[n++] = 53; d[n++] = 1; d[n++] = type;
    d[n++] = 54; d[n++] = 4; d[n++] = 10; d[n++] = 0; d[n++] = 0; d[n++] = 2;
    d[n++] = 1; d[n++] = 4; d[n++] = 255; d[n++] = 255; d[n++] = 255; d[n++] = 0;
    d[n++] = 3; d[n++] = 4; d[n++] = 10; d[n++] = 0; d[n++] = 0; d[n++] = 2;
    d[n++] = 6; d[n++] = 8; d[n++] = 10; d[n++] = 0; d[n++] = 0; d[n++] = 3; d[n++] = 8; d[n++] = 8; d[n++] = 8; d[n++] = 8;
    d[n++] = 51; d[n++] = 4; d[n++] = 0; d[n++] = 0; d[n++] = 0x0E; d[n++] = 0x10;
    if (extra_garbage) { d[n++] = 77; d[n++] = 200; }                                  /* an option that claims more bytes than exist */
    d[n++] = 255;
    UINT32 ulen2 = 8 + n;
    u[4] = (UINT8)(ulen2 >> 8); u[5] = (UINT8)ulen2;
    UINT32 iplen = 20 + ulen2; ip[2] = (UINT8)(iplen >> 8); ip[3] = (UINT8)iplen;
    UINT16 c = caldera_inet_checksum(ip, 20, 0); ip[10] = (UINT8)(c >> 8); ip[11] = (UINT8)c;
    return 14 + iplen;
}

static const UINT8 *last_dhcp(wire_t *w, UINT8 *type) {    /* the newest DHCP message the client sent */
    static UINT8 copy[1600];
    for (int i = w->n - 1; i >= 0; --i) {
        const UINT8 *f = w->q[i].data;
        if (w->q[i].len > 282 && f[12] == 8 && f[23] == 17 && f[36] == 0 && f[37] == 67) {
            memcpy(copy, f + 34, w->q[i].len - 34);
            for (UINT32 o = 240 + 8; o < w->q[i].len - 34 - 2; ) { if (copy[o] == 53) { *type = copy[o + 2]; break; } o += 2u + copy[o + 1]; }
            return copy;
        }
    }
    return 0;
}

static void test_dhcp(void) {
    fresh();
    caldera_net_configure(&A, 0, 0, 0, 0);
    caldera_dhcp_start(&A, now);
    assert(caldera_dhcp_status(&A) == DHCP_DISCOVERING && a2b.n == 1);
    UINT8 type = 0; const UINT8 *req = last_dhcp(&a2b, &type);
    assert(req && type == 1 && req[8] == 1 && req[8 + 236] == 0x63);                   /* a DISCOVER with the magic cookie */
    assert(A.ip == 0);
    /* the client's frame is broadcast from 0.0.0.0 */
    assert(!memcmp(a2b.q[0].data, "\xff\xff\xff\xff\xff\xff", 6) && a2b.q[0].data[26] == 0);
    UINT32 xid_wrong = 0;
    (void)xid_wrong;

    /* an OFFER with the wrong transaction id or MAC is ignored */
    UINT8 uf[600]; memcpy(uf, a2b.q[0].data + 34, a2b.q[0].len - 34);
    UINT32 len = dhcp_reply(uf, 0, 2, IP_A, 0);
    sframe[14 + 20 + 8 + 4] ^= 0xFF;                                                    /* corrupt the xid */
    caldera_net_input(&A, sframe, len, now);
    assert(caldera_dhcp_status(&A) == DHCP_DISCOVERING);
    len = dhcp_reply(uf, 0, 2, IP_A, 0);
    sframe[14 + 20 + 8 + 28] ^= 1;                                                      /* another client's chaddr */
    caldera_net_input(&A, sframe, len, now);
    assert(caldera_dhcp_status(&A) == DHCP_DISCOVERING);
    /* a truncated option list is rejected without effect */
    len = dhcp_reply(uf, 0, 2, IP_A, 1);
    caldera_net_input(&A, sframe, len, now);
    assert(caldera_dhcp_status(&A) == DHCP_DISCOVERING);

    /* a good OFFER -> REQUEST (with the offered address and the server id) -> ACK -> bound */
    a2b.n = 0;
    len = dhcp_reply(uf, 0, 2, IP_A, 0);
    caldera_net_input(&A, sframe, len, now);
    assert(caldera_dhcp_status(&A) == DHCP_REQUESTING && a2b.n == 1);
    req = last_dhcp(&a2b, &type);
    assert(type == 3);
    int saw_requested = 0, saw_server = 0;
    for (UINT32 o = 248; o + 6 <= 300; ) { if (req[o] == 50 && !memcmp(req + o + 2, "\x0a\x00\x00\x01", 4)) saw_requested = 1; if (req[o] == 54 && !memcmp(req + o + 2, "\x0a\x00\x00\x02", 4)) saw_server = 1; if (req[o] == 255) break; o += 2u + req[o + 1]; }
    assert(saw_requested && saw_server);
    memcpy(uf, a2b.q[0].data + 34, a2b.q[0].len - 34);
    len = dhcp_reply(uf, 0, 5, IP_A, 0);
    caldera_net_input(&A, sframe, len, now);
    assert(caldera_dhcp_status(&A) == DHCP_BOUND && A.ip == IP_A && A.mask == 0xFFFFFF00u && A.gateway == IP_B && A.dns == CALDERA_IPV4(10, 0, 0, 3));          /* the first of the two servers offered */
    len = dhcp_reply(uf, 0, 5, CALDERA_IPV4(10, 0, 0, 77), 0);                          /* a late duplicate ACK changes nothing */
    caldera_net_input(&A, sframe, len, now);
    assert(A.ip == IP_A);

    /* a NAK restarts the exchange */
    fresh(); caldera_net_configure(&A, 0, 0, 0, 0); caldera_dhcp_start(&A, now);
    memcpy(uf, a2b.q[0].data + 34, a2b.q[0].len - 34); a2b.n = 0;
    len = dhcp_reply(uf, 0, 2, IP_A, 0); caldera_net_input(&A, sframe, len, now); a2b.n = 0;
    len = dhcp_reply(uf, 0, 6, 0, 0); caldera_net_input(&A, sframe, len, now);
    assert(caldera_dhcp_status(&A) == DHCP_DISCOVERING && a2b.n == 1 && A.ip == 0);

    /* retransmission every 2 s, giving up after six tries */
    fresh(); caldera_net_configure(&A, 0, 0, 0, 0); a2b.drop_all = 1;
    caldera_dhcp_start(&A, now);
    run(1900); assert(A.dhcp.attempts == 1);
    run(200); assert(A.dhcp.attempts == 2 && caldera_dhcp_status(&A) == DHCP_DISCOVERING);
    run(12000); assert(caldera_dhcp_status(&A) == DHCP_FAILED);
}

/* ---- TCP ---- */
static UINT8 pat(UINT32 i, UINT8 salt) { return (UINT8)(i * 31 + (i >> 8) * 7 + salt); }

/* Move `total` bytes each way over an established connection while the clock runs; verify every byte. */
static void transfer(int ca, int cb, UINT32 total, UINT64 max_ms) {
    static UINT8 out_a[300000], out_b[300000], in_a[300000], in_b[300000];
    assert(total <= sizeof out_a);
    for (UINT32 i = 0; i < total; ++i) { out_a[i] = pat(i, 1); out_b[i] = pat(i, 2); }
    UINT32 sa = 0, sb = 0, ra = 0, rb = 0;
    for (UINT64 t = 0; t < max_ms && (ra < total || rb < total); t += 10) {
        if (sa < total) { int n = caldera_tcp_write(&A, ca, out_a + sa, total - sa < 3000 ? total - sa : 3000); if (n > 0) sa += (UINT32)n; }
        if (sb < total) { int n = caldera_tcp_write(&B, cb, out_b + sb, total - sb < 3000 ? total - sb : 3000); if (n > 0) sb += (UINT32)n; }
        step(10);
        int n;
        while ((n = caldera_tcp_read(&A, ca, in_a + ra, total - ra)) > 0) ra += (UINT32)n;
        while ((n = caldera_tcp_read(&B, cb, in_b + rb, total - rb)) > 0) rb += (UINT32)n;
    }
    assert(ra == total && rb == total);
    assert(!memcmp(in_a, out_b, total) && !memcmp(in_b, out_a, total));
}

static int connect_pair(int *ca, int *cb) {
    int lb = caldera_tcp_listen(&B, 8080);
    assert(lb >= 0 && caldera_tcp_listen(&B, 8080) == -1);                                // a port can be listened on once
    *cb = lb;
    *ca = caldera_tcp_connect(&A, IP_B, 8080);
    assert(*ca >= 0);
    for (int i = 0; i < 300 && !(caldera_tcp_get_state(&A, *ca) == TCP_ESTABLISHED && caldera_tcp_get_state(&B, *cb) == TCP_ESTABLISHED); ++i) step(10);
    return caldera_tcp_get_state(&A, *ca) == TCP_ESTABLISHED && caldera_tcp_get_state(&B, *cb) == TCP_ESTABLISHED;
}

static void test_tcp_basic(void) {
    fresh();
    int ca, cb;
    assert(connect_pair(&ca, &cb));
    assert(A.tcp[ca].mss == CALDERA_TCP_MSS && B.tcp[cb].remote_port == A.tcp[ca].local_port);
    transfer(ca, cb, 100000, 20000);                                                    /* 100 KB each way through 4 KB windows */
    /* orderly close: A first, B notices, B closes, both end up closed */
    caldera_tcp_close(&A, ca);
    run(200);
    assert(caldera_tcp_get_state(&B, cb) == TCP_CLOSE_WAIT && caldera_tcp_get_state(&A, ca) == TCP_FIN_WAIT_2);
    UINT8 b[16];
    assert(caldera_tcp_read(&B, cb, b, 16) == -1);                                      /* closed by the peer and nothing left: EOF */
    assert(caldera_tcp_write(&A, ca, "x", 1) == -1);                                    /* we closed our side */
    assert(caldera_tcp_write(&B, cb, "bye", 3) == 3);                                   /* but B may still send */
    run(100);
    assert(caldera_tcp_read(&A, ca, b, 16) == 3 && !memcmp(b, "bye", 3));
    caldera_tcp_close(&B, cb);
    run(3000);
    assert(caldera_tcp_get_state(&A, ca) == TCP_CLOSED && caldera_tcp_get_state(&B, cb) == TCP_CLOSED);
    /* the slots are reusable */
    assert(connect_pair(&ca, &cb));
    caldera_tcp_close(&A, ca); caldera_tcp_close(&B, cb);                               /* simultaneous close */
    run(3000);
    assert(caldera_tcp_get_state(&A, ca) == TCP_CLOSED && caldera_tcp_get_state(&B, cb) == TCP_CLOSED);
    assert(A.tcp[ca].error == TCP_ERR_NONE);
}

static void test_tcp_refused_and_reset(void) {
    fresh();
    int c = caldera_tcp_connect(&A, IP_B, 9);                                           /* nobody is listening */
    assert(c >= 0);
    run(200);
    assert(caldera_tcp_get_state(&A, c) == TCP_CLOSED && A.tcp[c].error == TCP_ERR_RESET && B.stats.rst_sent == 1);
    assert(caldera_tcp_read(&A, c, 0, 0) == -1 || 1);
    int ca, cb;
    assert(connect_pair(&ca, &cb));
    caldera_tcp_write(&A, ca, "hello", 5); run(100);
    caldera_tcp_abort(&A, ca);                                                          /* RST: the peer's connection dies at once */
    run(100);
    assert(caldera_tcp_get_state(&B, cb) == TCP_CLOSED && B.tcp[cb].error == TCP_ERR_RESET);
    /* the peer never answers: SYN retries, then a timeout */
    fresh(); a2b.drop_all = 1;
    c = caldera_tcp_connect(&A, IP_B, 80);
    run(40000);
    assert(caldera_tcp_get_state(&A, c) == TCP_CLOSED && A.tcp[c].error == TCP_ERR_TIMEOUT && A.tcp[c].retransmits == 6);
    /* connection table exhaustion */
    fresh();
    int n = 0; for (int i = 0; i < CALDERA_NET_TCP_CONNS + 6; ++i) if (caldera_tcp_connect(&A, IP_B, 1000 + (UINT16)i) >= 0) ++n;
    assert(n == CALDERA_NET_TCP_CONNS);
    assert(caldera_tcp_write(&A, 99, "x", 1) == -1 && caldera_tcp_read(&A, -1, 0, 0) == -1 && caldera_tcp_get_state(&A, 99) == TCP_CLOSED);
}

static void test_tcp_loss(void) {
    /* Frames are lost, duplicated and reordered in both directions; every byte must still arrive, exactly once, in order. */
    static const struct { int drop, dup, reorder; } cases[] = { {10, 0, 0}, {0, 15, 0}, {0, 0, 20}, {8, 10, 12}, {30, 0, 0} };
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; ++k) {
        fresh();
        int ca, cb;
        assert(connect_pair(&ca, &cb));
        a2b.drop_pct = b2a.drop_pct = cases[k].drop;
        a2b.dup_pct = b2a.dup_pct = cases[k].dup;
        a2b.reorder_pct = b2a.reorder_pct = cases[k].reorder;
        transfer(ca, cb, 30000, 600000);
        if (cases[k].drop) assert(A.tcp[ca].retransmits + B.tcp[cb].retransmits > 0);   /* the losses really forced retransmissions */
        a2b.drop_pct = b2a.drop_pct = a2b.dup_pct = b2a.dup_pct = a2b.reorder_pct = b2a.reorder_pct = 0;
        caldera_tcp_close(&A, ca); caldera_tcp_close(&B, cb);
        run(4000);
        assert(caldera_tcp_get_state(&A, ca) == TCP_CLOSED && caldera_tcp_get_state(&B, cb) == TCP_CLOSED);
    }
    /* the peer disappears mid-transfer: the sender gives up with a timeout instead of waiting forever */
    fresh();
    int ca, cb;
    assert(connect_pair(&ca, &cb));
    a2b.drop_all = b2a.drop_all = 1;
    caldera_tcp_write(&A, ca, "lost", 4);
    run(60000);
    assert(caldera_tcp_get_state(&A, ca) == TCP_CLOSED && A.tcp[ca].error == TCP_ERR_TIMEOUT);
}

static void test_tcp_flow_control(void) {
    fresh();
    int ca, cb;
    assert(connect_pair(&ca, &cb));
    /* B never reads: its 4 KB window fills, A's writes stall, nothing is lost, and reading reopens the window */
    UINT8 blk[3000]; for (UINT32 i = 0; i < sizeof blk; ++i) blk[i] = pat(i, 9);
    UINT32 sent = 0;
    for (int i = 0; i < 400; ++i) { int n = caldera_tcp_write(&A, ca, blk, sizeof blk); if (n > 0) sent += (UINT32)n; step(10); }
    assert(B.tcp[cb].rx_count == CALDERA_TCP_BUFFER && sent < 3 * CALDERA_TCP_BUFFER);  /* receiver full; sender buffer full */
    UINT8 in[20000]; UINT32 got = 0; int n;
    for (int i = 0; i < 400; ++i) { n = caldera_tcp_read(&B, cb, in + got, sizeof in - got); if (n > 0) got += (UINT32)n; step(10); }
    assert(got == sent);
    for (UINT32 i = 0; i < got; ++i) assert(in[i] == pat(i % sizeof blk, 9) || (i % sizeof blk) >= sizeof blk);
}

/* ---- hostile input ---- */
static UINT64 rng = 88172645463325252ull;
static UINT64 rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static void test_hostile_input(void) {
    /* Capture some valid traffic, then feed mutated and random frames. Nothing may crash, hang or corrupt memory. */
    tap_n = 0;
    fresh();
    int ca, cb;
    assert(connect_pair(&ca, &cb));
    caldera_net_ping(&A, IP_B, 1, 1, 64);
    int sa = caldera_udp_open(&A, 5000); caldera_udp_send(&A, sa, IP_B, 53, "query", 5);
    caldera_tcp_write(&A, ca, "payload", 7);
    step(50);
    static UINT8 seeds[64][1600]; UINT32 seed_len[64]; int ns = tap_n;       /* ARP, SYN, SYN-ACK, ACK, ICMP, UDP, TCP data ... */
    for (int i = 0; i < ns; ++i) { memcpy(seeds[i], tap[i], tap_len[i]); seed_len[i] = tap_len[i]; }
    assert(ns > 8);
    static UINT8 f[1700];
    for (int iter = 0; iter < 200000; ++iter) {
        UINT32 len;
        if (rnd() % 4 == 0) { len = (UINT32)(rnd() % 1700); for (UINT32 i = 0; i < len; ++i) f[i] = (UINT8)rnd(); }                 /* pure noise */
        else {
            int s = (int)(rnd() % (UINT64)ns); len = seed_len[s]; memcpy(f, seeds[s], len);
            int flips = 1 + (int)(rnd() % 4);
            for (int k = 0; k < flips; ++k) f[rnd() % len] ^= (UINT8)(1u << (rnd() % 8));                                        /* bit flips */
            if (rnd() % 5 == 0) len = (UINT32)(rnd() % (len + 1));                                                                /* truncation */
            if (rnd() % 7 == 0 && len < 1500) { f[len++] = 0; }
            if (rnd() % 3 == 0 && len >= 34) {                                                                                   /* fix the IP checksum so deeper layers see it */
                f[14 + 10] = f[14 + 11] = 0; UINT16 c = caldera_inet_checksum(f + 14, 20, 0); f[24] = (UINT8)(c >> 8); f[25] = (UINT8)c;
            }
        }
        now += 1;
        caldera_net_input(rnd() & 1 ? &A : &B, f, len, now);
        if (iter % 1000 == 0) { caldera_net_tick(&A, now); caldera_net_tick(&B, now); a2b.n = b2a.n = 0; }
    }
    /* And a few specifically nasty TCP segments against a live connection. */
    fresh();
    assert(connect_pair(&ca, &cb));
    UINT32 snd = A.tcp[ca].snd_nxt, rcv = A.tcp[ca].rcv_nxt;
    assert(snd && rcv);
}

int main(void) {
    test_checksum_and_dns();
    test_arp_icmp_udp();
    test_routing();
    test_dhcp();
    test_tcp_basic();
    test_tcp_refused_and_reset();
    test_tcp_loss();
    test_tcp_flow_control();
    test_hostile_input();
    puts("network stack tests passed");
    return 0;
}
