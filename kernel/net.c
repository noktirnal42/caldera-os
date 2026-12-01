#include "net.h"

#define ETH_HDR 14u
#define IP_HDR 20u
#define ETH_ARP 0x0806u
#define ETH_IP 0x0800u
#define PROTO_ICMP 1u
#define PROTO_TCP 6u
#define PROTO_UDP 17u
#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10
#define ARP_LIFETIME_MS 300000ull
#define ARP_RETRY_MS 500ull
#define RTO_INITIAL_MS 500u
#define RTO_MAX_MS 8000u
#define TCP_MAX_RETRIES 6u
#define TIME_WAIT_MS 1000ull
#define TCP_SEND_WINDOW_SEGMENTS 4u

/* ---- byte order and small helpers ---- */
static UINT16 rd16(const UINT8 *p) { return (UINT16)(p[0] << 8 | p[1]); }
static UINT32 rd32(const UINT8 *p) { return (UINT32)p[0] << 24 | (UINT32)p[1] << 16 | (UINT32)p[2] << 8 | p[3]; }
static void wr16(UINT8 *p, UINT32 v) { p[0] = (UINT8)(v >> 8); p[1] = (UINT8)v; }
static void wr32(UINT8 *p, UINT32 v) { p[0] = (UINT8)(v >> 24); p[1] = (UINT8)(v >> 16); p[2] = (UINT8)(v >> 8); p[3] = (UINT8)v; }
static void copy(void *dst, const void *src, UINT32 n) { UINT8 *d = dst; const UINT8 *s = src; for (UINT32 i = 0; i < n; ++i) d[i] = s[i]; }
static void fill(void *dst, UINT8 v, UINT32 n) { UINT8 *d = dst; for (UINT32 i = 0; i < n; ++i) d[i] = v; }
static int same_mac(const UINT8 *a, const UINT8 *b) { for (int i = 0; i < 6; ++i) if (a[i] != b[i]) return 0; return 1; }
static int seq_lt(UINT32 a, UINT32 b) { return (int)(a - b) < 0; }
static int seq_le(UINT32 a, UINT32 b) { return (int)(a - b) <= 0; }

static UINT32 csum_add(UINT32 sum, const void *data, UINT32 length) {
    const UINT8 *p = data;
    for (UINT32 i = 0; i + 1 < length; i += 2) sum += (UINT32)(p[i] << 8 | p[i + 1]);
    if (length & 1) sum += (UINT32)p[length - 1] << 8;
    return sum;
}
static UINT16 csum_finish(UINT32 sum) {
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (UINT16)~sum;
}
UINT16 caldera_inet_checksum(const void *data, UINT32 length, UINT32 initial) { return csum_finish(csum_add(initial, data, length)); }

static UINT32 pseudo_sum(UINT32 src, UINT32 dst, UINT8 proto, UINT32 length) {
    return (src >> 16) + (src & 0xFFFF) + (dst >> 16) + (dst & 0xFFFF) + proto + length;
}

void caldera_net_init(caldera_net *net, const UINT8 mac[6], caldera_net_tx_fn tx, void *tx_ctx) {
    fill(net, 0, sizeof *net);
    copy(net->mac, mac, 6);
    net->tx = tx; net->tx_ctx = tx_ctx;
    net->next_port = 49152;
    net->isn_counter = 0x1000;
    caldera_net6_init(net);
}

void caldera_net_configure(caldera_net *net, UINT32 ip, UINT32 mask, UINT32 gateway, UINT32 dns) {
    net->ip = ip; net->mask = mask; net->gateway = gateway; net->dns = dns;
}

static const UINT8 BROADCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static int transmit(caldera_net *net, UINT32 length) {
    if (net->tx(net->tx_ctx, net->txbuf, length) != 0) { ++net->stats.tx_errors; return -1; }
    ++net->stats.tx;
    return 0;
}

/* ---- ARP ---- */
static caldera_arp_entry *arp_find(caldera_net *net, UINT32 ip) {
    for (int i = 0; i < CALDERA_NET_ARP_ENTRIES; ++i)
        if (net->arp[i].valid && net->arp[i].ip == ip) return &net->arp[i];
    return 0;
}

static void ip_flush_pending(caldera_net *net, UINT32 ip, const UINT8 *mac) {
    if (!net->pending_len || net->pending_hop != ip) return;
    copy(net->txbuf, net->pending, net->pending_len);
    copy(net->txbuf, mac, 6);                                   /* destination MAC of the held frame */
    UINT32 len = net->pending_len;
    net->pending_len = 0;
    transmit(net, len);
}

static void arp_learn(caldera_net *net, UINT32 ip, const UINT8 *mac) {
    if (ip == 0 || ip == 0xFFFFFFFFu) return;
    caldera_arp_entry *e = arp_find(net, ip), *oldest = &net->arp[0];
    if (!e) {
        for (int i = 0; i < CALDERA_NET_ARP_ENTRIES; ++i) {
            if (!net->arp[i].valid) { oldest = &net->arp[i]; break; }
            if (net->arp[i].updated < oldest->updated) oldest = &net->arp[i];
        }
        e = oldest;
    }
    e->valid = 1; e->ip = ip; e->updated = net->now;
    copy(e->mac, mac, 6);
    ip_flush_pending(net, ip, mac);
}

static void arp_send(caldera_net *net, UINT16 op, const UINT8 *dst_mac, const UINT8 *target_mac, UINT32 target_ip) {
    UINT8 *f = net->txbuf;
    copy(f, dst_mac, 6); copy(f + 6, net->mac, 6); wr16(f + 12, ETH_ARP);
    UINT8 *a = f + ETH_HDR;
    wr16(a, 1); wr16(a + 2, ETH_IP); a[4] = 6; a[5] = 4; wr16(a + 6, op);
    copy(a + 8, net->mac, 6); wr32(a + 14, net->ip);
    copy(a + 18, target_mac, 6); wr32(a + 24, target_ip);
    transmit(net, ETH_HDR + 28);
}

static void arp_request(caldera_net *net, UINT32 ip) {
    if (net->arp_asked_ip == ip && net->now - net->arp_asked_at < ARP_RETRY_MS && net->arp_asked_at) return;   /* rate limit */
    net->arp_asked_ip = ip; net->arp_asked_at = net->now ? net->now : 1;
    static const UINT8 zero[6] = {0};
    ++net->stats.arp_requests;
    arp_send(net, 1, BROADCAST, zero, ip);
}

static void arp_input(caldera_net *net, const UINT8 *p, UINT32 len) {
    if (len < 28 || rd16(p) != 1 || rd16(p + 2) != ETH_IP || p[4] != 6 || p[5] != 4) return;
    UINT16 op = rd16(p + 6);
    UINT32 sender_ip = rd32(p + 14), target_ip = rd32(p + 24);
    if (net->ip == 0) return;                                  /* nothing to answer for yet */
    if (op == 1 && target_ip == net->ip) {                     /* who has us? learn the asker and answer */
        arp_learn(net, sender_ip, p + 8);
        arp_send(net, 2, p + 8, p + 8, sender_ip);
    } else if (op == 2 && target_ip == net->ip) {
        ++net->stats.arp_replies;
        arp_learn(net, sender_ip, p + 8);
    }
}

/* ---- IPv4 output ---- */
static UINT32 subnet_broadcast(const caldera_net *net) { return net->ip | ~net->mask; }

/* Payload is already at txbuf + 34. Sends, or holds the frame while ARP resolves the next hop. */
static int ip_send(caldera_net *net, UINT32 dst, UINT8 proto, UINT32 plen) {
    if (plen > CALDERA_NET_MTU - IP_HDR) return -1;
    UINT8 *ip = net->txbuf + ETH_HDR;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, IP_HDR + plen);
    wr16(ip + 4, net->isn_counter++);
    wr16(ip + 6, 0x4000);                                      /* don't fragment */
    ip[8] = 64; ip[9] = proto;
    wr16(ip + 10, 0);
    wr32(ip + 12, net->ip); wr32(ip + 16, dst);
    wr16(ip + 10, caldera_inet_checksum(ip, IP_HDR, 0));
    copy(net->txbuf + 6, net->mac, 6);
    wr16(net->txbuf + 12, ETH_IP);
    UINT32 total = ETH_HDR + IP_HDR + plen;
    if (dst == 0xFFFFFFFFu || (net->ip && dst == subnet_broadcast(net))) { copy(net->txbuf, BROADCAST, 6); return transmit(net, total); }
    UINT32 hop = ((dst ^ net->ip) & net->mask) == 0 && net->mask ? dst : net->gateway;
    if (hop == 0) return -1;                                   /* off-link and no gateway */
    caldera_arp_entry *e = arp_find(net, hop);
    if (e) { copy(net->txbuf, e->mac, 6); return transmit(net, total); }
    copy(net->pending, net->txbuf, total);                     /* hold one frame until the ARP reply arrives */
    net->pending_len = total; net->pending_hop = hop;
    arp_request(net, hop);
    return 0;
}

/* ---- ICMP ---- */
int caldera_net_ping(caldera_net *net, UINT32 dst, UINT16 id, UINT16 seq, UINT32 payload_bytes) {
    if (payload_bytes > 1000) return 0;
    UINT8 *icmp = net->txbuf + ETH_HDR + IP_HDR;
    icmp[0] = 8; icmp[1] = 0; wr16(icmp + 2, 0); wr16(icmp + 4, id); wr16(icmp + 6, seq);
    for (UINT32 i = 0; i < payload_bytes; ++i) icmp[8 + i] = (UINT8)(0x40 + i);
    wr16(icmp + 2, caldera_inet_checksum(icmp, 8 + payload_bytes, 0));
    net->ping.pending = 1; net->ping.id = id; net->ping.seq = seq; net->ping.sent = net->now; net->ping.got = 0;
    return ip_send(net, dst, PROTO_ICMP, 8 + payload_bytes) == 0;
}

int caldera_net_ping_result(caldera_net *net, UINT64 *rtt_ms) {
    if (!net->ping.got) return 0;
    if (rtt_ms) *rtt_ms = net->ping.rtt;
    return 1;
}

static void icmp_input(caldera_net *net, UINT32 src, const UINT8 *p, UINT32 len) {
    if (len < 8 || caldera_inet_checksum(p, len, 0) != 0) { ++net->stats.bad_checksum; return; }
    if (p[0] == 8 && p[1] == 0) {                              /* echo request: answer with the same payload */
        if (len > CALDERA_NET_MTU - IP_HDR) return;
        ++net->stats.icmp_echo;
        UINT8 *r = net->txbuf + ETH_HDR + IP_HDR;
        copy(r, p, len);
        r[0] = 0; wr16(r + 2, 0);
        wr16(r + 2, caldera_inet_checksum(r, len, 0));
        ip_send(net, src, PROTO_ICMP, len);
    } else if (p[0] == 0 && p[1] == 0 && net->ping.pending && rd16(p + 4) == net->ping.id && rd16(p + 6) == net->ping.seq) {
        net->ping.got = 1; net->ping.pending = 0; net->ping.rtt = net->now - net->ping.sent;
    }
}

/* ---- UDP ---- */
int caldera_udp_open(caldera_net *net, UINT16 port) {
    if (port == 0 || port == 68) return -1;                    /* 68 belongs to the DHCP client */
    for (int i = 0; i < CALDERA_NET_UDP_SOCKETS; ++i) if (net->udp[i].open && net->udp[i].port == port) return -1;
    for (int i = 0; i < CALDERA_NET_UDP_SOCKETS; ++i)
        if (!net->udp[i].open) { fill(&net->udp[i], 0, sizeof net->udp[i]); net->udp[i].open = 1; net->udp[i].port = port; return i; }
    return -1;
}

void caldera_udp_close(caldera_net *net, int sock) { if (sock >= 0 && sock < CALDERA_NET_UDP_SOCKETS) net->udp[sock].open = 0; }

static int udp_send_raw(caldera_net *net, UINT16 src_port, UINT32 dst_ip, UINT16 dst_port, const void *data, UINT32 length) {
    if (length > CALDERA_NET_UDP_PAYLOAD) return -1;
    UINT8 *u = net->txbuf + ETH_HDR + IP_HDR;
    wr16(u, src_port); wr16(u + 2, dst_port); wr16(u + 4, 8 + length); wr16(u + 6, 0);
    copy(u + 8, data, length);
    UINT16 c = csum_finish(csum_add(pseudo_sum(net->ip, dst_ip, PROTO_UDP, 8 + length), u, 8 + length));
    wr16(u + 6, c ? c : 0xFFFF);
    return ip_send(net, dst_ip, PROTO_UDP, 8 + length);
}

int caldera_udp_send(caldera_net *net, int sock, UINT32 dst_ip, UINT16 dst_port, const void *data, UINT32 length) {
    if (sock < 0 || sock >= CALDERA_NET_UDP_SOCKETS || !net->udp[sock].open || (!data && length)) return -1;
    return udp_send_raw(net, net->udp[sock].port, dst_ip, dst_port, data, length);
}

int caldera_udp_recv(caldera_net *net, int sock, void *buf, UINT32 capacity, UINT32 *src_ip, UINT16 *src_port) {
    if (sock < 0 || sock >= CALDERA_NET_UDP_SOCKETS || !net->udp[sock].open) return -1;
    caldera_udp_socket *s = &net->udp[sock];
    if (!s->ready) return 0;
    s->ready = 0;
    if (s->length > capacity) return -1;
    copy(buf, s->data, s->length);
    if (src_ip) *src_ip = s->src_ip;
    if (src_port) *src_port = s->src_port;
    return s->length;
}

/* ---- DHCP (client) ---- */
#define DHCP_MAGIC 0x63825363u

static void dhcp_send(caldera_net *net, UINT8 type) {
    UINT8 m[300];
    fill(m, 0, sizeof m);
    m[0] = 1; m[1] = 1; m[2] = 6;
    wr32(m + 4, net->dhcp.xid);
    wr16(m + 10, 0x8000);                                       /* ask for a broadcast reply: we have no address yet */
    copy(m + 28, net->mac, 6);
    wr32(m + 236, DHCP_MAGIC);
    UINT32 n = 240;
    m[n++] = 53; m[n++] = 1; m[n++] = type;
    if (type == 3) {
        m[n++] = 50; m[n++] = 4; wr32(m + n, net->dhcp.offered_ip); n += 4;
        m[n++] = 54; m[n++] = 4; wr32(m + n, net->dhcp.server); n += 4;
    }
    m[n++] = 55; m[n++] = 4; m[n++] = 1; m[n++] = 3; m[n++] = 6; m[n++] = 51;   /* mask, router, DNS, lease */
    m[n++] = 255;
    UINT32 saved_ip = net->ip;
    net->ip = 0;                                                /* source 0.0.0.0 until bound */
    udp_send_raw(net, 68, 0xFFFFFFFFu, 67, m, n);
    net->ip = saved_ip;
    net->dhcp.sent = net->now ? net->now : 1;
    ++net->dhcp.attempts;
}

void caldera_dhcp_start(caldera_net *net, UINT64 now_ms) {
    net->now = now_ms;
    net->dhcp.state = DHCP_DISCOVERING;
    net->dhcp.xid = 0xCA1D0000u ^ (UINT32)now_ms ^ ((UINT32)net->mac[4] << 8) ^ net->mac[5];
    net->dhcp.attempts = 0;
    net->ip = net->mask = net->gateway = net->dns = 0;
    dhcp_send(net, 1);
}

caldera_dhcp_state caldera_dhcp_status(const caldera_net *net) { return net->dhcp.state; }

static void dhcp_input(caldera_net *net, const UINT8 *p, UINT32 len) {
    if (net->dhcp.state != DHCP_DISCOVERING && net->dhcp.state != DHCP_REQUESTING) return;
    if (len < 241 || p[0] != 2 || rd32(p + 4) != net->dhcp.xid || rd32(p + 236) != DHCP_MAGIC || !same_mac(p + 28, net->mac)) return;
    UINT8 type = 0;
    UINT32 mask = 0, router = 0, dns = 0, server = 0, lease = 0;
    UINT32 i = 240;
    while (i < len) {                                           /* options: code, length, data; every read is bounds-checked */
        UINT8 code = p[i++];
        if (code == 255) break;
        if (code == 0) continue;
        if (i >= len) return;
        UINT8 olen = p[i++];
        if (i + olen > len) return;
        const UINT8 *o = p + i;
        if (code == 53 && olen == 1) type = o[0];
        else if (code == 1 && olen == 4) mask = rd32(o);
        else if (code == 3 && olen >= 4) router = rd32(o);
        else if (code == 6 && olen >= 4) dns = rd32(o);
        else if (code == 54 && olen == 4) server = rd32(o);
        else if (code == 51 && olen == 4) lease = rd32(o);
        i += olen;
    }
    (void)lease;
    UINT32 yiaddr = rd32(p + 16);
    if (type == 2 && net->dhcp.state == DHCP_DISCOVERING && yiaddr && server) {          /* OFFER: ask for it */
        net->dhcp.offered_ip = yiaddr; net->dhcp.server = server;
        net->dhcp.state = DHCP_REQUESTING; net->dhcp.attempts = 0;
        dhcp_send(net, 3);
    } else if (type == 5 && net->dhcp.state == DHCP_REQUESTING && yiaddr == net->dhcp.offered_ip) {   /* ACK */
        net->ip = yiaddr; net->mask = mask ? mask : 0xFFFFFF00u; net->gateway = router; net->dns = dns;
        net->dhcp.state = DHCP_BOUND;
    } else if (type == 6 && net->dhcp.state == DHCP_REQUESTING) {                          /* NAK: start over */
        net->dhcp.state = DHCP_DISCOVERING; net->dhcp.attempts = 0;
        dhcp_send(net, 1);
    }
}

static void udp_input(caldera_net *net, UINT32 src_ip, UINT32 dst_ip, const UINT8 *p, UINT32 len) {
    if (len < 8) return;
    UINT32 ulen = rd16(p + 4);
    if (ulen < 8 || ulen > len) return;
    if (rd16(p + 6) != 0 && csum_finish(csum_add(pseudo_sum(src_ip, dst_ip, PROTO_UDP, ulen), p, ulen)) != 0) { ++net->stats.bad_checksum; return; }
    ++net->stats.udp;
    UINT16 sport = rd16(p), dport = rd16(p + 2);
    if (dport == 68) { dhcp_input(net, p + 8, ulen - 8); return; }
    for (int i = 0; i < CALDERA_NET_UDP_SOCKETS; ++i) {
        caldera_udp_socket *s = &net->udp[i];
        if (!s->open || s->port != dport) continue;
        if (s->ready) { ++net->stats.dropped; return; }          /* one datagram of buffering: the newer one is dropped */
        s->length = (UINT16)(ulen - 8); s->src_ip = src_ip; s->src_port = sport;
        copy(s->data, p + 8, ulen - 8);
        s->ready = 1;
        return;
    }
}

/* ---- DNS ---- */
UINT32 caldera_dns_build_query(UINT8 *out, UINT32 capacity, UINT16 id, const char *name) {
    UINT32 n = 12, label_at = 0, label_len = 0;
    if (capacity < 12 + 6 || !name || !name[0]) return 0;
    fill(out, 0, 12);
    wr16(out, id); wr16(out + 2, 0x0100); wr16(out + 4, 1);     /* recursion desired, one question */
    label_at = n++;
    for (const char *c = name;; ++c) {
        if (*c == '.' || *c == 0) {
            if (label_len == 0 || label_len > 63) return 0;
            out[label_at] = (UINT8)label_len;
            if (*c == 0) break;
            if (n >= capacity) return 0;
            label_at = n++; label_len = 0;
        } else {
            if (n + 6 >= capacity) return 0;
            out[n++] = (UINT8)*c; ++label_len;
        }
    }
    if (n + 5 > capacity) return 0;
    out[n++] = 0;
    wr16(out + n, 1); wr16(out + n + 2, 1); n += 4;               /* type A, class IN */
    return n;
}

/* Skip a (possibly compressed) name starting at *pos. Returns 0 on a malformed name. */
static int dns_skip_name(const UINT8 *m, UINT32 len, UINT32 *pos) {
    UINT32 i = *pos, hops = 0;
    for (;;) {
        if (i >= len) return 0;
        UINT8 c = m[i];
        if (c == 0) { ++i; break; }
        if ((c & 0xC0) == 0xC0) { if (i + 1 >= len) return 0; ++i; ++i; break; }   /* a pointer ends the name here */
        if (c & 0xC0) return 0;
        i += 1u + c;
        if (++hops > 128) return 0;
    }
    *pos = i;
    return 1;
}

int caldera_dns_parse_response(const UINT8 *m, UINT32 len, UINT16 id, UINT32 *ip, UINT32 *rcode) {
    if (!m || len < 12 || rd16(m) != id) return -1;
    UINT16 flags = rd16(m + 2), qd = rd16(m + 4), an = rd16(m + 6);
    if (!(flags & 0x8000)) return -1;                            /* not a response */
    if (rcode) *rcode = flags & 0xF;
    UINT32 pos = 12;
    for (UINT32 q = 0; q < qd; ++q) {
        if (!dns_skip_name(m, len, &pos) || pos + 4 > len) return -1;
        pos += 4;
    }
    if ((flags & 0xF) != 0) return 0;
    for (UINT32 a = 0; a < an; ++a) {
        if (!dns_skip_name(m, len, &pos) || pos + 10 > len) return -1;
        UINT16 type = rd16(m + pos), cls = rd16(m + pos + 2), rdlen = rd16(m + pos + 8);
        pos += 10;
        if (pos + rdlen > len) return -1;
        if (type == 1 && cls == 1 && rdlen == 4) { if (ip) *ip = rd32(m + pos); return 1; }
        pos += rdlen;                                            /* CNAME and others: keep looking */
    }
    return 0;
}

/* ---- TCP ---- */
static int same6(const UINT8 *a, const UINT8 *b) { for (int i = 0; i < 16; ++i) if (a[i] != b[i]) return 0; return 1; }
static caldera_tcp_conn *tcp_slot(caldera_net *net, int i) { return i >= 0 && i < CALDERA_NET_TCP_CONNS ? &net->tcp[i] : 0; }

static UINT32 tcp_window(const caldera_tcp_conn *c) { return CALDERA_TCP_BUFFER - c->rx_count; }

/* Build and send one segment to the connection's peer. */
static void tcp_emit(caldera_net *net, int v6, UINT32 dst_ip, const UINT8 *dst6, UINT16 sport, UINT16 dport, UINT32 seq, UINT32 ack, UINT8 flags,
                     UINT32 window, const UINT8 *data, UINT32 dlen, int with_mss) {
    UINT8 seg6[24 + 1460];                                       /* IPv6 segments are built here and handed to net6.c; IPv4 ones in place in the frame */
    UINT8 *t = v6 ? seg6 : net->txbuf + ETH_HDR + IP_HDR;
    if (v6 && dlen > 1460) return;
    UINT32 hlen = with_mss ? 24 : 20;
    wr16(t, sport); wr16(t + 2, dport); wr32(t + 4, seq); wr32(t + 8, ack);
    t[12] = (UINT8)(hlen / 4 << 4); t[13] = flags; wr16(t + 14, window > 0xFFFF ? 0xFFFF : window);
    wr16(t + 16, 0); wr16(t + 18, 0);
    if (with_mss) { t[20] = 2; t[21] = 4; wr16(t + 22, CALDERA_TCP_MSS); }
    if (dlen) copy(t + hlen, data, dlen);
    ++net->stats.tcp_segments;
    if (v6) {
        UINT8 src[16]; caldera_net6_pick_source(net, dst6, src);
        wr16(t + 16, caldera_net6_checksum(src, dst6, 6, t, hlen + dlen));
        caldera_net6_send(net, dst6, 6, t, hlen + dlen);
        return;
    }
    UINT16 c = csum_finish(csum_add(pseudo_sum(net->ip, dst_ip, PROTO_TCP, hlen + dlen), t, hlen + dlen));
    wr16(t + 16, c);
    ip_send(net, dst_ip, PROTO_TCP, hlen + dlen);
}

static void tcp_ack(caldera_net *net, caldera_tcp_conn *c) {
    tcp_emit(net, c->v6, c->remote_ip, c->remote6, c->local_port, c->remote_port, c->snd_nxt, c->rcv_nxt, TCP_ACK, tcp_window(c), 0, 0, 0);
}

static void tcp_arm(caldera_net *net, caldera_tcp_conn *c) { c->timer = net->now + c->rto; }

static void tcp_free(caldera_tcp_conn *c, int error) {
    c->state = TCP_CLOSED; c->timer = 0; c->error = error; c->tx_len = 0;
}

/* Send whatever the window allows: new data, then a queued FIN. */
static void tcp_output(caldera_net *net, caldera_tcp_conn *c) {
    if (c->state != TCP_ESTABLISHED && c->state != TCP_CLOSE_WAIT && c->state != TCP_FIN_WAIT_1 && c->state != TCP_CLOSING && c->state != TCP_LAST_ACK) return;
    UINT32 in_flight = c->snd_nxt - c->snd_una - (c->fin_sent ? 1u : 0u);
    UINT32 limit = c->peer_window < TCP_SEND_WINDOW_SEGMENTS * c->mss ? c->peer_window : TCP_SEND_WINDOW_SEGMENTS * c->mss;
    while (!c->fin_sent && c->tx_len > in_flight && in_flight < limit) {
        UINT32 n = c->tx_len - in_flight;
        if (n > c->mss) n = c->mss;
        if (n > limit - in_flight) n = limit - in_flight;
        tcp_emit(net, c->v6, c->remote_ip, c->remote6, c->local_port, c->remote_port, c->snd_nxt, c->rcv_nxt, TCP_ACK | TCP_PSH, tcp_window(c), c->tx + in_flight, n, 0);
        c->snd_nxt += n; in_flight += n;
        c->bytes_out += n;
        if (!c->timer) tcp_arm(net, c);
    }
    if (c->fin_queued && !c->fin_sent && c->tx_len == in_flight) {
        tcp_emit(net, c->v6, c->remote_ip, c->remote6, c->local_port, c->remote_port, c->snd_nxt, c->rcv_nxt, TCP_FIN | TCP_ACK, tcp_window(c), 0, 0, 0);
        c->snd_nxt += 1; c->fin_sent = 1;
        if (c->state == TCP_ESTABLISHED) c->state = TCP_FIN_WAIT_1;
        else if (c->state == TCP_CLOSE_WAIT) c->state = TCP_LAST_ACK;
        if (!c->timer) tcp_arm(net, c);
    }
}

static void tcp_send_syn(caldera_net *net, caldera_tcp_conn *c, int with_ack) {
    tcp_emit(net, c->v6, c->remote_ip, c->remote6, c->local_port, c->remote_port, c->iss, c->rcv_nxt, (UINT8)(TCP_SYN | (with_ack ? TCP_ACK : 0)), tcp_window(c), 0, 0, 1);
}

static void tcp_reset_conn(caldera_tcp_conn *c) {
    fill(c, 0, sizeof *c);
    c->mss = 536; c->rto = RTO_INITIAL_MS;
}

static UINT32 next_isn(caldera_net *net) { net->isn_counter += 64000u; return net->isn_counter ^ (UINT32)(net->now * 250u); }

static int tcp_connect_impl(caldera_net *net, int v6, UINT32 dst_ip, const UINT8 *dst6, UINT16 dst_port) {
    for (int i = 0; i < CALDERA_NET_TCP_CONNS; ++i) {
        caldera_tcp_conn *c = &net->tcp[i];
        if (c->state != TCP_CLOSED || c->rx_count) continue;
        tcp_reset_conn(c);
        c->remote_ip = dst_ip; c->remote_port = dst_port; c->v6 = v6; if (v6) for (int q = 0; q < 16; ++q) c->remote6[q] = dst6[q];
        c->local_port = net->next_port++; if (net->next_port < 49152) net->next_port = 49152;
        c->iss = next_isn(net); c->snd_una = c->iss; c->snd_nxt = c->iss + 1;
        c->peer_window = 0;
        c->state = TCP_SYN_SENT;
        tcp_send_syn(net, c, 0);
        tcp_arm(net, c);
        return i;
    }
    return -1;
}

static void tcp_input(caldera_net *net, int v6, UINT32 src_ip, UINT32 dst_ip, const UINT8 *src6, const UINT8 *dst6, const UINT8 *p, UINT32 len);
void caldera_net_tcp6_input(caldera_net *net, const UINT8 src[16], const UINT8 dst[16], const UINT8 *segment, UINT32 length) { tcp_input(net, 1, 0, 0, src, dst, segment, length); }
int caldera_tcp_connect(caldera_net *net, UINT32 dst_ip, UINT16 dst_port) { return tcp_connect_impl(net, 0, dst_ip, 0, dst_port); }
int caldera_tcp_connect6(caldera_net *net, const UINT8 dst[16], UINT16 dst_port) { return tcp_connect_impl(net, 1, 0, dst, dst_port); }
int caldera_tcp_listen(caldera_net *net, UINT16 port) {
    if (!port) return -1;
    for (int i = 0; i < CALDERA_NET_TCP_CONNS; ++i) if (net->tcp[i].state == TCP_LISTEN && net->tcp[i].local_port == port) return -1;
    for (int i = 0; i < CALDERA_NET_TCP_CONNS; ++i) {
        caldera_tcp_conn *c = &net->tcp[i];
        if (c->state != TCP_CLOSED || c->rx_count) continue;
        tcp_reset_conn(c);
        c->local_port = port; c->state = TCP_LISTEN;
        return i;
    }
    return -1;
}

static void tcp_input(caldera_net *net, int v6, UINT32 src_ip, UINT32 dst_ip, const UINT8 *src6, const UINT8 *dst6, const UINT8 *p, UINT32 len) {
    if (len < 20) return;
    UINT32 hlen = (UINT32)(p[12] >> 4) * 4;
    if (hlen < 20 || hlen > len) return;
    if (v6 ? caldera_net6_checksum(src6, dst6, 6, p, len) != 0 : csum_finish(csum_add(pseudo_sum(src_ip, dst_ip, PROTO_TCP, len), p, len)) != 0) { ++net->stats.bad_checksum; return; }
    ++net->stats.tcp_segments;
    UINT16 sport = rd16(p), dport = rd16(p + 2);
    UINT32 seq = rd32(p + 4), ack = rd32(p + 8), window = rd16(p + 14);
    UINT8 flags = p[13];
    const UINT8 *data = p + hlen;
    UINT32 dlen = len - hlen;
    UINT32 peer_mss = 536;
    for (UINT32 i = 20; i + 1 < hlen;) {                          /* options: only MSS matters */
        UINT8 kind = p[i];
        if (kind == 0) break;
        if (kind == 1) { ++i; continue; }
        UINT8 olen = p[i + 1];
        if (olen < 2 || i + olen > hlen) break;
        if (kind == 2 && olen == 4) peer_mss = rd16(p + i + 2);
        i += olen;
    }

    caldera_tcp_conn *c = 0;
    for (int i = 0; i < CALDERA_NET_TCP_CONNS && !c; ++i) {
        caldera_tcp_conn *k = &net->tcp[i];
        if (k->state != TCP_CLOSED && k->state != TCP_LISTEN && k->local_port == dport && k->remote_port == sport && k->v6 == v6 && (v6 ? same6(k->remote6, src6) : k->remote_ip == src_ip)) c = k;
    }
    if (!c) for (int i = 0; i < CALDERA_NET_TCP_CONNS && !c; ++i)
        if (net->tcp[i].state == TCP_LISTEN && net->tcp[i].local_port == dport) c = &net->tcp[i];
    if (!c) {                                                     /* nobody home: refuse politely, never answer a RST */
        if (flags & TCP_RST) return;
        ++net->stats.rst_sent;
        UINT32 seglen = dlen + ((flags & TCP_SYN) ? 1u : 0u) + ((flags & TCP_FIN) ? 1u : 0u);
        if (flags & TCP_ACK) tcp_emit(net, v6, src_ip, src6, dport, sport, ack, 0, TCP_RST, 0, 0, 0, 0);
        else tcp_emit(net, v6, src_ip, src6, dport, sport, 0, seq + seglen, TCP_RST | TCP_ACK, 0, 0, 0, 0);
        return;
    }

    if (c->state == TCP_LISTEN) {
        if (flags & TCP_RST) return;
        if (!(flags & TCP_SYN) || (flags & TCP_ACK)) return;
        c->v6 = v6; c->remote_ip = src_ip; c->remote_port = sport; if (v6) for (int q = 0; q < 16; ++q) c->remote6[q] = src6[q];
        c->mss = (UINT16)(peer_mss < CALDERA_TCP_MSS ? peer_mss : CALDERA_TCP_MSS);
        c->rcv_nxt = seq + 1; c->iss = next_isn(net); c->snd_una = c->iss; c->snd_nxt = c->iss + 1;
        c->peer_window = window; c->state = TCP_SYN_RECEIVED;
        tcp_send_syn(net, c, 1); tcp_arm(net, c);
        return;
    }
    if (c->state == TCP_SYN_SENT) {
        if (flags & TCP_ACK) {
            if (ack != c->snd_nxt) { if (!(flags & TCP_RST)) tcp_emit(net, v6, src_ip, src6, dport, sport, ack, 0, TCP_RST, 0, 0, 0, 0); return; }
            if (flags & TCP_RST) { tcp_free(c, TCP_ERR_RESET); return; }
        } else if (flags & TCP_RST) return;
        if (flags & TCP_SYN) {
            c->rcv_nxt = seq + 1;
            c->mss = (UINT16)(peer_mss < CALDERA_TCP_MSS ? peer_mss : CALDERA_TCP_MSS);
            c->peer_window = window;
            if (flags & TCP_ACK) {
                c->snd_una = ack; c->state = TCP_ESTABLISHED; c->timer = 0; c->retries = 0; c->rto = RTO_INITIAL_MS;
                tcp_ack(net, c);
            } else { c->state = TCP_SYN_RECEIVED; tcp_send_syn(net, c, 1); }   /* simultaneous open */
        }
        return;
    }

    /* Synchronised states. Acceptable if the segment starts inside our receive window (or is a pure ACK at rcv_nxt). */
    UINT32 rcv_wnd = tcp_window(c);
    int in_window = (dlen == 0 && !(flags & (TCP_SYN | TCP_FIN)) && (rcv_wnd == 0 ? seq == c->rcv_nxt : (seq_le(c->rcv_nxt, seq) && seq_lt(seq, c->rcv_nxt + rcv_wnd)))) ||
                    ((dlen || (flags & (TCP_SYN | TCP_FIN))) && seq_le(c->rcv_nxt, seq + dlen) && seq_lt(seq, c->rcv_nxt + (rcv_wnd ? rcv_wnd : 1)));
    if (flags & TCP_RST) {
        if (seq == c->rcv_nxt || in_window) tcp_free(c, TCP_ERR_RESET);   /* a reset must hit the window, or it is ignored */
        return;
    }
    if (flags & TCP_SYN) { tcp_ack(net, c); return; }                   /* a stray SYN: restate where we are */
    if (!(flags & TCP_ACK)) return;

    /* ACK processing. */
    if (c->state == TCP_SYN_RECEIVED) {
        if (ack == c->snd_nxt) { c->snd_una = ack; c->state = TCP_ESTABLISHED; c->timer = 0; c->retries = 0; c->rto = RTO_INITIAL_MS; }
        else { tcp_emit(net, v6, src_ip, src6, dport, sport, ack, 0, TCP_RST, 0, 0, 0, 0); return; }
    } else if (seq_lt(c->snd_una, ack) && seq_le(ack, c->snd_nxt)) {
        UINT32 n = ack - c->snd_una;
        UINT32 data_in_flight = c->snd_nxt - c->snd_una - (c->fin_sent ? 1u : 0u);
        UINT32 acked = n < data_in_flight ? n : data_in_flight;
        int fin_acked = c->fin_sent && ack == c->snd_nxt;
        if (acked) {
            for (UINT32 i = 0; i + acked < c->tx_len; ++i) c->tx[i] = c->tx[i + acked];
            c->tx_len -= acked;
        }
        c->snd_una = ack; c->retries = 0; c->rto = RTO_INITIAL_MS;
        c->timer = (c->snd_nxt != c->snd_una) ? net->now + c->rto : 0;
        if (fin_acked) {
            if (c->state == TCP_FIN_WAIT_1) c->state = TCP_FIN_WAIT_2;
            else if (c->state == TCP_CLOSING) { c->state = TCP_TIME_WAIT; c->timer = net->now + TIME_WAIT_MS; }
            else if (c->state == TCP_LAST_ACK) { tcp_free(c, TCP_ERR_NONE); return; }
        }
    } else if (seq_lt(c->snd_nxt, ack)) {                              /* acknowledges something we never sent */
        tcp_ack(net, c);
        return;
    }
    c->peer_window = window;

    /* Data and FIN. */
    int need_ack = 0;
    if (dlen && (c->state == TCP_ESTABLISHED || c->state == TCP_FIN_WAIT_1 || c->state == TCP_FIN_WAIT_2)) {
        if (seq == c->rcv_nxt) {
            UINT32 room = CALDERA_TCP_BUFFER - c->rx_count, n = dlen < room ? dlen : room;
            for (UINT32 i = 0; i < n; ++i) c->rx[(c->rx_head + c->rx_count + i) % CALDERA_TCP_BUFFER] = data[i];
            c->rx_count += n; c->rcv_nxt += n; c->bytes_in += n;
            if (n < dlen) flags &= (UINT8)~TCP_FIN;                    /* we did not take all of it, so the FIN is not next yet */
        } else flags &= (UINT8)~TCP_FIN;                               /* out of order: drop it, and re-ACK what we expect */
        need_ack = 1;
    } else if (dlen) need_ack = 1;
    if ((flags & TCP_FIN) && seq + dlen == c->rcv_nxt) {
        c->rcv_nxt += 1; c->peer_closed = 1; need_ack = 1;
        if (c->state == TCP_ESTABLISHED) c->state = TCP_CLOSE_WAIT;
        else if (c->state == TCP_FIN_WAIT_1) c->state = TCP_CLOSING;
        else if (c->state == TCP_FIN_WAIT_2) { c->state = TCP_TIME_WAIT; c->timer = net->now + TIME_WAIT_MS; }
    }
    if (need_ack) tcp_ack(net, c);
    tcp_output(net, c);
}

int caldera_tcp_write(caldera_net *net, int conn, const void *data, UINT32 length) {
    caldera_tcp_conn *c = tcp_slot(net, conn);
    if (!c || (c->state != TCP_ESTABLISHED && c->state != TCP_CLOSE_WAIT) || c->fin_queued || (!data && length)) return -1;
    UINT32 room = CALDERA_TCP_BUFFER - c->tx_len, n = length < room ? length : room;
    copy(c->tx + c->tx_len, data, n);
    c->tx_len += n;
    tcp_output(net, c);
    return (int)n;
}

int caldera_tcp_read(caldera_net *net, int conn, void *buf, UINT32 capacity) {
    caldera_tcp_conn *c = tcp_slot(net, conn);
    if (!c || (!buf && capacity)) return -1;
    if (c->rx_count == 0) return (c->state == TCP_CLOSED || c->state == TCP_CLOSE_WAIT || c->state == TCP_LAST_ACK || c->peer_closed) && c->state != TCP_SYN_SENT && c->state != TCP_SYN_RECEIVED && c->state != TCP_LISTEN ? -1 : 0;
    UINT32 before_free = CALDERA_TCP_BUFFER - c->rx_count;
    UINT32 n = c->rx_count < capacity ? c->rx_count : capacity;
    UINT8 *out = buf;
    for (UINT32 i = 0; i < n; ++i) out[i] = c->rx[(c->rx_head + i) % CALDERA_TCP_BUFFER];
    c->rx_head = (c->rx_head + n) % CALDERA_TCP_BUFFER;
    c->rx_count -= n;
    if (before_free < c->mss && CALDERA_TCP_BUFFER - c->rx_count >= c->mss && c->state != TCP_CLOSED) tcp_ack(net, c);   /* window update */
    return (int)n;
}

void caldera_tcp_close(caldera_net *net, int conn) {
    caldera_tcp_conn *c = tcp_slot(net, conn);
    if (!c) return;
    if (c->state == TCP_LISTEN || c->state == TCP_SYN_SENT) { tcp_free(c, TCP_ERR_NONE); return; }
    if (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT) { c->fin_queued = 1; tcp_output(net, c); }
}

void caldera_tcp_abort(caldera_net *net, int conn) {
    caldera_tcp_conn *c = tcp_slot(net, conn);
    if (!c) return;
    if (c->state != TCP_CLOSED && c->state != TCP_LISTEN && c->state != TCP_SYN_SENT)
        tcp_emit(net, c->v6, c->remote_ip, c->remote6, c->local_port, c->remote_port, c->snd_nxt, c->rcv_nxt, TCP_RST | TCP_ACK, 0, 0, 0, 0);
    c->rx_count = 0;
    tcp_free(c, TCP_ERR_NONE);
}

caldera_tcp_state caldera_tcp_get_state(const caldera_net *net, int conn) {
    return conn >= 0 && conn < CALDERA_NET_TCP_CONNS ? net->tcp[conn].state : TCP_CLOSED;
}

static void tcp_timer(caldera_net *net, caldera_tcp_conn *c) {
    if (!c->timer || net->now < c->timer) return;
    if (c->state == TCP_TIME_WAIT) { tcp_free(c, TCP_ERR_NONE); return; }
    if (c->retries >= TCP_MAX_RETRIES) { tcp_free(c, TCP_ERR_TIMEOUT); return; }
    ++c->retries; ++c->retransmits;
    if (c->rto < RTO_MAX_MS) c->rto *= 2;
    c->timer = net->now + c->rto;
    if (c->state == TCP_SYN_SENT) tcp_send_syn(net, c, 0);
    else if (c->state == TCP_SYN_RECEIVED) tcp_send_syn(net, c, 1);
    else {
        UINT32 data_in_flight = c->snd_nxt - c->snd_una - (c->fin_sent ? 1u : 0u);
        if (data_in_flight) {                                     /* resend the oldest unacknowledged data */
            UINT32 n = data_in_flight < c->mss ? data_in_flight : c->mss;
            tcp_emit(net, c->v6, c->remote_ip, c->remote6, c->local_port, c->remote_port, c->snd_una, c->rcv_nxt, TCP_ACK | TCP_PSH, tcp_window(c), c->tx, n, 0);
        } else if (c->fin_sent) {
            tcp_emit(net, c->v6, c->remote_ip, c->remote6, c->local_port, c->remote_port, c->snd_nxt - 1, c->rcv_nxt, TCP_FIN | TCP_ACK, tcp_window(c), 0, 0, 0);
        }
    }
}

/* ---- input dispatch and timers ---- */
static int is_for_us(const caldera_net *net, UINT32 dst) {
    if (dst == net->ip && net->ip) return 1;
    if (dst == 0xFFFFFFFFu) return 1;
    if (net->ip && dst == subnet_broadcast(net)) return 1;
    return 0;
}

static void ip_input(caldera_net *net, const UINT8 *src_mac, const UINT8 *p, UINT32 len) {
    if (len < IP_HDR || (p[0] >> 4) != 4) return;
    UINT32 ihl = (UINT32)(p[0] & 0xF) * 4;
    UINT32 total = rd16(p + 2);
    if (ihl < IP_HDR || total < ihl || total > len) return;             /* trailing Ethernet padding is allowed, truncation is not */
    if (caldera_inet_checksum(p, ihl, 0) != 0) { ++net->stats.bad_checksum; return; }
    if ((rd16(p + 6) & 0x3FFF) != 0) { ++net->stats.dropped; return; }  /* a fragment: reassembly is not supported */
    if (p[8] == 0) return;
    UINT32 src = rd32(p + 12), dst = rd32(p + 16);
    int dhcp_phase = net->ip == 0 && (net->dhcp.state == DHCP_DISCOVERING || net->dhcp.state == DHCP_REQUESTING);
    if (!is_for_us(net, dst) && !dhcp_phase) return;
    if (net->ip && src != net->ip && ((src ^ net->ip) & net->mask) == 0 && src != 0 && src != 0xFFFFFFFFu && src != subnet_broadcast(net))
        arp_learn(net, src, src_mac);                                   /* an on-link peer just told us its MAC */
    const UINT8 *payload = p + ihl;
    UINT32 plen = total - ihl;
    if (p[9] == PROTO_ICMP) icmp_input(net, src, payload, plen);
    else if (p[9] == PROTO_UDP) udp_input(net, src, dst, payload, plen);
    else if (p[9] == PROTO_TCP && net->ip) tcp_input(net, 0, src, dst, 0, 0, payload, plen);
}

void caldera_net_input(caldera_net *net, const UINT8 *frame, UINT32 length, UINT64 now_ms) {
    net->now = now_ms;
    if (!frame || length < ETH_HDR || length > 2048) { ++net->stats.dropped; return; }
    ++net->stats.rx;
    UINT16 type = rd16(frame + 12);
    if (type == 0x86DD) { if (same_mac(frame, net->mac) || (frame[0] == 0x33 && frame[1] == 0x33)) caldera_net6_input(net, frame + 6, frame + ETH_HDR, length - ETH_HDR); return; }     /* IPv6: unicast or IPv6 multicast */
    if (!same_mac(frame, net->mac) && !same_mac(frame, BROADCAST)) return;   /* not addressed to us */
    if (type == ETH_ARP) arp_input(net, frame + ETH_HDR, length - ETH_HDR);
    else if (type == ETH_IP) ip_input(net, frame + 6, frame + ETH_HDR, length - ETH_HDR);
}

void caldera_net_tick(caldera_net *net, UINT64 now_ms) {
    net->now = now_ms;
    for (int i = 0; i < CALDERA_NET_ARP_ENTRIES; ++i)
        if (net->arp[i].valid && now_ms - net->arp[i].updated > ARP_LIFETIME_MS) net->arp[i].valid = 0;
    if (net->pending_len && now_ms - net->arp_asked_at >= ARP_RETRY_MS) arp_request(net, net->pending_hop);
    if ((net->dhcp.state == DHCP_DISCOVERING || net->dhcp.state == DHCP_REQUESTING) && now_ms - net->dhcp.sent >= 2000) {
        if (net->dhcp.attempts >= 6) net->dhcp.state = DHCP_FAILED;
        else dhcp_send(net, net->dhcp.state == DHCP_DISCOVERING ? 1 : 3);
    }
    for (int i = 0; i < CALDERA_NET_TCP_CONNS; ++i) tcp_timer(net, &net->tcp[i]);
    caldera_net6_tick(net, now_ms);
}
