#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/crypto/sha512.h"
static void hex(const uint8_t *d, char *o) { for (int i = 0; i < 64; ++i) snprintf(o + 2 * i, 3, "%02x", d[i]); }
static void vec(const char *m, size_t n, const char *want) { uint8_t d[64]; char h[129]; caldera_sha512(m, n, d); hex(d, h); if (strcmp(h, want)) { fprintf(stderr, "sha512 mismatch\n%s\n%s\n", h, want); assert(0); } }
int main(void) {
    vec("", 0, "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
    vec("abc", 3, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    vec("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu", 112, "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909");
    static uint8_t buf[400]; for (int i = 0; i < 400; ++i) buf[i] = (uint8_t)(i * 131 + 17);
    for (size_t n = 0; n <= 400; ++n) {
        uint8_t one[64], split[64]; caldera_sha512(buf, n, one);
        for (size_t cut = 0; cut <= n; cut += 11) { caldera_sha512_ctx c; caldera_sha512_init(&c); caldera_sha512_update(&c, buf, cut); caldera_sha512_update(&c, buf + cut, n - cut); caldera_sha512_final(&c, split); assert(!memcmp(one, split, 64)); }
        if (n == 0 || n == 111 || n == 112 || n == 127 || n == 128 || n == 129 || n == 239 || n == 240 || n == 400) { char h[129]; hex(one, h); printf("len %zu %s\n", n, h); }
    }
    puts("sha512 tests passed");
    return 0;
}
