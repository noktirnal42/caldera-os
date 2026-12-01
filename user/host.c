#include "netutil.h"
/* host -a NAME [DNSSERVER]: the IPv6 (AAAA) address of a name.
 * host [-6] NAME [DNSSERVER]: with -6 the query travels over IPv6 (default server fec0::3, QEMU's resolver).
 * host NAME [DNSSERVER]: look up an IPv4 address (default server 10.0.2.3, QEMU's resolver). Prints "NAME has address a.b.c.d" and exits 0;
 * 1 if the lookup failed or had no answer; 2 usage or no reply; 3 no permission for sockets. */
int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "-a")) {                        /* host -a NAME [DNSSERVER]: the IPv6 (AAAA) address */
        uint32_t server = argc == 4 ? parse_ipv4(argv[3]) : 0x0A000203u; uint8_t a6[16], b[40];
        if (argc > 4 || !server) { eprintf("usage: host -a NAME [DNSSERVER]\n"); return 2; }
        int r = resolve_aaaa(argv[2], server, 0, a6);
        if (r == 3) { eprintf("host: this program may not use the network\n"); return 3; }
        if (r == 4) { eprintf("host: bad name\n"); return 2; }
        if (r == 2) { eprintf("host: no reply from the DNS server\n"); return 1; }
        if (r == 1) { eprintf("host: %s: no IPv6 address\n", argv[2]); return 1; }
        format_ipv6(a6, (char *)b); printf("%s has IPv6 address %s\n", argv[2], (char *)b);
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "-6")) {
        uint8_t server[16] = { 0xFE, 0xC0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3 }; uint32_t ip = 0;
        if (argc < 3 || argc > 4 || (argc == 4 && !parse_ipv6(argv[3], server))) { eprintf("usage: host -6 NAME [DNSSERVER6]\n"); return 2; }
        int r = resolve_name6(argv[2], server, &ip);
        if (r == 3) { eprintf("host: this program may not use the network\n"); return 3; }
        if (r == 4) { eprintf("host: bad name\n"); return 2; }
        if (r == 2) { eprintf("host: no reply from the DNS server (over IPv6)\n"); return 1; }
        if (r == 1) { eprintf("host: %s: no address\n", argv[2]); return 1; }
        printf("%s has address %d.%d.%d.%d (asked over IPv6)\n", argv[2], (int)(ip >> 24), (int)(ip >> 16 & 255), (int)(ip >> 8 & 255), (int)(ip & 255));
        return 0;
    }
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
