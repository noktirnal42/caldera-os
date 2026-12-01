#ifndef CALDERA_NET_H
#define CALDERA_NET_H
#include "../bootloader/uefi.h"
#include "net6.h"

/* A small IPv4 stack: Ethernet, ARP, ICMP echo, UDP, DHCP client, DNS (A records) and TCP (one outstanding window, no
 * congestion control). It does no I/O of its own: frames leave through a transmit callback, arrive through
 * caldera_net_input(), and time is passed in (milliseconds), so it runs unchanged against a virtio-net driver in the
 * kernel and against simulated networks in host tests. IPv4 addresses are host-order integers (10.0.2.15 = 0x0A00020F).
 * The stack's clock is whatever the caller last passed to input() or tick(): call caldera_net_tick() before first use and
 * regularly afterwards. Not thread-safe: one caller drives it (input, tick and the socket calls all from the same context).
 *
 * Deliberate limits: no IP fragmentation or reassembly (fragments are dropped), no IPv6, no TCP options other than MSS
 * (no window scaling, SACK or timestamps), in-order receive only (out-of-order segments are dropped and re-ACKed),
 * no zero-window probes beyond the retransmit timer, no DHCP lease renewal, ARP replies are not authenticated. */
#define CALDERA_NET_MTU 1500u
#define CALDERA_NET_FRAME_MAX 1514u
#define CALDERA_NET_ARP_ENTRIES 8
#define CALDERA_NET_UDP_SOCKETS 4
#define CALDERA_NET_TCP_CONNS 16
#define CALDERA_NET_UDP_PAYLOAD 1472u
#define CALDERA_TCP_BUFFER 4096u
#define CALDERA_TCP_MSS 1460u

#define CALDERA_IPV4(a, b, c, d) (((UINT32)(a) << 24) | ((UINT32)(b) << 16) | ((UINT32)(c) << 8) | (UINT32)(d))

typedef int (*caldera_net_tx_fn)(void *ctx, const UINT8 *frame, UINT32 length);   /* 0 on success */

typedef struct { UINT32 ip; UINT8 mac[6]; int valid; UINT64 updated; } caldera_arp_entry;
typedef struct {
    int open; UINT16 port; int ready;
    UINT32 src_ip; UINT16 src_port; UINT16 length;
    UINT8 data[CALDERA_NET_UDP_PAYLOAD];
} caldera_udp_socket;

typedef enum { TCP_CLOSED = 0, TCP_LISTEN, TCP_SYN_SENT, TCP_SYN_RECEIVED, TCP_ESTABLISHED, TCP_FIN_WAIT_1, TCP_FIN_WAIT_2,
               TCP_CLOSE_WAIT, TCP_CLOSING, TCP_LAST_ACK, TCP_TIME_WAIT } caldera_tcp_state;
enum { TCP_ERR_NONE = 0, TCP_ERR_RESET = 1, TCP_ERR_TIMEOUT = 2 };

typedef struct {
    caldera_tcp_state state;
    UINT16 local_port, remote_port; UINT32 remote_ip;
    int v6; UINT8 remote6[16];                                 /* an IPv6 connection: the peer is remote6 (remote_ip is unused) */
    UINT32 snd_una, snd_nxt, rcv_nxt, iss;
    UINT32 peer_window; UINT16 mss;
    UINT8 tx[CALDERA_TCP_BUFFER]; UINT32 tx_len;            /* unacknowledged then unsent bytes; the first (snd_nxt - snd_una) are in flight */
    UINT8 rx[CALDERA_TCP_BUFFER]; UINT32 rx_head, rx_count;
    int fin_queued, fin_sent, peer_closed;
    UINT64 timer; UINT32 rto, retries;                        /* retransmit deadline, backoff */
    int error;
    UINT32 bytes_in, bytes_out, retransmits;
} caldera_tcp_conn;

typedef enum { DHCP_IDLE = 0, DHCP_DISCOVERING, DHCP_REQUESTING, DHCP_BOUND, DHCP_FAILED } caldera_dhcp_state;

typedef struct caldera_net {
    caldera_net_tx_fn tx; void *tx_ctx;
    UINT8 mac[6];
    UINT32 ip, mask, gateway, dns;                            /* 0 until configured (statically or by DHCP) */
    UINT64 now;
    caldera_arp_entry arp[CALDERA_NET_ARP_ENTRIES];
    UINT8 pending[CALDERA_NET_FRAME_MAX]; UINT32 pending_len, pending_hop;   /* one packet waiting for an ARP answer */
    UINT64 arp_asked_at; UINT32 arp_asked_ip;
    caldera_udp_socket udp[CALDERA_NET_UDP_SOCKETS];
    caldera_tcp_conn tcp[CALDERA_NET_TCP_CONNS];
    UINT16 next_port; UINT32 isn_counter;
    struct { int pending; UINT16 id, seq; UINT64 sent, rtt; int got; } ping;
    struct { caldera_dhcp_state state; UINT32 xid, offered_ip, server; UINT64 sent; UINT32 attempts; } dhcp;
    caldera_net6 v6;                                          /* IPv6 (net6.c) */
    UINT8 txbuf[CALDERA_NET_FRAME_MAX + 64];
    struct { UINT64 rx, tx, dropped, bad_checksum, arp_requests, arp_replies, icmp_echo, udp, tcp_segments, tx_errors, rst_sent; } stats;
} caldera_net;

void caldera_net_init(caldera_net *net, const UINT8 mac[6], caldera_net_tx_fn tx, void *tx_ctx);
void caldera_net_configure(caldera_net *net, UINT32 ip, UINT32 mask, UINT32 gateway, UINT32 dns);
void caldera_net_input(caldera_net *net, const UINT8 *frame, UINT32 length, UINT64 now_ms);
void caldera_net_tick(caldera_net *net, UINT64 now_ms);       /* timers: DHCP, TCP retransmission, ARP expiry */

/* ICMP echo. One ping outstanding; poll caldera_net_ping_result for the reply. Returns 0 if the request could not be sent. */
int caldera_net_ping(caldera_net *net, UINT32 dst, UINT16 id, UINT16 seq, UINT32 payload_bytes);
int caldera_net_ping_result(caldera_net *net, UINT64 *rtt_ms);   /* 1 when the reply arrived */

int caldera_udp_open(caldera_net *net, UINT16 port);              /* socket index, or -1 */
void caldera_udp_close(caldera_net *net, int sock);
int caldera_udp_send(caldera_net *net, int sock, UINT32 dst_ip, UINT16 dst_port, const void *data, UINT32 length);
/* The next datagram: its length, 0 if none is waiting, -1 on a bad socket or a buffer too small (the datagram is dropped). */
int caldera_udp_recv(caldera_net *net, int sock, void *buf, UINT32 capacity, UINT32 *src_ip, UINT16 *src_port);

void caldera_dhcp_start(caldera_net *net, UINT64 now_ms);
caldera_dhcp_state caldera_dhcp_status(const caldera_net *net);

/* DNS: build an A query (returns its length or 0), and parse a response (pure functions). */
UINT32 caldera_dns_build_query(UINT8 *out, UINT32 capacity, UINT16 id, const char *name);
/* Returns 1 with *ip set for a usable answer, 0 for no answer (rcode in *rcode), -1 for a malformed or mismatched message. */
int caldera_dns_parse_response(const UINT8 *msg, UINT32 length, UINT16 id, UINT32 *ip, UINT32 *rcode);

int caldera_tcp_connect(caldera_net *net, UINT32 dst_ip, UINT16 dst_port);   /* connection index, or -1 */
int caldera_tcp_connect6(caldera_net *net, const UINT8 dst[16], UINT16 dst_port);   /* the same over IPv6 */
void caldera_net_tcp6_input(caldera_net *net, const UINT8 src[16], const UINT8 dst[16], const UINT8 *segment, UINT32 length);   /* called by net6.c for next header 6 */
int caldera_tcp_listen(caldera_net *net, UINT16 port);                         /* a listening slot that becomes the connection */
int caldera_tcp_write(caldera_net *net, int conn, const void *data, UINT32 length);  /* bytes accepted (may be fewer), -1 if not writable */
int caldera_tcp_read(caldera_net *net, int conn, void *buf, UINT32 capacity);        /* bytes read, 0 if none yet, -1 if closed with nothing left */
void caldera_tcp_close(caldera_net *net, int conn);                            /* orderly close: queued data is sent first */
void caldera_tcp_abort(caldera_net *net, int conn);                            /* send RST and free the slot */
caldera_tcp_state caldera_tcp_get_state(const caldera_net *net, int conn);

/* Pure helpers, exposed for tests. */
UINT16 caldera_inet_checksum(const void *data, UINT32 length, UINT32 initial);
#endif
