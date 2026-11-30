#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/crypto/chacha20poly1305.h"

static void hex(const uint8_t *d, size_t n, char *out) { for (size_t i = 0; i < n; ++i) snprintf(out + 2 * i, 3, "%02x", d[i]); out[2 * n] = 0; }
static void unhex(const char *s, uint8_t *out) { for (; s[0] && s[1]; s += 2) { unsigned v; sscanf(s, "%2x", &v); *out++ = (uint8_t)v; } }

int main(void) {
    char h[1024];
    /* RFC 8439 2.4.2: ChaCha20 encryption */
    { uint8_t key[32], nonce[12]; unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key); unhex("000000000000004a00000000", nonce);
      const char *pt = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
      uint8_t ct[114]; caldera_chacha20_xor(key, 1, nonce, pt, ct, 114); hex(ct, 114, h);
      assert(!strcmp(h, "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0bf91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d807ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab77937365af90bbf74a35be6b40b8eedf2785e42874d"));
      uint8_t back[114]; caldera_chacha20_xor(key, 1, nonce, ct, back, 114); assert(!memcmp(back, pt, 114)); }
    /* RFC 8439 2.5.2: Poly1305 */
    { uint8_t key[32], tag[16]; unhex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b", key);
      caldera_poly1305(key, "Cryptographic Forum Research Group", 34, tag); hex(tag, 16, h); assert(!strcmp(h, "a8061dc1305136c6c22b8baf0c0127a9")); }
    /* RFC 8439 2.8.2: AEAD */
    { uint8_t key[32], nonce[12], aad[12], ct[114], tag[16];
      unhex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", key); unhex("070000004041424344454647", nonce); unhex("50515253c0c1c2c3c4c5c6c7", aad);
      const char *pt = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
      caldera_aead_seal(key, nonce, aad, 12, pt, 114, ct, tag); hex(ct, 114, h);
      assert(!strcmp(h, "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b6116"));
      hex(tag, 16, h); assert(!strcmp(h, "1ae10b594f09e26a7e902ecbd0600691"));
      uint8_t back[114]; assert(caldera_aead_open(key, nonce, aad, 12, ct, 114, tag, back) && !memcmp(back, pt, 114));
      /* any change to ciphertext, tag, aad or nonce is refused and nothing is written */
      for (int pos = 0; pos < 114; pos += 13) { uint8_t bad[114]; memcpy(bad, ct, 114); bad[pos] ^= 1; uint8_t out[114]; memset(out, 0xAA, 114); assert(!caldera_aead_open(key, nonce, aad, 12, bad, 114, tag, out)); assert(out[0] == 0xAA && out[113] == 0xAA); }
      for (int pos = 0; pos < 16; ++pos) { uint8_t bt[16]; memcpy(bt, tag, 16); bt[pos] ^= 0x80; assert(!caldera_aead_open(key, nonce, aad, 12, ct, 114, bt, back)); }
      uint8_t bad_aad[12]; memcpy(bad_aad, aad, 12); bad_aad[11] ^= 1; assert(!caldera_aead_open(key, nonce, bad_aad, 12, ct, 114, tag, back));
      uint8_t bad_nonce[12]; memcpy(bad_nonce, nonce, 12); bad_nonce[0] ^= 1; assert(!caldera_aead_open(key, bad_nonce, aad, 12, ct, 114, tag, back)); }
    /* deterministic corpus printed for the independent oracle (tools/test-arm64-memory.sh checks it with Python's cryptography package) */
    { uint8_t key[32], nonce[12]; for (int i = 0; i < 32; ++i) key[i] = (uint8_t)(i * 7 + 3); for (int i = 0; i < 12; ++i) nonce[i] = (uint8_t)(i * 5 + 1);
      uint8_t buf[300], aad[40], ct[300], tag[16];
      for (int i = 0; i < 300; ++i) buf[i] = (uint8_t)(i * 13 + 5); for (int i = 0; i < 40; ++i) aad[i] = (uint8_t)(i * 3 + 9);
      static const size_t lens[] = { 0, 1, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 255, 300 };
      for (unsigned k = 0; k < sizeof lens / sizeof *lens; ++k) for (size_t al = 0; al <= 40; al += 20) {
          caldera_aead_seal(key, nonce, aad, al, buf, lens[k], ct, tag); hex(ct, lens[k], h); char t[40]; hex(tag, 16, t);
          printf("aead %zu %zu %s %s\n", lens[k], al, lens[k] ? h : "-", t);
          uint8_t back[300]; assert(caldera_aead_open(key, nonce, aad, al, ct, lens[k], tag, back) && !memcmp(back, buf, lens[k])); } }
    puts("chacha20-poly1305 tests passed");
    return 0;
}
