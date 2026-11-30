#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/crypto/x25519.h"
static void hex(const uint8_t *d, size_t n, char *out) { for (size_t i = 0; i < n; ++i) snprintf(out + 2 * i, 3, "%02x", d[i]); out[2 * n] = 0; }
static void unhex(const char *s, uint8_t *out) { for (; s[0] && s[1]; s += 2) { unsigned v; sscanf(s, "%2x", &v); *out++ = (uint8_t)v; } }
int main(void) {
    uint8_t k[32], u[32], r[32]; char h[65];
    /* RFC 7748 section 5.2 */
    unhex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", k); unhex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", u);
    assert(caldera_x25519(r, k, u)); hex(r, 32, h); assert(!strcmp(h, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"));
    unhex("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", k); unhex("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493", u);
    assert(caldera_x25519(r, k, u)); hex(r, 32, h); assert(!strcmp(h, "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"));
    /* section 6.1: Diffie-Hellman */
    uint8_t ap[32], bp[32], apub[32], bpub[32], s1[32], s2[32];
    unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", ap); unhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", bp);
    caldera_x25519_base(apub, ap); caldera_x25519_base(bpub, bp);
    hex(apub, 32, h); assert(!strcmp(h, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"));
    hex(bpub, 32, h); assert(!strcmp(h, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"));
    assert(caldera_x25519(s1, ap, bpub) && caldera_x25519(s2, bp, apub) && !memcmp(s1, s2, 32));
    hex(s1, 32, h); assert(!strcmp(h, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"));
    /* low-order points give an all-zero result, which is reported as failure */
    { uint8_t zero[32] = {0}; assert(!caldera_x25519(r, ap, zero)); uint8_t one[32] = { 1 }; assert(!caldera_x25519(r, ap, one)); }
    /* a deterministic corpus for the independent oracle (Python cryptography): private, public, shared with a fixed peer */
    { uint8_t peer_priv[32]; for (int i = 0; i < 32; ++i) peer_priv[i] = (uint8_t)(i * 29 + 11); uint8_t peer_pub[32]; caldera_x25519_base(peer_pub, peer_priv);
      for (int n = 0; n < 40; ++n) { uint8_t priv[32], pub[32], sh[32]; for (int i = 0; i < 32; ++i) priv[i] = (uint8_t)(i * 7 + n * 31 + (n * n) % 251);
        caldera_x25519_base(pub, priv); assert(caldera_x25519(sh, priv, peer_pub)); char a[65], b[65]; hex(pub, 32, a); hex(sh, 32, b);
        char p[65]; hex(priv, 32, p); printf("x25519 %s %s %s\n", p, a, b); } }
    puts("x25519-tests passed");
    return 0;
}
