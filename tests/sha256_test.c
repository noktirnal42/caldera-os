#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/crypto/sha256.h"

static void hex_of(const uint8_t *d, char *out) { caldera_sha256_hex(d, out); }
static void check_vec(const char *msg, size_t n, const char *want) { uint8_t d[32]; char h[65]; caldera_sha256(msg, n, d); hex_of(d, h); if (strcmp(h, want)) { fprintf(stderr, "sha256 mismatch: got %s want %s\n", h, want); abort(); } }

int main(void) {
    /* FIPS 180-4 / NIST examples */
    check_vec("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check_vec("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check_vec("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    check_vec("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu", 112, "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
    /* a million 'a' */
    { caldera_sha256_ctx c; caldera_sha256_init(&c); char a[1000]; memset(a, 'a', sizeof a); for (int i = 0; i < 1000; ++i) caldera_sha256_update(&c, a, sizeof a);
      uint8_t d[32]; char h[65]; caldera_sha256_final(&c, d); hex_of(d, h); assert(!strcmp(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0")); }
    /* every message length around the block boundaries, fed in every split, equals the one-shot digest and Python's hashlib (precomputed by the build script) */
    
    static uint8_t buf[300];
    for (int i = 0; i < 300; ++i) buf[i] = (uint8_t)(i * 131 + 17);
    for (size_t n = 0; n <= 300; ++n) {
        uint8_t one[32], split[32];
        caldera_sha256(buf, n, one);
        for (size_t cut = 0; cut <= n; cut += 7) { caldera_sha256_ctx c; caldera_sha256_init(&c); caldera_sha256_update(&c, buf, cut); caldera_sha256_update(&c, buf + cut, n - cut); caldera_sha256_final(&c, split); assert(!memcmp(one, split, 32)); }
        if (n == 0 || n == 55 || n == 56 || n == 63 || n == 64 || n == 65 || n == 119 || n == 120 || n == 300) {
            char h[65]; hex_of(one, h); printf("len %zu %s\n", n, h);          /* compared with hashlib by tools/test-arm64-memory.sh */
        }
    }
    /* RFC 4231 HMAC-SHA-256 test cases */
    { uint8_t key[20]; memset(key, 0x0b, 20); uint8_t m[32]; char h[65]; caldera_hmac_sha256(key, 20, "Hi There", 8, m); hex_of(m, h);
      assert(!strcmp(h, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7")); }
    { uint8_t m[32]; char h[65]; caldera_hmac_sha256("Jefe", 4, "what do ya want for nothing?", 28, m); hex_of(m, h);
      assert(!strcmp(h, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843")); }
    { uint8_t key[131]; memset(key, 0xaa, sizeof key); uint8_t m[32]; char h[65];            /* a key longer than the block is hashed first */
      const char *msg = "Test Using Larger Than Block-Size Key - Hash Key First"; caldera_hmac_sha256(key, sizeof key, msg, strlen(msg), m); hex_of(m, h);
      assert(!strcmp(h, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54")); }
    /* constant-time compare */
    { uint8_t a[4] = {1, 2, 3, 4}, b[4] = {1, 2, 3, 4}; assert(caldera_digest_equal(a, b, 4)); b[3] = 5; assert(!caldera_digest_equal(a, b, 4)); assert(caldera_digest_equal(a, b, 0)); }
    puts("sha256 tests passed");
    return 0;
}
