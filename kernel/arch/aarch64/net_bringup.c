#include "net_bringup.h"
#include "virtio_net.h"
#include "timer.h"
#include "../../net.h"
#include "../../http.h"

#define VIRT_VIRTIO_BASE 0x0a000000ULL
#define VIRT_VIRTIO_STRIDE 0x200ULL
#define HOST_IP CALDERA_IPV4(10, 0, 2, 2)
#define HOST_UDP_PORT 18081
#define HOST_TCP_PORT 18080
#define HOST_HTTP_PORT 18082

typedef struct { volatile UINT8 *base; } mmio_t;
static UINT32 mmio_read(void *ctx, UINT32 off) { return *(volatile UINT32 *)(((mmio_t *)ctx)->base + off); }
static void mmio_write(void *ctx, UINT32 off, UINT32 v) { *(volatile UINT32 *)(((mmio_t *)ctx)->base + off) = v; }
static const caldera_virtio_ops OPS = { mmio_read, mmio_write };

static caldera_vnet vn;
extern caldera_net *caldera_netsvc_storage(void);
#define net (*caldera_netsvc_storage())          /* shares the network service's state (see netsvc.c): they never run together */
static UINT64 freq;

static UINT64 now_ms(void) { return caldera_counter_read() / (freq / 1000); }
static int tx_cb(void *ctx, const UINT8 *frame, UINT32 length) { (void)ctx; return caldera_vnet_send(&vn, frame, length) == VNET_OK ? 0 : -1; }

static void pump(void) {
    static UINT8 frame[2048];
    UINT32 n;
    while (caldera_vnet_recv(&vn, frame, sizeof frame, &n)) caldera_net_input(&net, frame, n, now_ms());
    caldera_net_tick(&net, now_ms());
}

static void pause_ms(UINT64 ms) { UINT64 t = now_ms(); while (now_ms() - t < ms) pump(); }

static UINT8 pat(UINT32 i, UINT8 salt) { return (UINT8)(i * 31 + (i >> 8) * 7 + salt); }

static int tcp_echo_test(UINT32 *bytes) {
    int c = caldera_tcp_connect(&net, HOST_IP, HOST_TCP_PORT);
    if (c < 0) return -1;
    UINT64 t0 = now_ms();
    while (now_ms() - t0 < 3000 && caldera_tcp_get_state(&net, c) == TCP_SYN_SENT) pump();
    if (caldera_tcp_get_state(&net, c) != TCP_ESTABLISHED) return 0;       /* refused or silent: no host server, skip */
    /* The host server greets us, then echoes everything until we close. */
    static const char banner[] = "CALDERA-HOST-SERVER\n";
    UINT8 buf[2048];
    UINT32 have = 0;
    t0 = now_ms();
    while (have < sizeof banner - 1 && now_ms() - t0 < 3000) {
        pump();
        int n = caldera_tcp_read(&net, c, buf + have, (UINT32)(sizeof banner - 1 - have));
        if (n > 0) have += (UINT32)n;
        if (n < 0) break;
    }
    if (have != sizeof banner - 1) return -1;
    for (UINT32 i = 0; i < have; ++i) if (buf[i] != (UINT8)banner[i]) return -1;
    enum { TOTAL = 20000 };
    UINT32 sent = 0, got = 0;
    t0 = now_ms();
    while (got < TOTAL && now_ms() - t0 < 10000) {
        if (sent < TOTAL) {                                                   /* send in slices, read whatever has come back */
            UINT8 slice[1000];
            UINT32 n = TOTAL - sent < sizeof slice ? TOTAL - sent : (UINT32)sizeof slice;
            for (UINT32 i = 0; i < n; ++i) slice[i] = pat(sent + i, 5);
            int w = caldera_tcp_write(&net, c, slice, n);
            if (w > 0) sent += (UINT32)w;
        }
        pump();
        int r;
        while ((r = caldera_tcp_read(&net, c, buf, sizeof buf)) > 0) {
            for (int i = 0; i < r; ++i) if (buf[i] != pat(got + (UINT32)i, 5)) return -1;   /* every echoed byte is checked */
            got += (UINT32)r;
        }
        if (r < 0) break;
    }
    if (got != TOTAL) return -1;
    caldera_tcp_close(&net, c);
    t0 = now_ms();
    while (now_ms() - t0 < 4000 && caldera_tcp_get_state(&net, c) != TCP_CLOSED) pump();
    *bytes = got;
    return caldera_tcp_get_state(&net, c) == TCP_CLOSED && net.tcp[c].error == TCP_ERR_NONE ? 1 : -1;
}

static int udp_echo_test(UINT32 *count) {
    int s = caldera_udp_open(&net, 5000);
    if (s < 0) return -1;
    static const UINT32 sizes[] = { 1, 100, 512, 1000, 1472 };
    UINT8 out[1472], in[1472];
    for (UINT32 k = 0; k < sizeof sizes / sizeof sizes[0]; ++k) {
        for (UINT32 i = 0; i < sizes[k]; ++i) out[i] = pat(i, (UINT8)k);
        int got = 0;
        for (int attempt = 0; attempt < 3 && !got; ++attempt) {              /* UDP may lose the first datagram while ARP settles */
            caldera_udp_send(&net, s, HOST_IP, HOST_UDP_PORT, out, sizes[k]);
            UINT64 t0 = now_ms();
            while (now_ms() - t0 < 700 && !got) {
                pump();
                UINT32 ip; UINT16 port;
                int n = caldera_udp_recv(&net, s, in, sizeof in, &ip, &port);
                if (n < 0) { caldera_udp_close(&net, s); return -1; }
                if (n > 0) {
                    if ((UINT32)n != sizes[k] || ip != HOST_IP || port != HOST_UDP_PORT) { caldera_udp_close(&net, s); return -1; }
                    for (UINT32 i = 0; i < sizes[k]; ++i) if (in[i] != out[i]) { caldera_udp_close(&net, s); return -1; }
                    got = 1;
                }
            }
        }
        if (!got) { caldera_udp_close(&net, s); return k == 0 ? 0 : -1; }      /* no answer to the first one: no server */
        ++*count;
    }
    caldera_udp_close(&net, s);
    return 1;
}

typedef struct { UINT8 *buf; UINT32 cap, len; int overflow; } sink_t;
static int sink_body(void *ctx, const UINT8 *d, UINT32 n) {
    sink_t *s = ctx;
    if (s->len + n > s->cap) { s->overflow = 1; return 1; }
    for (UINT32 i = 0; i < n; ++i) s->buf[s->len + i] = d[i];
    s->len += n;
    return 0;
}

/* One GET over a fresh TCP connection: 1 = the response parsed completely (status in *status), 0 = no server, -1 = failure. */
static int http_fetch(const char *path, UINT8 *buf, UINT32 cap, UINT32 *len, int *status) {
    char req[256];
    UINT32 rn = caldera_http_build_get(req, sizeof req, "10.0.2.2", path);
    if (!rn) return -1;
    int c = caldera_tcp_connect(&net, HOST_IP, HOST_HTTP_PORT);
    if (c < 0) return -1;
    UINT64 t0 = now_ms();
    while (now_ms() - t0 < 3000 && caldera_tcp_get_state(&net, c) == TCP_SYN_SENT) pump();
    if (caldera_tcp_get_state(&net, c) != TCP_ESTABLISHED) return 0;
    UINT32 sent = 0;
    while (sent < rn && now_ms() - t0 < 6000) { int w = caldera_tcp_write(&net, c, req + sent, rn - sent); if (w > 0) sent += (UINT32)w; pump(); }
    if (sent != rn) { caldera_tcp_abort(&net, c); return -1; }
    sink_t sink = { buf, cap, 0, 0 };
    caldera_http_parser p;
    caldera_http_parser_init(&p, sink_body, &sink, 0);
    int result = HTTP_NEED_MORE;
    UINT8 chunk[1500];
    t0 = now_ms();
    while (result == HTTP_NEED_MORE && now_ms() - t0 < 15000) {
        pump();
        int n = caldera_tcp_read(&net, c, chunk, sizeof chunk);
        if (n > 0) result = caldera_http_parser_feed(&p, chunk, (UINT32)n);
        else if (n < 0) { result = caldera_http_parser_eof(&p); break; }            /* the server closed the connection */
    }
    *status = p.status; *len = sink.len;
    caldera_tcp_close(&net, c);
    t0 = now_ms();
    while (now_ms() - t0 < 4000 && caldera_tcp_get_state(&net, c) != TCP_CLOSED) pump();
    caldera_tcp_abort(&net, c);
    return result == HTTP_COMPLETE && !sink.overflow ? 1 : -1;
}

static int http_test(caldera_pmm *pmm, UINT32 *total) {
    UINT8 *buf = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(pmm, 32);           /* 128 KiB for response bodies */
    if (!buf) return -1;
    int result = 1, status = 0;
    UINT32 len = 0;
    int r = http_fetch("/hello", buf, 32 * 4096, &len, &status);
    if (r == 0) { caldera_pmm_free_range(pmm, (UINT64)(UINTN)buf, 32); return 0; }          /* no HTTP server on the host */
    static const char hello[] = "Hello from the Caldera host server\n";
    int ok = r == 1 && status == 200 && len == sizeof hello - 1;
    for (UINT32 i = 0; ok && i < len; ++i) ok = buf[i] == (UINT8)hello[i];
    if (ok) *total += len;
    /* chunked: ten + ten + 3000 + three bytes, framed with chunk extensions and a trailer */
    r = ok ? http_fetch("/chunked", buf, 32 * 4096, &len, &status) : -1;
    ok = ok && r == 1 && status == 200 && len == 3023;
    static const char first[] = "chunk-one|chunk-two|";
    for (UINT32 i = 0; ok && i < 20; ++i) ok = buf[i] == (UINT8)first[i];
    for (UINT32 i = 20; ok && i < 3020; ++i) ok = buf[i] == 'x';
    ok = ok && buf[3020] == 'e' && buf[3021] == 'n' && buf[3022] == 'd';
    if (ok) *total += len;
    /* a 100 KB body through TCP's small window, every byte checked */
    r = ok ? http_fetch("/big", buf, 32 * 4096, &len, &status) : -1;
    ok = ok && r == 1 && status == 200 && len == 100000;
    for (UINT32 i = 0; ok && i < len; ++i) ok = buf[i] == (UINT8)(i * 7 + (i >> 8));
    if (ok) *total += len;
    /* an error status still parses, and the body is delivered */
    r = ok ? http_fetch("/missing", buf, 32 * 4096, &len, &status) : -1;
    ok = ok && r == 1 && status == 404 && len == 13;
    if (!ok) result = -1;
    caldera_pmm_free_range(pmm, (UINT64)(UINTN)buf, 32);
    return result;
}

int caldera_net_bringup_test(caldera_pmm *pmm, caldera_net_report *rep) {
    caldera_net_report r = {0};
    UINT64 free0 = caldera_pmm_free_count(pmm);
    freq = caldera_counter_frequency();
    int ok = 1, have_dev = 0;
    mmio_t m;
    for (UINT32 slot = 0; slot < 32 && !have_dev; ++slot) {
        m.base = (volatile UINT8 *)(UINTN)(VIRT_VIRTIO_BASE + slot * VIRT_VIRTIO_STRIDE);
        UINT32 id = 0;
        if (caldera_virtio_probe(&OPS, &m, &id, 0) == 1 && id == VIRTIO_ID_NET && caldera_vnet_init(&vn, &OPS, &m, pmm) == VNET_OK) have_dev = 1;
    }
    if (!have_dev) { if (rep) *rep = r; return 0; }
    r.found = 1;
    caldera_net_init(&net, vn.mac, tx_cb, 0);
    caldera_net_tick(&net, now_ms());

    caldera_dhcp_start(&net, now_ms());
    UINT64 t0 = now_ms();
    while (now_ms() - t0 < 8000 && caldera_dhcp_status(&net) != DHCP_BOUND && caldera_dhcp_status(&net) != DHCP_FAILED) pump();
    r.dhcp_bound = caldera_dhcp_status(&net) == DHCP_BOUND;
    r.ip = net.ip; r.gateway = net.gateway; r.dns = net.dns;
    ok = r.dhcp_bound && net.ip == CALDERA_IPV4(10, 0, 2, 15) && net.gateway == CALDERA_IPV4(10, 0, 2, 2) && net.mask == 0xFFFFFF00u;

    for (int attempt = 0; ok && attempt < 4 && !r.ping_ok; ++attempt) {      /* the first ping waits for ARP; retry rather than depend on timing */
        caldera_net_ping(&net, net.gateway, 0xCA1D, (UINT16)(attempt + 1), 32);
        UINT64 s0 = now_ms();
        while (now_ms() - s0 < 1000 && !r.ping_ok) { pump(); r.ping_ok = (UINT32)caldera_net_ping_result(&net, &r.ping_ms); }
    }
    ok = ok && r.ping_ok;
    if (ok) {                                                                                  /* IPv6 (informational): router discovery, SLAAC, then ping the QEMU gateway fec0::2 */
        caldera_net6_start(&net, now_ms());
        UINT64 s6 = now_ms(); while (now_ms() - s6 < 3000 && !net.v6.have_addr) pump();
        r.v6_addr = (UINT32)net.v6.have_addr; for (int i = 0; i < 16; ++i) r.v6_global[i] = net.v6.addr[i];
        UINT8 gw6[16] = { 0xFE, 0xC0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 };
        for (int attempt = 0; r.v6_addr && attempt < 4 && !r.v6_ping_ok; ++attempt) {
            caldera_net6_ping(&net, gw6, 0xCA1E, (UINT16)(attempt + 1), 32);
            UINT64 s0 = now_ms(); while (now_ms() - s0 < 1000 && !r.v6_ping_ok) { pump(); r.v6_ping_ok = (UINT32)caldera_net6_ping_result(&net, &r.v6_ping_ms); }
        }
    }

    if (ok && net.dns) {                                                     /* the host may have no upstream resolver: any valid reply counts */
        int s = caldera_udp_open(&net, 5353);
        UINT8 q[128], resp[512];
        UINT32 qn = caldera_dns_build_query(q, sizeof q, 0x4242, "example.com");
        r.dns_result = 1;
        for (int attempt = 0; s >= 0 && attempt < 2 && r.dns_result == 1; ++attempt) {
            caldera_udp_send(&net, s, net.dns, 53, q, qn);
            UINT64 s0 = now_ms();
            while (now_ms() - s0 < 3000 && r.dns_result == 1) {
                pump();
                int n = caldera_udp_recv(&net, s, resp, sizeof resp, 0, 0);
                if (n > 0) {
                    UINT32 ip = 0, rc = 0;
                    int p = caldera_dns_parse_response(resp, (UINT32)n, 0x4242, &ip, &rc);
                    if (p == 1) { r.dns_result = 3; r.dns_answer = ip; } else if (p == 0) r.dns_result = 2;
                }
            }
        }
        if (s >= 0) caldera_udp_close(&net, s);
    }
    if (ok) { r.udp_result = udp_echo_test(&r.udp_datagrams); ok = r.udp_result >= 0; }
    if (ok) { r.tcp_result = tcp_echo_test(&r.tcp_bytes); ok = r.tcp_result >= 0; }
    if (ok) { r.http_result = http_test(pmm, &r.http_bytes); ok = r.http_result >= 0; }
    r.frames_rx = vn.rx_frames; r.frames_tx = vn.tx_frames; r.bad_checksums = net.stats.bad_checksum;
    caldera_vnet_shutdown(&vn);
    if (rep) *rep = r;
    return ok && caldera_pmm_free_count(pmm) == free0;
}
