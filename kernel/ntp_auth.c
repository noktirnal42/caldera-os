#include "ntp_auth.h"
#include "crypto/sha256.h"
#include "crypto/sha512.h"

unsigned caldera_ntp_mac_len(int alg) { return alg == NTPKEY_SHA256 ? 32u : alg == NTPKEY_SHA384 ? 48u : alg == NTPKEY_SHA512 ? 64u : 0u; }

static void digest(const caldera_ntp_key *k, const uint8_t *pkt, uint8_t out[64]) {         /* H(key || packet) */
    if (k->alg == NTPKEY_SHA256) { caldera_sha256_ctx c; caldera_sha256_init(&c); caldera_sha256_update(&c, k->key, k->key_len); caldera_sha256_update(&c, pkt, SNTP_PACKET); caldera_sha256_final(&c, out); }
    else { caldera_sha512_ctx c; if (k->alg == NTPKEY_SHA384) caldera_sha384_init(&c); else caldera_sha512_init(&c);
           caldera_sha512_update(&c, k->key, k->key_len); caldera_sha512_update(&c, pkt, SNTP_PACKET);
           uint8_t full[64]; caldera_sha512_final(&c, full); for (unsigned i = 0; i < caldera_ntp_mac_len(k->alg); ++i) out[i] = full[i]; }
}
size_t caldera_ntp_sign(uint8_t *p, size_t cap, const caldera_ntp_key *k) {
    unsigned dl = caldera_ntp_mac_len(k->alg);
    if (!dl || k->key_len < NTPKEY_MIN || k->key_len > NTPKEY_MAX || cap < SNTP_PACKET + 4 + dl) return 0;
    p[SNTP_PACKET] = (uint8_t)(k->id >> 24); p[SNTP_PACKET + 1] = (uint8_t)(k->id >> 16); p[SNTP_PACKET + 2] = (uint8_t)(k->id >> 8); p[SNTP_PACKET + 3] = (uint8_t)k->id;
    uint8_t d[64]; digest(k, p, d); for (unsigned i = 0; i < dl; ++i) p[SNTP_PACKET + 4 + i] = d[i];
    return SNTP_PACKET + 4 + dl;
}
int caldera_ntp_parse_response_auth(const uint8_t *p, size_t n, uint64_t t1, uint64_t t4, const caldera_ntp_key *k, caldera_sntp_result *r) {
    unsigned dl = caldera_ntp_mac_len(k->alg);
    if (!dl || k->key_len < NTPKEY_MIN || k->key_len > NTPKEY_MAX) return SNTP_E_AUTH;
    if (n < SNTP_PACKET) return SNTP_E_SHORT;
    if (n == SNTP_PACKET + 4 && !(p[SNTP_PACKET] | p[SNTP_PACKET + 1] | p[SNTP_PACKET + 2] | p[SNTP_PACKET + 3])) return SNTP_E_NAK;      /* crypto-NAK: key identifier 0, no digest */
    if (n != SNTP_PACKET + 4 + dl) return SNTP_E_AUTH;                                         /* no MAC (a stripped one), a different digest, or extension fields we do not handle */
    uint32_t id = (uint32_t)p[SNTP_PACKET] << 24 | (uint32_t)p[SNTP_PACKET + 1] << 16 | (uint32_t)p[SNTP_PACKET + 2] << 8 | p[SNTP_PACKET + 3];
    uint8_t d[64]; digest(k, p, d);
    int same = caldera_digest_equal(d, p + SNTP_PACKET + 4, dl);                               /* constant time */
    if (id != k->id || !same) return SNTP_E_AUTH;
    int rc = caldera_sntp_parse_response(p, SNTP_PACKET, t1, t4, r);                           /* only now is the content looked at */
    if (rc == SNTP_OK) r->authenticated = 1;
    return rc;
}

/* ---- the key file ---- */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int ieq(const char *a, size_t an, const char *b) { size_t i = 0; for (; i < an && b[i]; ++i) if (lower((unsigned char)a[i]) != lower((unsigned char)b[i])) return 0; return i == an && !b[i]; }
static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

int caldera_ntp_key_find(const char *text, size_t len, uint32_t want, caldera_ntp_key *out) {
    int found = 0; caldera_ntp_key got; got.id = 0; got.alg = 0; got.key_len = 0; int weak = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos; while (eol < len && text[eol] != '\n') ++eol;
        const char *line = text + pos; size_t ll = eol - pos; pos = eol + 1;
        if (ll && line[ll - 1] == '\r') --ll;
        size_t i = 0; while (i < ll && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i == ll || line[i] == '#') continue;
        const char *tok[3]; size_t tl[3]; int nt = 0;
        while (i < ll && nt < 3) { size_t s = i; while (i < ll && line[i] != ' ' && line[i] != '\t') ++i; tok[nt] = line + s; tl[nt] = i - s; ++nt; while (i < ll && (line[i] == ' ' || line[i] == '\t')) ++i; }
        if (nt < 3) return NTPKEY_E_BAD;                                                       /* a line with fewer than three fields is malformed even if it is not ours */
        if (i < ll && line[i] != '#') return NTPKEY_E_BAD;                                     /* extra junk after the key */
        uint64_t id = 0; if (!tl[0]) return NTPKEY_E_BAD;
        for (size_t k = 0; k < tl[0]; ++k) { if (tok[0][k] < '0' || tok[0][k] > '9') return NTPKEY_E_BAD; id = id * 10 + (uint64_t)(tok[0][k] - '0'); if (id > 0xFFFFFFFFull) return NTPKEY_E_BAD; }
        if (id != want) continue;
        if (found) return NTPKEY_E_BAD;                                                        /* the same id twice: ambiguous */
        found = 1;
        int alg = ieq(tok[1], tl[1], "SHA256") ? NTPKEY_SHA256 : ieq(tok[1], tl[1], "SHA384") ? NTPKEY_SHA384 : ieq(tok[1], tl[1], "SHA512") ? NTPKEY_SHA512 : 0;
        if (!alg) { if (ieq(tok[1], tl[1], "MD5") || ieq(tok[1], tl[1], "M") || ieq(tok[1], tl[1], "SHA1") || ieq(tok[1], tl[1], "SHA")) { weak = 1; continue; } return NTPKEY_E_BAD; }
        unsigned n = 0;
        if (tl[2] > 4 && tok[2][0] == 'H' && tok[2][1] == 'E' && tok[2][2] == 'X' && tok[2][3] == ':') {
            size_t hl = tl[2] - 4; if (hl % 2 || hl / 2 > NTPKEY_MAX) return NTPKEY_E_BAD;
            for (size_t k = 0; k < hl; k += 2) { int a = hexval((unsigned char)tok[2][4 + k]), b = hexval((unsigned char)tok[2][5 + k]); if (a < 0 || b < 0) return NTPKEY_E_BAD; got.key[n++] = (uint8_t)(a << 4 | b); }
        } else { if (tl[2] > NTPKEY_MAX) return NTPKEY_E_BAD; for (size_t k = 0; k < tl[2]; ++k) got.key[n++] = (uint8_t)tok[2][k]; }
        got.id = (uint32_t)id; got.alg = alg; got.key_len = n;
        if (n < NTPKEY_MIN) weak = 1;
    }
    if (!found) return NTPKEY_E_NOTFOUND;
    if (weak) return NTPKEY_E_WEAK;
    *out = got;
    return NTPKEY_OK;
}
