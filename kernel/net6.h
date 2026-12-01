#ifndef CALDERA_NET6_H
#define CALDERA_NET6_H
#include "../bootloader/uefi.h"
/* IPv6 for the network stack (kernel/net.c embeds this state and hands it every Ethernet frame of type 0x86DD): a link-local address from the MAC (EUI-64),
 * router discovery (router solicitation / advertisement) with SLAAC for a /64 prefix, neighbour discovery (neighbour solicitation and advertisement with a small cache),
 * ICMPv6 echo, and UDP over IPv6. Checksums (ICMPv6 and UDP pseudo-headers) are verified on receipt and generated on send. Hop limit 255 is required for every
 * neighbour/router message (RFC 4861 section 7.1), so off-link forgeries are ignored.
 * Deliberate limits: no TCP over IPv6, no DHCPv6 or RDNSS (DNS over IPv6 needs a configured server), no duplicate address detection, no extension headers
 * (such packets are dropped, so no fragments either), no path MTU discovery, no privacy addresses, one router, neighbour cache of 4, one ping outstanding. */
#define CALDERA_NET6_NC 4
#define CALDERA_NET6_UDP 2
#define CALDERA_NET6_UDP_PAYLOAD 1232u
struct caldera_net;
typedef struct { UINT8 ip[16]; UINT8 mac[6]; int valid; UINT64 updated; } caldera_nc_entry;
typedef struct { int open; UINT16 port; int ready; UINT8 src[16]; UINT16 src_port, length; UINT8 data[CALDERA_NET6_UDP_PAYLOAD]; } caldera_udp6_socket;
typedef struct {
    UINT8 ll[16];                                    /* the link-local address (always) */
    UINT8 addr[16]; int have_addr;                   /* the global address (SLAAC), once a router advertised a prefix */
    UINT8 prefix[16]; UINT8 prefix_len;
    UINT8 router[16]; UINT8 router_mac[6]; int have_router; UINT64 router_expires;
    caldera_nc_entry nc[CALDERA_NET6_NC];
    UINT8 pending[1280]; UINT32 pending_len; UINT8 pending_hop[16]; UINT64 ns_sent;
    UINT64 rs_sent; UINT32 rs_count; int started;
    struct { int pending; UINT16 id, seq; UINT64 sent, rtt; int got; } ping;
    caldera_udp6_socket udp[CALDERA_NET6_UDP];
    struct { UINT64 rx, tx, dropped, bad_checksum, ns_in, na_in, ra_in, echo_in, udp_in; } stats;
} caldera_net6;
void caldera_net6_init(struct caldera_net *net);                       /* derive the link-local address; call after the MAC is set */
void caldera_net6_start(struct caldera_net *net, UINT64 now_ms);       /* send a router solicitation (retried by tick) */
void caldera_net6_input(struct caldera_net *net, const UINT8 *src_mac, const UINT8 *p, UINT32 len);   /* the IPv6 packet after the Ethernet header */
void caldera_net6_tick(struct caldera_net *net, UINT64 now_ms);
/* Send an upper-layer payload (e.g. a TCP segment whose checksum was made with the source chosen by caldera_net6_pick_source). 1 if sent or parked for neighbour discovery. */
void caldera_net6_pick_source(struct caldera_net *net, const UINT8 dst[16], UINT8 src[16]);
int caldera_net6_send(struct caldera_net *net, const UINT8 dst[16], UINT8 next, const UINT8 *payload, UINT32 len);
int caldera_net6_ping(struct caldera_net *net, const UINT8 dst[16], UINT16 id, UINT16 seq, UINT32 payload_bytes);
int caldera_net6_ping_result(struct caldera_net *net, UINT64 *rtt_ms);
int caldera_udp6_open(struct caldera_net *net, UINT16 port);           /* socket index or -1 */
void caldera_udp6_close(struct caldera_net *net, int sock);
int caldera_udp6_send(struct caldera_net *net, int sock, const UINT8 dst[16], UINT16 dst_port, const void *data, UINT32 length);
int caldera_udp6_recv(struct caldera_net *net, int sock, void *buf, UINT32 capacity, UINT8 src[16], UINT16 *src_port);   /* length, 0 none, -1 error */
void caldera_net6_eui64(const UINT8 mac[6], UINT8 out_iid[8]);
UINT16 caldera_net6_checksum(const UINT8 src[16], const UINT8 dst[16], UINT8 next, const UINT8 *data, UINT32 len);       /* pseudo-header checksum, as written in the header */
#endif
