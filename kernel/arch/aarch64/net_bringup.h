#ifndef CALDERA_ARM64_NET_BRINGUP_H
#define CALDERA_ARM64_NET_BRINGUP_H
#include "pmm.h"
typedef struct {
    UINT32 found;                 /* a virtio-net device was present and initialised */
    UINT32 dhcp_bound, ip, gateway, dns;
    UINT32 ping_ok; UINT64 ping_ms;
    UINT32 v6_addr, v6_ping_ok; UINT64 v6_ping_ms; UINT8 v6_global[16];   /* IPv6: a global address from the router advertisement (SLAAC), and an ICMPv6 echo to the gateway */
    int dns_result;               /* 0 not tried, 1 no reply, 2 valid reply without an address, 3 reply with an address */
    UINT32 dns_answer;
    int udp_result;               /* 0 skipped (no host server), 1 all datagrams echoed intact, -1 mismatch */
    UINT32 udp_datagrams;
    int tcp_result;               /* 0 skipped (no host server), 1 echoed intact and closed cleanly, -1 failure */
    UINT32 tcp_bytes;
    int http_result;              /* 0 skipped (no host server), 1 all four fetches correct, -1 failure */
    UINT32 http_bytes;
    UINT64 frames_rx, frames_tx, bad_checksums;
} caldera_net_report;
/* Bring the network up on QEMU's user-mode network (10.0.2.0/24): DHCP, ARP, ping the gateway, a DNS query, then UDP and
 * TCP echo and four HTTP fetches against servers the host test script starts on 10.0.2.2 (UDP 18081, TCP 18080, HTTP 18082). Without those servers the
 * UDP and TCP checks are skipped, not failed. Returns 1 if everything that was attempted worked. */
int caldera_net_bringup_test(caldera_pmm *pmm, caldera_net_report *report);
#endif
