#include "sntp.h"

static uint64_t rd64(const uint8_t *p) { uint64_t v = 0; for (int i = 0; i < 8; ++i) v = v << 8 | p[i]; return v; }
static void wr64(uint8_t *p, uint64_t v) { for (int i = 7; i >= 0; --i) { p[i] = (uint8_t)v; v >>= 8; } }

uint64_t caldera_sntp_fixed_from_unix_us(int64_t us) {
    uint64_t secs = (uint64_t)(us / 1000000) + SNTP_UNIX_OFFSET, frac = (uint64_t)(us % 1000000) * 4294967296ULL / 1000000ULL;
    return (secs << 32) | frac;
}
int64_t caldera_sntp_unix_us_from_fixed(uint64_t f) {
    uint64_t secs = f >> 32, frac = f & 0xFFFFFFFFULL;
    int64_t unix_s = (int64_t)secs - (int64_t)SNTP_UNIX_OFFSET;
    if (unix_s < 1704067200LL) unix_s += 4294967296LL;                    /* era 1: after 2036 */
    return unix_s * 1000000LL + (int64_t)(frac * 1000000ULL >> 32);
}
void caldera_sntp_build_request(uint8_t out[SNTP_PACKET], uint64_t t) {
    for (int i = 0; i < (int)SNTP_PACKET; ++i) out[i] = 0;
    out[0] = (0 << 6) | (4 << 3) | 3;                                      /* LI 0, version 4, mode 3 (client) */
    wr64(out + 40, t);                                                      /* transmit timestamp: also our nonce */
}
int caldera_sntp_parse_response(const uint8_t *p, size_t n, uint64_t t1, uint64_t t4, caldera_sntp_result *r) {
    if (n < SNTP_PACKET) return SNTP_E_SHORT;
    unsigned li = p[0] >> 6, vn = (p[0] >> 3) & 7, mode = p[0] & 7;
    if (mode != 4) return SNTP_E_MODE;
    if (vn != 3 && vn != 4) return SNTP_E_VERSION;
    if (p[1] == 0 || p[1] > 15) return SNTP_E_STRATUM;
    if (li == 3) return SNTP_E_UNSYNC;
    if (rd64(p + 24) != t1) return SNTP_E_ORIGIN;                          /* the server must echo what we sent */
    uint64_t rx = rd64(p + 32), tx = rd64(p + 40);
    if (rx == 0 || tx == 0) return SNTP_E_TIME;
    int64_t T1 = caldera_sntp_unix_us_from_fixed(t1), T2 = caldera_sntp_unix_us_from_fixed(rx), T3 = caldera_sntp_unix_us_from_fixed(tx), T4 = caldera_sntp_unix_us_from_fixed(t4);
    int64_t delay = (T4 - T1) - (T3 - T2);
    if (delay < -10000 || delay > 60LL * 1000000LL) return SNTP_E_DELAY;     /* impossible or absurd round trips */
    if (T3 < T2) return SNTP_E_TIME;
    r->offset_us = ((T2 - T1) + (T3 - T4)) / 2; r->delay_us = delay < 0 ? 0 : delay; r->stratum = p[1]; r->version = (uint8_t)vn; r->server_unix_us = T3; r->leap = (uint8_t)li; r->authenticated = 0;
    return SNTP_OK;
}
const char *caldera_sntp_error(int c) {
    switch (c) { case SNTP_OK: return "ok"; case SNTP_E_SHORT: return "reply too short"; case SNTP_E_MODE: return "not a server reply"; case SNTP_E_VERSION: return "unsupported NTP version";
    case SNTP_E_STRATUM: return "server refused (stratum 0, kiss of death) or invalid stratum"; case SNTP_E_UNSYNC: return "server is not synchronised"; case SNTP_E_ORIGIN: return "reply does not echo our request (spoofed or stale)";
    case SNTP_E_TIME: return "implausible timestamps"; case SNTP_E_DELAY: return "implausible round trip"; case SNTP_E_AUTH: return "the reply is not authenticated with our key (missing, wrong key or tampered)"; case SNTP_E_NAK: return "the server does not accept our key (crypto-NAK)"; default: return "error"; }
}
