#include "netutil.h"
/* ping6 [-c COUNT] ADDRESS: send ICMPv6 echo requests and print the round trips. Without an argument, show the system's IPv6 addresses. Exit: 0 at least one reply,
 * 1 no reply, 2 usage, 3 no permission for the network, 4 no IPv6 address yet (no router advertisement seen). */
int main(int argc, char **argv) {
    int count = 3, i = 1; char b[40];
    caldera_net6_info info; int64_t ir = sys_netinfo6(&info);
    if (ir == CALDERA_E_PERM || ir == CALDERA_E_NONET) { eprintf("ping6: this program may not use the network\n"); return 3; }
    if (argc == 1) {
        if (ir < 0) { eprintf("ping6: no network\n"); return 4; }
        format_ipv6(info.link_local, b); printf("link-local %s\n", b);
        if (info.have_global) { format_ipv6(info.global, b); printf("global     %s\n", b); } else printf("global     none yet\n");
        if (info.have_router) { format_ipv6(info.router, b); printf("router     %s\n", b); }
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "-c")) { count = (int)atoi(argv[2]); i = 3; if (count < 1 || count > 20) { eprintf("ping6: bad count\n"); return 2; } }
    uint8_t dst[16]; if (i + 1 != argc || !parse_ipv6(argv[i], dst)) { eprintf("usage: ping6 [-c COUNT] ADDRESS\n"); return 2; }
    int replies = 0;
    for (int k = 0; k < count; ++k) {
        int64_t r = sys_ping6(dst, 2000);
        if (r == CALDERA_E_PERM || r == CALDERA_E_NONET) { eprintf("ping6: this program may not use the network\n"); return 3; }
        format_ipv6(dst, b);
        if (r >= 0) { ++replies; printf("reply from %s: time=%d ms\n", b, (int)r); } else printf("no reply from %s\n", b);
        if (k + 1 < count) sys_sleep(200);
    }
    return replies ? 0 : 1;
}
