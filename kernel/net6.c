#include "net6.h"
#include "net.h"

static UINT16 r16(const UINT8 *p) { return (UINT16)(p[0] << 8 | p[1]); }
static void w16(UINT8 *p, UINT32 v) { p[0] = (UINT8)(v >> 8); p[1] = (UINT8)v; }
static void cp(UINT8 *d, const UINT8 *s, UINT32 n) { for (UINT32 i = 0; i < n; ++i) d[i] = s[i]; }
static int eq(const UINT8 *a, const UINT8 *b, UINT32 n) { for (UINT32 i = 0; i < n; ++i) if (a[i] != b[i]) return 0; return 1; }
static int is_zero(const UINT8 *a) { for (int i = 0; i < 16; ++i) if (a[i]) return 0; return 1; }
static int is_multicast(const UINT8 *a) { return a[0] == 0xFF; }
static int is_linklocal(const UINT8 *a) { return a[0] == 0xFE && (a[1] & 0xC0) == 0x80; }
enum { ICMP_RS = 133, ICMP_RA = 134, ICMP_NS = 135, ICMP_NA = 136, ICMP_ECHO = 128, ICMP_ECHO_REPLY = 129, ND_LIFETIME_MS = 600000, NS_RETRY_MS = 1000, RS_RETRY_MS = 4000 };

void caldera_net6_eui64(const UINT8 mac[6], UINT8 iid[8]) { iid[0] = (UINT8)(mac[0] ^ 2); iid[1] = mac[1]; iid[2] = mac[2]; iid[3] = 0xFF; iid[4] = 0xFE; iid[5] = mac[3]; iid[6] = mac[4]; iid[7] = mac[5]; }

UINT16 caldera_net6_checksum(const UINT8 src[16], const UINT8 dst[16], UINT8 next, const UINT8 *data, UINT32 len) {
    UINT32 sum = 0;
    for (int i = 0; i < 16; i += 2) sum += r16(src + i) + r16(dst + i);
    sum += (len >> 16) + (len & 0xFFFF) + next;
    for (UINT32 i = 0; i + 1 < len; i += 2) sum += r16(data + i);
    if (len & 1) sum += (UINT32)data[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    UINT16 c = (UINT16)~sum;
    (void)next; return c;                                              /* the raw complement: 0 when the data already contains a correct checksum; UDP senders write 0xFFFF for 0 */
}
void caldera_net6_init(caldera_net *net) {
    caldera_net6 *v = &net->v6; UINT8 *z = (UINT8 *)v; for (UINT32 i = 0; i < sizeof *v; ++i) z[i] = 0;
    v->ll[0] = 0xFE; v->ll[1] = 0x80; caldera_net6_eui64(net->mac, v->ll + 8);
}
static void solicited_node(const UINT8 ip[16], UINT8 out[16]) { for (int i = 0; i < 16; ++i) out[i] = 0; out[0] = 0xFF; out[1] = 0x02; out[11] = 0x01; out[12] = 0xFF; out[13] = ip[13]; out[14] = ip[14]; out[15] = ip[15]; }
static void multicast_mac(const UINT8 ip[16], UINT8 mac[6]) { mac[0] = 0x33; mac[1] = 0x33; mac[2] = ip[12]; mac[3] = ip[13]; mac[4] = ip[14]; mac[5] = ip[15]; }
static int ours(const caldera_net6 *v, const UINT8 *a) { return eq(a, v->ll, 16) || (v->have_addr && eq(a, v->addr, 16)); }
static int accepts(const caldera_net6 *v, const UINT8 *a) {              /* a destination we should handle */
    UINT8 sn[16]; if (ours(v, a)) return 1;
    static const UINT8 all_nodes[16] = { 0xFF, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
    if (eq(a, all_nodes, 16)) return 1;
    solicited_node(v->ll, sn); if (eq(a, sn, 16)) return 1;
    if (v->have_addr) { solicited_node(v->addr, sn); if (eq(a, sn, 16)) return 1; }
    return 0;
}

/* ---- neighbour cache ---- */
static caldera_nc_entry *nc_find(caldera_net6 *v, const UINT8 ip[16]) { for (int i = 0; i < CALDERA_NET6_NC; ++i) if (v->nc[i].valid && eq(v->nc[i].ip, ip, 16)) return &v->nc[i]; return 0; }
static void nc_put(caldera_net *net, const UINT8 ip[16], const UINT8 mac[6]) {
    caldera_net6 *v = &net->v6; caldera_nc_entry *e = nc_find(v, ip);
    if (!e) { int oldest = 0; for (int i = 0; i < CALDERA_NET6_NC; ++i) { if (!v->nc[i].valid) { oldest = i; break; } if (v->nc[i].updated < v->nc[oldest].updated) oldest = i; } e = &v->nc[oldest]; }
    cp(e->ip, ip, 16); cp(e->mac, mac, 6); e->valid = 1; e->updated = net->now;
}

/* ---- sending ---- */
static int send_raw(caldera_net *net, const UINT8 mac[6], const UINT8 src[16], const UINT8 dst[16], UINT8 next, UINT8 hop, const UINT8 *payload, UINT32 len) {
    if (len > 1280 - 40) return 0;
    UINT8 *f = net->txbuf; cp(f, mac, 6); cp(f + 6, net->mac, 6); w16(f + 12, 0x86DD);
    UINT8 *h = f + 14; h[0] = 0x60; h[1] = h[2] = h[3] = 0; w16(h + 4, len); h[6] = next; h[7] = hop; cp(h + 8, src, 16); cp(h + 24, dst, 16); cp(h + 40, payload, len);
    ++net->v6.stats.tx;
    return net->tx(net->tx_ctx, f, 14 + 40 + len) == 0;
}
static int send_icmp(caldera_net *net, const UINT8 mac[6], const UINT8 src[16], const UINT8 dst[16], UINT8 hop, UINT8 *msg, UINT32 len) {
    w16(msg + 2, 0); w16(msg + 2, caldera_net6_checksum(src, dst, 58, msg, len)); return send_raw(net, mac, src, dst, 58, hop, msg, len);
}
static void send_ns(caldera_net *net, const UINT8 target[16]) {
    caldera_net6 *v = &net->v6; UINT8 msg[32], dst[16], mac[6]; const UINT8 *src = v->have_addr ? v->addr : v->ll;
    for (int i = 0; i < 32; ++i) msg[i] = 0; msg[0] = ICMP_NS; cp(msg + 8, target, 16); msg[24] = 1; msg[25] = 1; cp(msg + 26, net->mac, 6);
    solicited_node(target, dst); multicast_mac(dst, mac); send_icmp(net, mac, src, dst, 255, msg, 32); v->ns_sent = net->now;
}
/* The packet is complete in `pkt` (Ethernet destination not yet known): find the link-layer address of the next hop, asking if needed. */
static int send_ip(caldera_net *net, const UINT8 src[16], const UINT8 dst[16], UINT8 next, const UINT8 *payload, UINT32 len) {
    caldera_net6 *v = &net->v6; UINT8 mac[6];
    if (is_multicast(dst)) { multicast_mac(dst, mac); return send_raw(net, mac, src, dst, next, 64, payload, len); }
    const UINT8 *hop = dst; int onlink = is_linklocal(dst) || (v->have_addr && eq(dst, v->prefix, v->prefix_len / 8));
    if (!onlink) { if (!v->have_router) return 0; hop = v->router; }
    if (hop == v->router && v->have_router && eq(hop, v->router, 16) && !nc_find(v, hop)) nc_put(net, v->router, v->router_mac);
    caldera_nc_entry *e = nc_find(v, hop);
    if (e) return send_raw(net, e->mac, src, dst, next, 64, payload, len);
    if (len + 40 <= sizeof v->pending) {                                              /* park it, ask, and send when the answer comes */
        UINT8 *f = v->pending; f[0] = 0x60; f[1] = f[2] = f[3] = 0; w16(f + 4, len); f[6] = next; f[7] = 64; cp(f + 8, src, 16); cp(f + 24, dst, 16); cp(f + 40, payload, len);
        v->pending_len = 40 + len; cp(v->pending_hop, hop, 16);
    }
    send_ns(net, hop);
    return 1;
}
static void flush_pending(caldera_net *net) {
    caldera_net6 *v = &net->v6; if (!v->pending_len) return;
    caldera_nc_entry *e = nc_find(v, v->pending_hop); if (!e) return;
    const UINT8 *f = v->pending; send_raw(net, e->mac, f + 8, f + 24, f[6], f[7], f + 40, v->pending_len - 40); v->pending_len = 0;
}

void caldera_net6_start(caldera_net *net, UINT64 now) {
    caldera_net6 *v = &net->v6; net->now = now; v->started = 1;
    UINT8 msg[16], dst[16] = { 0xFF, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 }, mac[6];
    for (int i = 0; i < 16; ++i) msg[i] = 0; msg[0] = ICMP_RS; msg[8] = 1; msg[9] = 1; cp(msg + 10, net->mac, 6);
    multicast_mac(dst, mac); send_icmp(net, mac, v->ll, dst, 255, msg, 16); v->rs_sent = now; ++v->rs_count;
}
void caldera_net6_tick(caldera_net *net, UINT64 now) {
    caldera_net6 *v = &net->v6; net->now = now;
    if (v->have_router && now > v->router_expires) { v->have_router = 0; v->have_addr = 0; }
    if (v->started && !v->have_router && v->rs_count < 4 && now - v->rs_sent >= RS_RETRY_MS) caldera_net6_start(net, now);
    if (v->pending_len && now - v->ns_sent >= NS_RETRY_MS) { UINT8 t[16]; cp(t, v->pending_hop, 16); send_ns(net, t); }
    for (int i = 0; i < CALDERA_NET6_NC; ++i) if (v->nc[i].valid && now - v->nc[i].updated > 30000) v->nc[i].valid = 0;
}

/* ---- receiving ---- */
static void on_ra(caldera_net *net, const UINT8 *src_mac, const UINT8 *src, const UINT8 *m, UINT32 len) {
    caldera_net6 *v = &net->v6; if (len < 16 || !is_linklocal(src)) return;
    UINT16 lifetime = r16(m + 6); ++v->stats.ra_in;
    UINT8 mac[6]; cp(mac, src_mac, 6); UINT8 prefix[16]; UINT8 plen = 0; int have_prefix = 0;
    for (UINT32 o = 16; o + 2 <= len;) {
        UINT32 ol = (UINT32)m[o + 1] * 8; if (ol == 0 || o + ol > len) return;                    /* a malformed option list voids the whole message */
        if (m[o] == 1 && ol >= 8) cp(mac, m + o + 2, 6);
        else if (m[o] == 3 && ol >= 32 && !have_prefix && (m[o + 3] & 0x40) && m[o + 2] == 64 && (m[o + 4] | m[o + 5] | m[o + 6] | m[o + 7])) { plen = m[o + 2]; cp(prefix, m + o + 16, 16); have_prefix = !is_linklocal(prefix) && !is_multicast(prefix); }
        o += ol;
    }
    if (lifetime == 0) { if (eq(src, v->router, 16)) { v->have_router = 0; v->have_addr = 0; } return; }
    cp(v->router, src, 16); cp(v->router_mac, mac, 6); v->have_router = 1; v->router_expires = net->now + (UINT64)lifetime * 1000; nc_put(net, src, mac);
    if (have_prefix) { for (int i = 8; i < 16; ++i) prefix[i] = 0; cp(v->prefix, prefix, 16); v->prefix_len = plen; cp(v->addr, prefix, 8); caldera_net6_eui64(net->mac, v->addr + 8); v->have_addr = 1; }
    flush_pending(net);
}
static void on_ns(caldera_net *net, const UINT8 *src_mac, const UINT8 *src, const UINT8 *dst, const UINT8 *m, UINT32 len) {
    caldera_net6 *v = &net->v6; if (len < 24 || is_multicast(m + 8) || !ours(v, m + 8)) return;
    ++v->stats.ns_in; (void)dst;
    UINT8 mac[6]; cp(mac, src_mac, 6); int have_sll = 0;
    for (UINT32 o = 24; o + 2 <= len;) { UINT32 ol = (UINT32)m[o + 1] * 8; if (ol == 0 || o + ol > len) return; if (m[o] == 1 && ol >= 8) { cp(mac, m + o + 2, 6); have_sll = 1; } o += ol; }
    if (is_zero(src)) return;                                                                   /* duplicate address detection probes: not answered (we do not defend, see limits) */
    (void)have_sll; nc_put(net, src, mac);
    UINT8 na[32]; for (int i = 0; i < 32; ++i) na[i] = 0; na[0] = ICMP_NA; na[4] = 0x60; cp(na + 8, m + 8, 16); na[24] = 2; na[25] = 1; cp(na + 26, net->mac, 6);       /* solicited + override */
    send_icmp(net, mac, m + 8, src, 255, na, 32);
}
static void on_na(caldera_net *net, const UINT8 *src_mac, const UINT8 *m, UINT32 len) {
    caldera_net6 *v = &net->v6; if (len < 24 || is_multicast(m + 8)) return; ++v->stats.na_in;
    UINT8 mac[6]; cp(mac, src_mac, 6);
    for (UINT32 o = 24; o + 2 <= len;) { UINT32 ol = (UINT32)m[o + 1] * 8; if (ol == 0 || o + ol > len) return; if (m[o] == 2 && ol >= 8) cp(mac, m + o + 2, 6); o += ol; }
    int wanted = (v->pending_len && eq(v->pending_hop, m + 8, 16)) || nc_find(v, m + 8) || (v->have_router && eq(v->router, m + 8, 16));
    if (!wanted) return;                                                                          /* unsolicited advertisements for strangers are not cached */
    nc_put(net, m + 8, mac); if (v->have_router && eq(v->router, m + 8, 16)) cp(v->router_mac, mac, 6);
    flush_pending(net);
}
void caldera_net6_input(caldera_net *net, const UINT8 *src_mac, const UINT8 *p, UINT32 len) {
    caldera_net6 *v = &net->v6; ++v->stats.rx;
    if (len < 40 || (p[0] >> 4) != 6) { ++v->stats.dropped; return; }
    UINT32 plen = r16(p + 4); if (plen + 40 > len) { ++v->stats.dropped; return; }
    UINT8 next = p[6], hop = p[7]; const UINT8 *src = p + 8, *dst = p + 24, *m = p + 40;
    if (!accepts(v, dst)) return;
    if (is_multicast(src)) { ++v->stats.dropped; return; }
    if (next == 58) {
        if (plen < 4) { ++v->stats.dropped; return; }
        if (caldera_net6_checksum(src, dst, 58, m, plen) != 0) { ++v->stats.bad_checksum; return; }
        UINT8 type = m[0];
        if ((type == ICMP_RS || type == ICMP_RA || type == ICMP_NS || type == ICMP_NA) && (hop != 255 || m[1] != 0)) { ++v->stats.dropped; return; }   /* off-link forgeries */
        if (type == ICMP_RA) on_ra(net, src_mac, src, m, plen);
        else if (type == ICMP_NS) on_ns(net, src_mac, src, dst, m, plen);
        else if (type == ICMP_NA) on_na(net, src_mac, m, plen);
        else if (type == ICMP_ECHO && plen >= 8 && !is_multicast(dst)) {
            ++v->stats.echo_in; UINT8 rep[1232]; if (plen > sizeof rep) return; cp(rep, m, plen); rep[0] = ICMP_ECHO_REPLY; nc_put(net, src, src_mac);
            w16(rep + 2, 0); w16(rep + 2, caldera_net6_checksum(dst, src, 58, rep, plen));
            send_ip(net, dst, src, 58, rep, plen);                                                                   /* the reply's source is the address that was pinged */
        } else if (type == ICMP_ECHO_REPLY && plen >= 8 && v->ping.pending && r16(m + 4) == v->ping.id && r16(m + 6) == v->ping.seq) { v->ping.pending = 0; v->ping.got = 1; v->ping.rtt = net->now - v->ping.sent; }
    } else if (next == 17) {
        if (plen < 8 || r16(m + 4) != plen) { ++v->stats.dropped; return; }
        if (r16(m + 6) == 0 || caldera_net6_checksum(src, dst, 17, m, plen) != 0) { ++v->stats.bad_checksum; return; }       /* a UDP checksum is mandatory over IPv6 */
        UINT16 port = r16(m + 2);
        for (int i = 0; i < CALDERA_NET6_UDP; ++i) if (v->udp[i].open && v->udp[i].port == port && !v->udp[i].ready && plen - 8 <= CALDERA_NET6_UDP_PAYLOAD) {
            cp(v->udp[i].src, src, 16); v->udp[i].src_port = r16(m); v->udp[i].length = (UINT16)(plen - 8); cp(v->udp[i].data, m + 8, plen - 8); v->udp[i].ready = 1; ++v->stats.udp_in; nc_put(net, src, src_mac); return;
        }
        ++v->stats.dropped;
    } else if (next == 6) caldera_net_tcp6_input(net, src, dst, m, plen);
    else ++v->stats.dropped;                                                                                     /* extension headers are not handled */
}

void caldera_net6_pick_source(caldera_net *net, const UINT8 dst[16], UINT8 src[16]) { cp(src, net->v6.have_addr && !is_linklocal(dst) ? net->v6.addr : net->v6.ll, 16); }
int caldera_net6_send(caldera_net *net, const UINT8 dst[16], UINT8 next, const UINT8 *payload, UINT32 len) { UINT8 src[16]; caldera_net6_pick_source(net, dst, src); return send_ip(net, src, dst, next, payload, len); }
int caldera_net6_ping(caldera_net *net, const UINT8 dst[16], UINT16 id, UINT16 seq, UINT32 payload) {
    caldera_net6 *v = &net->v6; if (payload > 1000) return 0;
    UINT8 msg[8 + 1000]; msg[0] = ICMP_ECHO; msg[1] = 0; w16(msg + 4, id); w16(msg + 6, seq); for (UINT32 i = 0; i < payload; ++i) msg[8 + i] = (UINT8)i;
    v->ping.pending = 1; v->ping.got = 0; v->ping.id = id; v->ping.seq = seq; v->ping.sent = net->now;
    const UINT8 *src = v->have_addr && !is_linklocal(dst) ? v->addr : v->ll;
    w16(msg + 2, 0); w16(msg + 2, caldera_net6_checksum(src, dst, 58, msg, 8 + payload));
    return send_ip(net, src, dst, 58, msg, 8 + payload);
}
int caldera_net6_ping_result(caldera_net *net, UINT64 *rtt) { if (!net->v6.ping.got) return 0; if (rtt) *rtt = net->v6.ping.rtt; net->v6.ping.got = 0; return 1; }

int caldera_udp6_open(caldera_net *net, UINT16 port) { for (int i = 0; i < CALDERA_NET6_UDP; ++i) { caldera_udp6_socket *s = &net->v6.udp[i]; if (s->open && s->port == port) return -1; } for (int i = 0; i < CALDERA_NET6_UDP; ++i) if (!net->v6.udp[i].open) { net->v6.udp[i].open = 1; net->v6.udp[i].port = port; net->v6.udp[i].ready = 0; return i; } return -1; }
void caldera_udp6_close(caldera_net *net, int s) { if (s >= 0 && s < CALDERA_NET6_UDP) net->v6.udp[s].open = 0; }
int caldera_udp6_send(caldera_net *net, int sock, const UINT8 dst[16], UINT16 dport, const void *data, UINT32 length) {
    caldera_net6 *v = &net->v6; if (sock < 0 || sock >= CALDERA_NET6_UDP || !v->udp[sock].open || length > CALDERA_NET6_UDP_PAYLOAD) return -1;
    UINT8 msg[8 + CALDERA_NET6_UDP_PAYLOAD]; const UINT8 *src = v->have_addr && !is_linklocal(dst) ? v->addr : v->ll;
    w16(msg, v->udp[sock].port); w16(msg + 2, dport); w16(msg + 4, 8 + length); w16(msg + 6, 0); cp(msg + 8, (const UINT8 *)data, length);
    { UINT16 c = caldera_net6_checksum(src, dst, 17, msg, 8 + length); w16(msg + 6, c ? c : 0xFFFF); }
    return send_ip(net, src, dst, 17, msg, 8 + length) ? (int)length : -1;
}
int caldera_udp6_recv(caldera_net *net, int sock, void *buf, UINT32 cap, UINT8 src[16], UINT16 *sport) {
    if (sock < 0 || sock >= CALDERA_NET6_UDP || !net->v6.udp[sock].open) return -1; caldera_udp6_socket *s = &net->v6.udp[sock]; if (!s->ready) return 0;
    s->ready = 0; if (s->length > cap) return -1; cp((UINT8 *)buf, s->data, s->length); cp(src, s->src, 16); *sport = s->src_port; return s->length;
}
