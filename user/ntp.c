#include "netutil.h"
#include "sntp.h"
#include "ntp_auth.h"
/* ntp [-s] [-k KEYID] [-p PORT] SERVER: ask an NTP server (dotted address or name) for the time over UDP and print the offset.
 *   -s        also correct the clock (needs the TIME right): an error of up to 128 ms is SLEWED (the clock runs up to 500 ppm fast or slow until it is right: it never
 *             steps or goes backwards), a larger one is stepped.
 *   -k KEYID  authenticate with a shared key from /ETC/NTP.KEYS (chrony's format, SHA-256/384/512 keys of at least 128 bits): the reply must carry a valid MAC under
 *             that key, so a man in the middle cannot forge the time; an unauthenticated or wrongly signed reply is refused. Without -k this is plain SNTP:
 *             whoever can alter the traffic can lie about the time (NTS is not implemented), the kernel only accepts times between 2024 and 2100 and the reply must
 *             echo a random nonce. A leap-second announcement (the leap indicator) is acted on only from an authenticated reply.
 * Exit: 0 ok, 1 failure, 2 usage, 3 no network or time right. */
int main(int argc, char **argv) {
    int set = 0, i = 1; int64_t port = 123; int64_t keyid = -1;
    for (; i < argc && argv[i][0] == '-'; ++i) {
        if (!strcmp(argv[i], "-s")) set = 1; else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-k") && i + 1 < argc) { keyid = atoi(argv[++i]); if (keyid < 1 || keyid > 4294967295LL) { eprintf("ntp: bad key id\n"); return 2; } }
        else { eprintf("ntp: unknown option %s\n", argv[i]); return 2; }
    }
    if (i + 1 != argc || port < 1 || port > 65535) { eprintf("usage: ntp [-s] [-k KEYID] [-p PORT] SERVER\n"); return 2; }
    static caldera_ntp_key key; int authed = 0;
    if (keyid > 0) {
        static char keys[4096]; int64_t kfd = sys_open("/ETC/NTP.KEYS", CALDERA_O_RDONLY), kn = 0;
        if (kfd < 0) { eprintf("ntp: cannot read /ETC/NTP.KEYS (error %d)\n", (int)kfd); return 1; }
        for (int64_t r; kn < (int64_t)sizeof keys && (r = sys_read(kfd, keys + kn, (uint64_t)((int64_t)sizeof keys - kn))) > 0;) kn += r;
        sys_close(kfd);
        int kr = caldera_ntp_key_find(keys, (size_t)kn, (uint32_t)keyid, &key);
        if (kr == NTPKEY_E_NOTFOUND) { eprintf("ntp: key %d is not in /ETC/NTP.KEYS\n", (int)keyid); return 1; }
        if (kr == NTPKEY_E_WEAK) { eprintf("ntp: key %d is refused: MD5/SHA-1 keys and keys under 128 bits are not accepted\n", (int)keyid); return 1; }
        if (kr != NTPKEY_OK) { eprintf("ntp: /ETC/NTP.KEYS is malformed (or lists key %d twice, or with an unknown type)\n", (int)keyid); return 1; }
        authed = 1;
    }
    uint32_t ip = parse_ipv4(argv[i]);
    if (!ip) { int r = resolve_name(argv[i], 0x0A000203u, &ip); if (r == 3) { eprintf("ntp: this program may not use the network\n"); return 3; } if (r) { eprintf("ntp: cannot resolve %s\n", argv[i]); return 1; } }
    int64_t fd = sys_socket(CALDERA_SOCK_UDP);
    if (fd == CALDERA_E_PERM) { eprintf("ntp: this program may not use the network\n"); return 3; }
    uint8_t nonce[4]; if (sys_getrandom(nonce, 4, 0) != 4) { eprintf("ntp: no hardware random source: refusing to send a request with a guessable nonce\n"); return 1; }
    if (fd < 0 || sys_bind((int)fd, 40000u + (nonce[3] | nonce[2] << 8) % 20000u) < 0) { eprintf("ntp: cannot open a socket\n"); return 1; }      /* a random source port is part of the defence against spoofed replies */
    sys_socktimeout((int)fd, 3000);
    caldera_clock_info ci = {0}; sys_clock_get_us(&ci);
    int64_t local_us = ci.source ? (int64_t)ci.seconds * 1000000 + ci.micros : 1704067201LL * 1000000;           /* an unset clock still gives a valid timestamp; only the offset is big */
    uint64_t t1 = caldera_sntp_fixed_from_unix_us(local_us); t1 = (t1 & ~0xFFFFFULL) | ((uint64_t)(nonce[0] | nonce[1] << 8 | nonce[2] << 16) & 0xFFFFF);     /* 20 random bits in the fraction */
    uint8_t req[SNTP_PACKET + 4 + 64]; caldera_sntp_build_request(req, t1);
    size_t req_len = SNTP_PACKET; if (authed) { req_len = caldera_ntp_sign(req, sizeof req, &key); if (!req_len) { eprintf("ntp: cannot sign the request\n"); return 1; } }
    int64_t got = -1; static uint8_t rep[160]; caldera_sockaddr from = {0, 0}; int64_t t_send = 0, t_recv = 0;
    for (int attempt = 0; attempt < 3 && got < 0; ++attempt) {
        t_send = sys_time(); if (sys_sendto((int)fd, req, req_len, ip, (uint64_t)port) < 0) { eprintf("ntp: send failed\n"); return 1; }
        got = sys_recvfrom((int)fd, rep, sizeof rep, &from); t_recv = sys_time();
        if (got >= 0 && from.ip != ip) got = -1;                                               /* a reply from somebody else is ignored */
    }
    if (got < 0) { eprintf("ntp: no reply from the server\n"); return 1; }
    /* T4 = our clock at arrival: the local time at send plus the monotonic time that passed */
    uint64_t t4 = caldera_sntp_fixed_from_unix_us(local_us + (t_recv - t_send) * 1000);
    caldera_sntp_result r; int rc = authed ? caldera_ntp_parse_response_auth(rep, (size_t)got, t1, t4, &key, &r) : caldera_sntp_parse_response(rep, (size_t)got, t1, t4, &r);
    if (rc != SNTP_OK) { eprintf("ntp: the reply was rejected: %s\n", caldera_sntp_error(rc)); return 1; }
    printf("ntp: offset %d ms, round trip %d ms, stratum %d (%s)\n", (int)(r.offset_us / 1000), (int)(r.delay_us / 1000), (int)r.stratum, r.authenticated ? "authenticated" : "NOT authenticated");
    if (r.authenticated) { if (r.leap == 1 || r.leap == 2) printf("ntp: the server announces a leap second (%s)\n", r.leap == 1 ? "insertion" : "deletion"); }
    else if (r.leap == 1 || r.leap == 2) printf("ntp: the server announces a leap second, ignored: the reply is not authenticated\n");
    if (set) {
        int64_t sr;
        if (ci.source) sr = sys_clock_adjust(r.offset_us, 2);
        else sr = sys_clock_set(r.server_unix_us + r.delay_us / 2, 2) == 0 ? 0 : CALDERA_E_INVAL;       /* an unset clock has nothing to slew from */
        if (sr == CALDERA_E_PERM) { eprintf("ntp: this program may not set the clock\n"); return 3; }
        if (sr < 0) { eprintf("ntp: the kernel refused the correction (error %d)\n", (int)sr); return 1; }
        if (!ci.source) printf("ntp: clock set\n");
        else if (sr == 1) { int64_t a = r.offset_us < 0 ? -r.offset_us : r.offset_us; printf("ntp: slewing the clock by %c%d.%03d ms (up to 500 ppm; about %d s)\n", r.offset_us < 0 ? '-' : '+', (int)(a / 1000), (int)(a % 1000), (int)(a / 500)); }
        else { int64_t a = r.offset_us < 0 ? -r.offset_us : r.offset_us; printf("ntp: clock stepped by %c%d.%03d s\n", r.offset_us < 0 ? '-' : '+', (int)(a / 1000000), (int)(a / 1000 % 1000)); }
        if (r.authenticated) sys_clock_leapnote(r.leap);                                                 /* only an authenticated server may schedule or cancel a leap second */
    }
    return 0;
}
