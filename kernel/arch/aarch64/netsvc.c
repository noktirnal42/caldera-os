#include "netsvc.h"
#include "virtio_net.h"
#include "timer.h"
#include "task.h"
#include "process_kernel.h"
#include "../../net.h"
#include "../../lock.h"

#define VIRT_VIRTIO_BASE 0x0a000000ULL
#define VIRT_VIRTIO_STRIDE 0x200ULL
#define MAX_SOCKETS 8
#define DEFAULT_TIMEOUT_MS 30000u

typedef struct { volatile UINT8 *base; } mmio_t;
static UINT32 mmio_read(void *ctx, UINT32 off) { return *(volatile UINT32 *)(((mmio_t *)ctx)->base + off); }
static void mmio_write(void *ctx, UINT32 off, UINT32 v) { *(volatile UINT32 *)(((mmio_t *)ctx)->base + off) = v; }
static const caldera_virtio_ops VOPS = { mmio_read, mmio_write };
static mmio_t mmio;

typedef struct {
    int used, kind;                 /* CALDERA_SOCK_UDP / CALDERA_SOCK_TCP */
    int idx;                        /* UDP socket index or TCP connection index in the stack, -1 before bind/connect */
    int connecting;
    int listening; UINT16 lport; int pending;      /* listening socket: idx is the waiting stack slot, pending a connection moving through the handshake (-1 none) */
    UINT32 timeout_ms;              /* 0 = wait forever */
    int waiting; UINT64 since;      /* a blocking call is in progress, and when it began */
} sock_t;

static caldera_vnet vn;
static caldera_net net;
static caldera_pmm *svc_pmm;
static int active;
static UINT64 freq;
static sock_t socks[MAX_SOCKETS];
static char key_object;
static UINT16 next_ephemeral = 40000;

static UINT64 now_ms(void) { return caldera_counter_read() / (freq / 1000); }
static int tx_cb(void *ctx, const UINT8 *frame, UINT32 length) { (void)ctx; return caldera_vnet_send(&vn, frame, length) == VNET_OK ? 0 : -1; }

/* Move frames from the device into the stack and run its timers. The caller keeps interrupts masked. */
static void service_listeners(void);
static int pump_once(void) {
    static UINT8 frame[2048];
    UINT32 n; int got = 0;
    while (caldera_vnet_recv(&vn, frame, sizeof frame, &n)) { caldera_net_input(&net, frame, n, now_ms()); got = 1; }
    caldera_net_tick(&net, now_ms());
    service_listeners();
    return got;
}

/* One network state for the whole kernel image: the boot-time network test (net_bringup.c) runs before the service starts and after it has stopped, never at the same time. */
caldera_net *caldera_netsvc_storage(void) { return &net; }
int caldera_netsvc_active(void) { return active; }
UINT32 caldera_netsvc_ip(void) { return active ? net.ip : 0; }
UINT64 caldera_netsvc_sockets_open(void) { UINT64 n = 0; for (int i = 0; i < MAX_SOCKETS; ++i) n += socks[i].used; return n; }

int caldera_netsvc_start(caldera_pmm *pmm) {
    if (active) return 1;
    freq = caldera_counter_frequency();
    svc_pmm = pmm;
    int have = 0;
    for (UINT32 slot = 0; slot < 32 && !have; ++slot) {
        mmio.base = (volatile UINT8 *)(UINTN)(VIRT_VIRTIO_BASE + slot * VIRT_VIRTIO_STRIDE);
        UINT32 id = 0;
        if (caldera_virtio_probe(&VOPS, &mmio, &id, 0) == 1 && id == VIRTIO_ID_NET && caldera_vnet_init(&vn, &VOPS, &mmio, pmm) == VNET_OK) have = 1;
    }
    if (!have) return 0;
    caldera_net_init(&net, vn.mac, tx_cb, 0);
    caldera_net_tick(&net, now_ms());
    caldera_dhcp_start(&net, now_ms());
    UINT64 t0 = now_ms();
    while (now_ms() - t0 < 8000 && caldera_dhcp_status(&net) != DHCP_BOUND && caldera_dhcp_status(&net) != DHCP_FAILED) pump_once();
    if (caldera_dhcp_status(&net) != DHCP_BOUND) { caldera_vnet_shutdown(&vn); return 0; }
    for (int i = 0; i < MAX_SOCKETS; ++i) socks[i].used = 0;
    caldera_net6_start(&net, now_ms());                         /* IPv6: router solicitation; the address arrives with the advertisement */
    active = 1;
    return 1;
}

static void close_socket(int id);
void caldera_netsvc_stop(void) {
    if (!active) return;
    caldera_irq_flags f = caldera_irq_save();
    for (int i = 0; i < MAX_SOCKETS; ++i) if (socks[i].used) close_socket(i);
    active = 0;
    caldera_vnet_shutdown(&vn);
    caldera_irq_restore(f);
}

void caldera_netsvc_pump_task(void *ignored) {
    (void)ignored;
    while (active && caldera_process_running_count() > 0) {
        caldera_irq_flags f = caldera_irq_save();
        pump_once();
        caldera_irq_restore(f);
        caldera_task_wake(&key_object);                       /* sleeping socket calls look again */
        caldera_task_sleep(1);
    }
}

/* ---- sockets ---- */
static sock_t *get(int id) { return active && id >= 0 && id < MAX_SOCKETS && socks[id].used ? &socks[id] : 0; }

static int s_socket(int type) {
    if (!active) return CALDERA_E_NONET;
    for (int i = 0; i < MAX_SOCKETS; ++i) if (!socks[i].used) {
        socks[i].used = 1; socks[i].kind = type; socks[i].idx = -1; socks[i].connecting = 0; socks[i].listening = 0; socks[i].pending = -1; socks[i].timeout_ms = DEFAULT_TIMEOUT_MS; socks[i].waiting = 0;
        return i;
    }
    return CALDERA_E_MFILE;
}
static void close_socket(int id) {
    sock_t *s = get(id);
    if (!s) return;
    if (s->listening) {
        if (s->idx >= 0 && caldera_tcp_get_state(&net, s->idx) == TCP_LISTEN) caldera_tcp_abort(&net, s->idx);
        if (s->pending >= 0) caldera_tcp_abort(&net, s->pending);
        s->used = 0; s->listening = 0;
        return;
    }
    if (s->idx >= 0) {
        if (s->kind == CALDERA_SOCK_UDP6) caldera_udp6_close(&net, s->idx);
        else if (s->kind == CALDERA_SOCK_UDP) caldera_udp_close(&net, s->idx);
        else if (caldera_tcp_get_state(&net, s->idx) == TCP_ESTABLISHED || caldera_tcp_get_state(&net, s->idx) == TCP_CLOSE_WAIT) caldera_tcp_close(&net, s->idx);
        else caldera_tcp_abort(&net, s->idx);
    }
    s->used = 0;
}
/* Called before returning "would block": starts the clock, or reports that it ran out. */
static int would_block(sock_t *s) {
    UINT64 t = now_ms();
    if (!s->waiting) { s->waiting = 1; s->since = t; return CALDERA_E_AGAIN; }
    if (s->timeout_ms && t - s->since >= s->timeout_ms) { s->waiting = 0; return CALDERA_E_TIMEDOUT; }
    return CALDERA_E_AGAIN;
}
static int done(sock_t *s, int r) { s->waiting = 0; return r; }

static int s_bind(int id, UINT16 port) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if ((s->kind != CALDERA_SOCK_UDP && s->kind != CALDERA_SOCK_UDP6) || s->idx >= 0) return CALDERA_E_INVAL;
    int u = s->kind == CALDERA_SOCK_UDP6 ? caldera_udp6_open(&net, port) : caldera_udp_open(&net, port);
    if (u < 0) return CALDERA_E_NOSPC;
    s->idx = u;
    return 0;
}
static int s_connect(int id, UINT32 ip, UINT16 port, const void **key) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_TCP) return CALDERA_E_INVAL;
    if (!s->connecting) {
        if (s->idx >= 0) return CALDERA_E_INVAL;
        int c = caldera_tcp_connect(&net, ip, port);
        if (c < 0) return CALDERA_E_NOSPC;
        s->idx = c; s->connecting = 1;
    }
    caldera_tcp_state st = caldera_tcp_get_state(&net, s->idx);
    if (st == TCP_ESTABLISHED) return done(s, 0);
    if (st == TCP_SYN_SENT) { *key = &key_object; return would_block(s); }
    int err = net.tcp[s->idx].error;
    s->connecting = 0; s->idx = -1;
    return done(s, err == TCP_ERR_TIMEOUT ? CALDERA_E_TIMEDOUT : CALDERA_E_CONNREFUSED);
}
static int s_connect6(int id, const UINT8 ip[16], UINT16 port, const void **key) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_TCP) return CALDERA_E_INVAL;
    if (!s->connecting) {
        if (s->idx >= 0) return CALDERA_E_INVAL;
        int c = caldera_tcp_connect6(&net, ip, port);
        if (c < 0) return CALDERA_E_NOSPC;
        s->idx = c; s->connecting = 1;
    }
    caldera_tcp_state st = caldera_tcp_get_state(&net, s->idx);
    if (st == TCP_ESTABLISHED) return done(s, 0);
    if (st == TCP_SYN_SENT) { *key = &key_object; return would_block(s); }
    int err = net.tcp[s->idx].error;
    s->connecting = 0; s->idx = -1;
    return done(s, err == TCP_ERR_TIMEOUT ? CALDERA_E_TIMEDOUT : CALDERA_E_CONNREFUSED);
}
static int s_sendto(int id, const void *data, UINT32 length, UINT32 ip, UINT16 port) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_UDP) return CALDERA_E_INVAL;
    if (s->idx < 0) {                                           /* an unbound socket gets a port of its own on first send */
        int u = -1;
        for (int tries = 0; tries < 50 && u < 0; ++tries) { u = caldera_udp_open(&net, next_ephemeral); if (++next_ephemeral < 40000) next_ephemeral = 40000; }
        if (u < 0) return CALDERA_E_NOSPC;
        s->idx = u;
    }
    return caldera_udp_send(&net, s->idx, ip, port, data, length) == 0 ? (int)length : CALDERA_E_IO;
}
static int s_recvfrom(int id, void *buf, UINT32 cap, UINT32 *ip, UINT16 *port, const void **key) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_UDP || s->idx < 0) return CALDERA_E_INVAL;
    int n = caldera_udp_recv(&net, s->idx, buf, cap, ip, port);
    if (n > 0) return done(s, n);
    if (n < 0) return done(s, CALDERA_E_INVAL);                  /* the datagram did not fit in the caller's buffer and was dropped */
    *key = &key_object;
    return would_block(s);
}
static int s_sendto6(int id, const void *data, UINT32 length, const UINT8 ip[16], UINT16 port) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_UDP6) return CALDERA_E_INVAL;
    if (s->idx < 0) { int u = -1; for (int tries = 0; tries < 50 && u < 0; ++tries) { u = caldera_udp6_open(&net, next_ephemeral); if (++next_ephemeral < 40000) next_ephemeral = 40000; } if (u < 0) return CALDERA_E_NOSPC; s->idx = u; }
    return caldera_udp6_send(&net, s->idx, ip, port, data, length) >= 0 ? (int)length : CALDERA_E_IO;
}
static int s_recvfrom6(int id, void *buf, UINT32 cap, UINT8 ip[16], UINT16 *port, const void **key) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_UDP6 || s->idx < 0) return CALDERA_E_INVAL;
    int n = caldera_udp6_recv(&net, s->idx, buf, cap, ip, port);
    if (n > 0) return done(s, n);
    if (n < 0) return done(s, CALDERA_E_INVAL);
    *key = &key_object;
    return would_block(s);
}
static struct { int waiting; UINT64 since; } ping6_state;
static int s_ping6(const UINT8 dst[16], UINT32 timeout_ms, const void **key) {
    if (!active) return CALDERA_E_NONET;
    UINT64 rtt;
    if (!ping6_state.waiting) { ping6_state.waiting = 1; ping6_state.since = now_ms(); caldera_net6_ping(&net, dst, 0xCA1F, 1, 32); }
    if (caldera_net6_ping_result(&net, &rtt)) { ping6_state.waiting = 0; return (int)rtt; }
    if (now_ms() - ping6_state.since >= (timeout_ms ? timeout_ms : 3000)) { ping6_state.waiting = 0; return CALDERA_E_TIMEDOUT; }
    *key = &key_object; return CALDERA_E_AGAIN;
}
static void s_info6(caldera_net6_info *info) {
    for (int i = 0; i < 16; ++i) { info->global[i] = net.v6.addr[i]; info->link_local[i] = net.v6.ll[i]; info->router[i] = net.v6.router[i]; }
    info->have_global = (UINT32)net.v6.have_addr; info->have_router = (UINT32)net.v6.have_router;
}
static int s_timeout(int id, UINT32 ms) { sock_t *s = get(id); if (!s) return CALDERA_E_BADHANDLE; s->timeout_ms = ms; return 0; }

/* A listening socket's stack slot becomes the connection when a peer arrives; move it aside as `pending` and re-arm the port straight away. */
static void service_listeners(void) {
    for (int i = 0; i < MAX_SOCKETS; ++i) {
        sock_t *s = &socks[i];
        if (!s->used || !s->listening) continue;
        if (s->pending >= 0) {                                   /* a handshake that never finished frees itself */
            caldera_tcp_state st = caldera_tcp_get_state(&net, s->pending);
            if (st == TCP_CLOSED) s->pending = -1;
        }
        if (s->idx >= 0 && s->pending < 0 && caldera_tcp_get_state(&net, s->idx) != TCP_LISTEN) { s->pending = s->idx; s->idx = -1; }
        if (s->idx < 0) s->idx = caldera_tcp_listen(&net, s->lport);       /* -1 if every slot is busy: tried again next time */
    }
}
static int s_listen(int id, UINT16 port) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_TCP || s->idx >= 0 || s->listening) return CALDERA_E_INVAL;
    int c = caldera_tcp_listen(&net, port);
    if (c < 0) return CALDERA_E_NOSPC;                           /* the port is taken, or no connection slot is free */
    s->idx = c; s->listening = 1; s->lport = port; s->pending = -1;
    return 0;
}
static int s_accept(int id, int *new_id, const void **key) {
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (!s->listening) return CALDERA_E_INVAL;
    service_listeners();
    if (s->pending >= 0 && caldera_tcp_get_state(&net, s->pending) == TCP_ESTABLISHED) {
        int n = s_socket(CALDERA_SOCK_TCP);
        if (n < 0) return done(s, n);                            /* out of sockets: the connection stays queued */
        socks[n].idx = s->pending; s->pending = -1;
        service_listeners();
        *new_id = n;
        return done(s, 0);
    }
    *key = &key_object;
    return would_block(s);
}

/* Stream and datagram sockets as file descriptors. */
static int v_read(void *ctx, int id, void *buf, UINT32 length) {
    (void)ctx;
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind == CALDERA_SOCK_UDP) { const void *k; UINT32 ip; UINT16 port; return s_recvfrom(id, buf, length, &ip, &port, &k); }
    if (s->idx < 0) return CALDERA_E_INVAL;
    int n = caldera_tcp_read(&net, s->idx, buf, length);
    if (n > 0) return done(s, n);
    if (n < 0) return done(s, net.tcp[s->idx].error == TCP_ERR_NONE ? 0 : CALDERA_E_CONNREFUSED);   /* closed by the peer: end of stream (or reset) */
    return would_block(s);
}
static int v_write(void *ctx, int id, const void *buf, UINT32 length) {
    (void)ctx;
    sock_t *s = get(id);
    if (!s) return CALDERA_E_BADHANDLE;
    if (s->kind != CALDERA_SOCK_TCP || s->idx < 0) return CALDERA_E_INVAL;
    caldera_tcp_state st = caldera_tcp_get_state(&net, s->idx);
    if (st == TCP_SYN_SENT) return would_block(s);
    if (st != TCP_ESTABLISHED && st != TCP_CLOSE_WAIT) return done(s, CALDERA_E_PIPE);
    int w = caldera_tcp_write(&net, s->idx, buf, length);
    if (w > 0) return done(s, w);
    if (w < 0) return done(s, CALDERA_E_PIPE);
    return would_block(s);
}
int caldera_netsvc_sock_ready(void *ctx, int id, UINT32 events) {
    (void)ctx;
    sock_t *s = get(id);
    if (!s) return CALDERA_POLLNVAL;
    UINT32 r = 0;
    if (s->kind == CALDERA_SOCK_UDP) {
        if (s->idx >= 0 && net.udp[s->idx].ready) r |= CALDERA_POLLIN;
        return (int)(r | (events & CALDERA_POLLOUT));
    }
    if (s->listening) {
        service_listeners();
        if (s->pending >= 0 && caldera_tcp_get_state(&net, s->pending) == TCP_ESTABLISHED) r |= CALDERA_POLLIN;
        return (int)r;
    }
    if (s->idx < 0) return CALDERA_POLLHUP;
    const caldera_tcp_conn *c = &net.tcp[s->idx];
    if (c->error != TCP_ERR_NONE) r |= CALDERA_POLLERR;
    if (c->rx_count > 0 || c->peer_closed || c->state == TCP_CLOSED) r |= CALDERA_POLLIN;      /* data, or an end of stream/reset to read */
    if (c->state == TCP_CLOSED || (c->peer_closed && c->rx_count == 0)) r |= CALDERA_POLLHUP;
    if ((c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT) && c->tx_len < CALDERA_TCP_BUFFER) r |= CALDERA_POLLOUT;
    return (int)(r & (events | CALDERA_POLLERR | CALDERA_POLLHUP));
}
static void v_close(void *ctx, int id) { (void)ctx; close_socket(id); }

static const caldera_net_ops NOPS = { s_socket, s_bind, s_connect, s_sendto, s_recvfrom, s_timeout, s_listen, s_accept, s_sendto6, s_recvfrom6, s_connect6, s_ping6, s_info6 };
const caldera_net_ops *caldera_netsvc_ops(void) { return active ? &NOPS : 0; }
void caldera_netsvc_attach(caldera_vfs *v) { caldera_vfs_set_sockets(v, v_read, v_write, v_close, &key_object); }
