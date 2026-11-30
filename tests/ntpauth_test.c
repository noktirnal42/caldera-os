#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/ntp_auth.h"

static size_t unhex(const char *s, uint8_t *o, size_t cap) { size_t n = strlen(s) / 2; assert(n <= cap); for (size_t i = 0; i < n; ++i) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } return n; }
static const struct { const char *n; int c; } ERR[] = { {"SHORT", SNTP_E_SHORT}, {"MODE", SNTP_E_MODE}, {"VERSION", SNTP_E_VERSION}, {"STRATUM", SNTP_E_STRATUM}, {"UNSYNC", SNTP_E_UNSYNC}, {"ORIGIN", SNTP_E_ORIGIN},
                                              {"TIME", SNTP_E_TIME}, {"DELAY", SNTP_E_DELAY}, {"AUTH", SNTP_E_AUTH}, {"NAK", SNTP_E_NAK} };
static const struct { const char *n; int c; } KERR[] = { {"NOTFOUND", NTPKEY_E_NOTFOUND}, {"WEAK", NTPKEY_E_WEAK}, {"BAD", NTPKEY_E_BAD} };
static uint8_t big[20000];

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *f = fopen(argv[1], "r"); assert(f);
    static char line[8000]; int nkey = 0, nsign = 0, nmac = 0, naccepted = 0;
    while (fgets(line, sizeof line, f)) {
        char *t[16]; int nt = 0; for (char *p = strtok(line, " \n"); p && nt < 16; p = strtok(0, " \n")) t[nt++] = p;
        if (nt < 4) continue;
        if (!strcmp(t[0], "key")) {
            size_t n = unhex(t[1], big, sizeof big); if (n == 1 && big[0] == 0) n = 0;
            caldera_ntp_key k; memset(&k, 0xAA, sizeof k); int rc = caldera_ntp_key_find((const char *)big, n, (uint32_t)strtoul(t[2], 0, 10), &k);
            if (!strcmp(t[3], "OK")) {
                uint8_t want[64]; size_t wl = unhex(t[5], want, sizeof want);
                if (rc != NTPKEY_OK || k.alg != atoi(t[4]) || k.key_len != wl || memcmp(k.key, want, wl) || k.id != (uint32_t)strtoul(t[2], 0, 10)) { fprintf(stderr, "key case %d: wanted OK alg %s, got rc=%d alg=%d len=%u\n", nkey, t[4], rc, k.alg, k.key_len); return 1; }
            } else {
                int want = 0; for (unsigned i = 0; i < sizeof KERR / sizeof KERR[0]; ++i) if (!strcmp(KERR[i].n, t[4])) want = KERR[i].c;
                if (rc != want) { fprintf(stderr, "key case %d: wanted %s (%d), got %d\n", nkey, t[4], want, rc); return 1; }
            }
            ++nkey;
        } else if (!strcmp(t[0], "sign")) {
            caldera_ntp_key k; memset(&k, 0, sizeof k); k.alg = atoi(t[1]); k.key_len = (unsigned)unhex(t[2], k.key, sizeof k.key); k.id = (uint32_t)strtoul(t[3], 0, 10);
            uint8_t pkt[200], want[200]; size_t rl = unhex(t[4], pkt, sizeof pkt), wl = unhex(t[5], want, sizeof want); assert(rl == 48);
            size_t got = caldera_ntp_sign(pkt, sizeof pkt, &k);
            if (got != wl || memcmp(pkt, want, wl)) { fprintf(stderr, "sign case %d differs\n", nsign); return 1; }
            { uint8_t again[200]; memcpy(again, want, 48); assert(caldera_ntp_sign(again, wl - 1, &k) == 0); }                                          /* a buffer one byte too small is refused */
            ++nsign;
        } else if (!strcmp(t[0], "mac")) {
            caldera_ntp_key k; memset(&k, 0, sizeof k); k.alg = atoi(t[1]); k.key_len = (unsigned)unhex(t[2], k.key, sizeof k.key); k.id = (uint32_t)strtoul(t[3], 0, 10);
            static uint8_t pkt[400]; size_t n = unhex(t[4], pkt, sizeof pkt); uint64_t t1 = strtoull(t[5], 0, 10), t4 = strtoull(t[6], 0, 10);
            caldera_sntp_result r; memset(&r, 0, sizeof r); int rc = caldera_ntp_parse_response_auth(pkt, n, t1, t4, &k, &r);
            if (!strcmp(t[7], "OK")) {
                if (rc != SNTP_OK || r.offset_us != atoll(t[8]) || r.delay_us != atoll(t[9]) || r.leap != atoi(t[10]) || !r.authenticated) { fprintf(stderr, "mac case %d: wanted OK %s %s leap %s, got rc=%d (%s) off=%lld delay=%lld leap=%d auth=%d\n", nmac, t[8], t[9], t[10], rc, caldera_sntp_error(rc), (long long)r.offset_us, (long long)r.delay_us, r.leap, r.authenticated); return 1; }
                ++naccepted;
            } else {
                int want = 0; for (unsigned i = 0; i < sizeof ERR / sizeof ERR[0]; ++i) if (!strcmp(ERR[i].n, t[8])) want = ERR[i].c;
                if (rc != want) { fprintf(stderr, "mac case %d: wanted %s (%d), got %d (%s)\n", nmac, t[8], want, rc, caldera_sntp_error(rc)); return 1; }
                assert(!r.authenticated);
            }
            ++nmac;
        }
    }
    fclose(f);
    assert(nkey > 30 && nsign == 120 && nmac == 3600 && naccepted > 100);
    /* misuse: a key that is too short or an unknown algorithm authenticates nothing */
    { caldera_ntp_key k; memset(&k, 0, sizeof k); k.alg = NTPKEY_SHA256; k.key_len = 8; uint8_t p[200] = {0}; caldera_sntp_result r;
      assert(caldera_ntp_sign(p, sizeof p, &k) == 0 && caldera_ntp_parse_response_auth(p, 84, 0, 0, &k, &r) == SNTP_E_AUTH);
      k.key_len = 32; k.alg = 9; assert(caldera_ntp_sign(p, sizeof p, &k) == 0 && caldera_ntp_mac_len(9) == 0 && caldera_ntp_parse_response_auth(p, 84, 0, 0, &k, &r) == SNTP_E_AUTH);
      assert(caldera_ntp_mac_len(NTPKEY_SHA256) == 32 && caldera_ntp_mac_len(NTPKEY_SHA384) == 48 && caldera_ntp_mac_len(NTPKEY_SHA512) == 64);
      k.alg = NTPKEY_SHA512; k.key_len = 32; assert(caldera_ntp_sign(p, 100, &k) == 0 && caldera_ntp_sign(p, 116, &k) == 116 && caldera_ntp_sign(p, 115, &k) == 0);       /* capacity must hold the whole MAC */
      assert(caldera_ntp_parse_response_auth(p, 10, 0, 0, &k, &r) == SNTP_E_SHORT); }
    /* fuzz the key file parser with garbage: it must terminate and never read outside the text */
    { srand(9); for (int i = 0; i < 200000; ++i) { size_t n = (size_t)(rand() % 300); char *txt = malloc(n ? n : 1); for (size_t j = 0; j < n; ++j) { static const char alpha[] = "0123456789 \t\r\n#HEX:abcdefSHA256sha1MD5xyz"; txt[j] = rand() % 4 ? alpha[rand() % (sizeof alpha - 1)] : (char)rand(); }
          caldera_ntp_key k; (void)caldera_ntp_key_find(txt, n, (uint32_t)(rand() % 12), &k); free(txt); } }
    printf("ntp authentication: %d key-file cases, %d requests and %d replies (%d accepted) agree with Python's hashlib model\n", nkey, nsign, nmac, naccepted);
    return 0;
}
