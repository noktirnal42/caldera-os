#include "netutil.h"
/* host NAME [DNSSERVER]: look up an IPv4 address (default server 10.0.2.3, QEMU's resolver). Prints "NAME has address a.b.c.d" and exits 0;
 * 1 if the lookup failed or had no answer; 2 usage or no reply; 3 no permission for sockets. */
int main(int argc, char **argv) {
    if (argc < 2 || argc > 3) { eprintf("usage: host NAME [DNSSERVER]\n"); return 2; }
    uint32_t server = argc == 3 ? parse_ipv4(argv[2]) : 0x0A000203u, ip = 0;
    if (!server) { eprintf("host: bad server address\n"); return 2; }
    int r = resolve_name(argv[1], server, &ip);
    if (r == 3) { eprintf("host: this program may not use the network\n"); return 3; }
    if (r == 4) { eprintf("host: bad name\n"); return 2; }
    if (r == 2) { eprintf("host: no reply from the DNS server\n"); return 1; }
    if (r == 1) { eprintf("host: %s: no address\n", argv[1]); return 1; }
    printf("%s has address %d.%d.%d.%d\n", argv[1], (int)(ip >> 24), (int)(ip >> 16 & 255), (int)(ip >> 8 & 255), (int)(ip & 255));
    return 0;
}
