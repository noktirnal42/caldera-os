#include "netutil.h"
#include "sntp.h"
/* ntp [-s] [-p PORT] SERVER: ask an NTP server (dotted address or name) for the time over UDP and print the offset; -s also sets the clock (needs the
 * TIME right). This is plain, UNAUTHENTICATED SNTP: whoever can alter the traffic can lie about the time (NTS is not implemented), so the kernel only
 * accepts times between 2024 and 2100 and the reply must echo a random nonce. Exit: 0 ok, 1 failure, 2 usage, 3 no network or time right. */
int main(int argc, char **argv) {
    int set = 0, i = 1; int64_t port = 123;
    for (; i < argc && argv[i][0] == '-'; ++i) { if (!strcmp(argv[i], "-s")) set = 1; else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]); else { eprintf("ntp: unknown option %s\n", argv[i]); return 2; } }
    if (i + 1 != argc || port < 1 || port > 65535) { eprintf("usage: ntp [-s] [-p PORT] SERVER\n"); return 2; }
    uint32_t ip = parse_ipv4(argv[i]);
    if (!ip) { int r = resolve_name(argv[i], 0x0A000203u, &ip); if (r == 3) { eprintf("ntp: this program may not use the network\n"); return 3; } if (r) { eprintf("ntp: cannot resolve %s\n", argv[i]); return 1; } }
    int64_t fd = sys_socket(CALDERA_SOCK_UDP);
    if (fd == CALDERA_E_PERM) { eprintf("ntp: this program may not use the network\n"); return 3; }
    uint8_t nonce[4]; if (sys_getrandom(nonce, 4, 0) != 4) { eprintf("ntp: no hardware random source: refusing to send an unauthenticated request with a guessable nonce\n"); return 1; }
    if (fd < 0 || sys_bind((int)fd, 40000u + (nonce[3] | nonce[2] << 8) % 20000u) < 0) { eprintf("ntp: cannot open a socket\n"); return 1; }      /* a random source port is part of the defence against spoofed replies */
    sys_socktimeout((int)fd, 3000);
    caldera_clock_info ci = {0}; sys_clock_get_us(&ci);
    int64_t local_us = ci.source ? (int64_t)ci.seconds * 1000000 + ci.micros : 1704067201LL * 1000000;           /* an unset clock still gives a valid timestamp; only the offset is big */
    uint64_t t1 = caldera_sntp_fixed_from_unix_us(local_us); t1 = (t1 & ~0xFFFFFULL) | ((uint64_t)(nonce[0] | nonce[1] << 8 | nonce[2] << 16) & 0xFFFFF);     /* 20 random bits in the fraction */
    uint8_t req[SNTP_PACKET]; caldera_sntp_build_request(req, t1);
    int64_t got = -1; static uint8_t rep[128]; caldera_sockaddr from = {0, 0}; int64_t t_send = 0, t_recv = 0;
    for (int attempt = 0; attempt < 3 && got < 0; ++attempt) {
        t_send = sys_time(); if (sys_sendto((int)fd, req, sizeof req, ip, (uint64_t)port) < 0) { eprintf("ntp: send failed\n"); return 1; }
        got = sys_recvfrom((int)fd, rep, sizeof rep, &from); t_recv = sys_time();
        if (got >= 0 && from.ip != ip) got = -1;                                               /* a reply from somebody else is ignored */
    }
    if (got < 0) { eprintf("ntp: no reply from the server\n"); return 1; }
    /* T4 = our clock at arrival: the local time at send plus the monotonic time that passed */
    uint64_t t4 = caldera_sntp_fixed_from_unix_us(local_us + (t_recv - t_send) * 1000);
    caldera_sntp_result r; int rc = caldera_sntp_parse_response(rep, (size_t)got, t1, t4, &r);
    if (rc != SNTP_OK) { eprintf("ntp: the reply was rejected: %s\n", caldera_sntp_error(rc)); return 1; }
    printf("ntp: offset %d ms, round trip %d ms, stratum %d\n", (int)(r.offset_us / 1000), (int)(r.delay_us / 1000), (int)r.stratum);
    if (set) {
        int64_t sr = sys_clock_set(r.server_unix_us + r.delay_us / 2, 2);
        if (sr == CALDERA_E_PERM) { eprintf("ntp: this program may not set the clock\n"); return 3; }
        if (sr < 0) { eprintf("ntp: the kernel refused the time the server gave (error %d)\n", (int)sr); return 1; }
        printf("ntp: clock set\n");
    }
    return 0;
}
