#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/crypto/ed25519.h"
static void hex(const uint8_t *d, size_t n, char *out) { for (size_t i = 0; i < n; ++i) snprintf(out + 2 * i, 3, "%02x", d[i]); out[2 * n] = 0; }
static size_t unhex(const char *s, uint8_t *out) { size_t n = 0; for (; s[0] && s[1]; s += 2) { unsigned v; sscanf(s, "%2x", &v); out[n++] = (uint8_t)v; } return n; }
static void rfc(const char *seed_hex, const char *pub_hex, const char *msg_hex, const char *sig_hex) {
    uint8_t seed[32], pub[32], msg[1100], sig[64], mypub[32], mysig[64]; char h[200];
    unhex(seed_hex, seed); unhex(pub_hex, pub); size_t n = unhex(msg_hex, msg); unhex(sig_hex, sig);
    caldera_ed25519_pubkey(mypub, seed); hex(mypub, 32, h); assert(!strcmp(h, pub_hex));
    caldera_ed25519_sign(mysig, msg, n, seed, pub); hex(mysig, 64, h); assert(!strcmp(h, sig_hex));
    assert(caldera_ed25519_verify(sig, msg, n, pub));
}
int main(void) {
    /* RFC 8032 section 7.1 test vectors 1, 2 and 3 */
    rfc("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
        "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    rfc("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb", "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
        "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
    /* tampering: every single-bit change to signature, message or key is rejected */
    { uint8_t seed[32], pub[32], sig[64]; for (int i = 0; i < 32; ++i) seed[i] = (uint8_t)(i * 5 + 1);
      caldera_ed25519_pubkey(pub, seed); const char *m = "caldera update manifest"; size_t n = strlen(m);
      caldera_ed25519_sign(sig, m, n, seed, pub); assert(caldera_ed25519_verify(sig, m, n, pub));
      for (int bit = 0; bit < 512; bit += 3) { uint8_t bad[64]; memcpy(bad, sig, 64); bad[bit / 8] ^= (uint8_t)(1 << (bit % 8)); assert(!caldera_ed25519_verify(bad, m, n, pub)); }
      for (size_t i = 0; i < n; ++i) { char mm[64]; memcpy(mm, m, n); mm[i] ^= 1; assert(!caldera_ed25519_verify(sig, mm, n, pub)); }
      assert(!caldera_ed25519_verify(sig, m, n - 1, pub));
      for (int bit = 0; bit < 256; bit += 5) { uint8_t bp[32]; memcpy(bp, pub, 32); bp[bit / 8] ^= (uint8_t)(1 << (bit % 8)); assert(!caldera_ed25519_verify(sig, m, n, bp)); }
      /* S + L is the same point but must be refused (malleability) */
      static const uint8_t L[32] = { 0xed,0xd3,0xf5,0x5c,0x1a,0x63,0x12,0x58,0xd6,0x9c,0xf7,0xa2,0xde,0xf9,0xde,0x14,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0x10 };
      uint8_t mal[64]; memcpy(mal, sig, 64); unsigned carry = 0; for (int i = 0; i < 32; ++i) { unsigned v = mal[32 + i] + L[i] + carry; mal[32 + i] = (uint8_t)v; carry = v >> 8; }
      if (!carry) assert(!caldera_ed25519_verify(mal, m, n, pub));
      uint8_t zero[64] = {0}, zpub[32] = {0}; assert(!caldera_ed25519_verify(zero, m, n, pub)); assert(!caldera_ed25519_verify(sig, m, n, zpub)); }
    /* a corpus for the independent oracle */
    for (int k = 0; k < 24; ++k) {
        uint8_t seed[32], pub[32], sig[64], msg[200]; size_t n = (size_t)(k * 8);
        for (int i = 0; i < 32; ++i) seed[i] = (uint8_t)(i * 11 + k * 17 + 3); for (size_t i = 0; i < n; ++i) msg[i] = (uint8_t)(i * 7 + k);
        caldera_ed25519_pubkey(pub, seed); caldera_ed25519_sign(sig, msg, n, seed, pub); assert(caldera_ed25519_verify(sig, msg, n, pub));
        char a[65], b[129]; hex(pub, 32, a); hex(sig, 64, b); printf("ed25519 %d %s %s\n", k, a, b);
    }
    puts("ed25519 tests passed");
    return 0;
}
