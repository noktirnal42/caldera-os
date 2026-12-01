#include "netutil.h"
/* nc IP PORT (IP may be an IPv6 address such as fec0::2): connect over TCP, send standard input until it ends, then print everything the peer sends until it closes. (Half duplex:
 * there is no way yet to wait on two descriptors at once.) Exit status: 0 ok, 1 connection failed, 2 usage, 3 no permission for sockets. */
int main(int argc, char **argv) {
    if (argc != 3) { eprintf("usage: nc IP PORT\n"); return 2; }
    int v6 = 0; for (const char *c = argv[1]; *c; ++c) if (*c == ':') v6 = 1;
    caldera_sockaddr6 to6; uint32_t ip = v6 ? 1 : parse_ipv4(argv[1]); int64_t port = atoi(argv[2]);
    if (v6 && !parse_ipv6(argv[1], to6.ip)) ip = 0;
    if (!ip || port < 1 || port > 65535) { eprintf("nc: bad address or port\n"); return 2; }
    to6.port = (uint32_t)port;
    int64_t fd = sys_socket(CALDERA_SOCK_TCP);
    if (fd == CALDERA_E_PERM) { eprintf("nc: this program may not use the network\n"); return 3; }
    if (fd < 0) { eprintf("nc: no socket (error %d)\n", (int)fd); return 1; }
    int64_t r = v6 ? sys_connect6((int)fd, &to6) : sys_connect((int)fd, ip, (uint64_t)port);
    if (r < 0) { eprintf("nc: connect failed (error %d)\n", (int)r); return 1; }
    static char buf[1024];
    int64_t n;
    while ((n = sys_read(0, buf, sizeof buf)) > 0) if (write_all((int)fd, buf, (size_t)n)) { eprintf("nc: send failed\n"); return 1; }
    while ((n = sys_read((int)fd, buf, sizeof buf)) > 0) if (write_all(1, buf, (size_t)n)) return 1;
    if (n < 0) { eprintf("nc: receive failed (error %d)\n", (int)n); return 1; }
    sys_close((int)fd);
    return 0;
}
