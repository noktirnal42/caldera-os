#include "chacha20poly1305.h"

static uint32_t rol(uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put_le64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (8 * i)); }

#define QR(a, b, c, d) a += b; d ^= a; d = rol(d, 16); c += d; b ^= c; b = rol(b, 12); a += b; d ^= a; d = rol(d, 8); c += d; b ^= c; b = rol(b, 7)

static void block(const uint32_t in[16], uint8_t out[64]) {
    uint32_t x[16];
    for (int i = 0; i < 16; ++i) x[i] = in[i];
    for (int r = 0; r < 10; ++r) {
        QR(x[0], x[4], x[8], x[12]); QR(x[1], x[5], x[9], x[13]); QR(x[2], x[6], x[10], x[14]); QR(x[3], x[7], x[11], x[15]);
        QR(x[0], x[5], x[10], x[15]); QR(x[1], x[6], x[11], x[12]); QR(x[2], x[7], x[8], x[13]); QR(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; ++i) put_le32(out + 4 * i, x[i] + in[i]);
}

void caldera_chacha20_xor(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], const void *in, void *out, size_t length) {
    uint32_t st[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 };
    for (int i = 0; i < 8; ++i) st[4 + i] = le32(key + 4 * i);
    st[12] = counter;
    for (int i = 0; i < 3; ++i) st[13 + i] = le32(nonce + 4 * i);
    const uint8_t *src = in; uint8_t *dst = out; uint8_t ks[64];
    while (length) {
        block(st, ks);
        size_t n = length < 64 ? length : 64;
        for (size_t i = 0; i < n; ++i) dst[i] = (uint8_t)(src[i] ^ ks[i]);
        src += n; dst += n; length -= n;
        ++st[12];
    }
}

/* Poly1305 with 26-bit limbs (the standard "donna" arrangement), 64-bit intermediate products. */
typedef struct { uint32_t r[5], h[5], pad[4]; uint8_t buf[16]; size_t used; } poly_t;
static void poly_init(poly_t *p, const uint8_t key[32]) {
    p->r[0] = le32(key) & 0x3ffffff; p->r[1] = (le32(key + 3) >> 2) & 0x3ffff03; p->r[2] = (le32(key + 6) >> 4) & 0x3ffc0ff;
    p->r[3] = (le32(key + 9) >> 6) & 0x3f03fff; p->r[4] = (le32(key + 12) >> 8) & 0x00fffff;
    for (int i = 0; i < 5; ++i) p->h[i] = 0;
    for (int i = 0; i < 4; ++i) p->pad[i] = le32(key + 16 + 4 * i);
    p->used = 0;
}
static void poly_block(poly_t *p, const uint8_t *m, uint32_t hibit) {
    uint32_t r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4];
    uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = p->h[0] + (le32(m) & 0x3ffffff), h1 = p->h[1] + ((le32(m + 3) >> 2) & 0x3ffffff), h2 = p->h[2] + ((le32(m + 6) >> 4) & 0x3ffffff);
    uint32_t h3 = p->h[3] + ((le32(m + 9) >> 6) & 0x3ffffff), h4 = p->h[4] + ((le32(m + 12) >> 8) | hibit);
    uint64_t d0 = (uint64_t)h0 * r0 + (uint64_t)h1 * s4 + (uint64_t)h2 * s3 + (uint64_t)h3 * s2 + (uint64_t)h4 * s1;
    uint64_t d1 = (uint64_t)h0 * r1 + (uint64_t)h1 * r0 + (uint64_t)h2 * s4 + (uint64_t)h3 * s3 + (uint64_t)h4 * s2;
    uint64_t d2 = (uint64_t)h0 * r2 + (uint64_t)h1 * r1 + (uint64_t)h2 * r0 + (uint64_t)h3 * s4 + (uint64_t)h4 * s3;
    uint64_t d3 = (uint64_t)h0 * r3 + (uint64_t)h1 * r2 + (uint64_t)h2 * r1 + (uint64_t)h3 * r0 + (uint64_t)h4 * s4;
    uint64_t d4 = (uint64_t)h0 * r4 + (uint64_t)h1 * r3 + (uint64_t)h2 * r2 + (uint64_t)h3 * r1 + (uint64_t)h4 * r0;
    uint32_t c = (uint32_t)(d0 >> 26); h0 = (uint32_t)d0 & 0x3ffffff;
    d1 += c; c = (uint32_t)(d1 >> 26); h1 = (uint32_t)d1 & 0x3ffffff;
    d2 += c; c = (uint32_t)(d2 >> 26); h2 = (uint32_t)d2 & 0x3ffffff;
    d3 += c; c = (uint32_t)(d3 >> 26); h3 = (uint32_t)d3 & 0x3ffffff;
    d4 += c; c = (uint32_t)(d4 >> 26); h4 = (uint32_t)d4 & 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
    p->h[0] = h0; p->h[1] = h1; p->h[2] = h2; p->h[3] = h3; p->h[4] = h4;
}
static void poly_update(poly_t *p, const uint8_t *m, size_t n) {
    while (n) {
        if (p->used == 0 && n >= 16) { poly_block(p, m, 1u << 24); m += 16; n -= 16; continue; }
        size_t take = 16 - p->used; if (take > n) take = n;
        for (size_t i = 0; i < take; ++i) p->buf[p->used + i] = m[i];
        p->used += take; m += take; n -= take;
        if (p->used == 16) { poly_block(p, p->buf, 1u << 24); p->used = 0; }
    }
}
static void poly_final(poly_t *p, uint8_t tag[16]) {
    if (p->used) { p->buf[p->used] = 1; for (size_t i = p->used + 1; i < 16; ++i) p->buf[i] = 0; poly_block(p, p->buf, 0); }
    uint32_t h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4], c;
    c = h1 >> 26; h1 &= 0x3ffffff; h2 += c; c = h2 >> 26; h2 &= 0x3ffffff; h3 += c; c = h3 >> 26; h3 &= 0x3ffffff; h4 += c; c = h4 >> 26; h4 &= 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
    uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    uint32_t g4 = h4 + c - (1u << 26);
    uint32_t mask = (g4 >> 31) - 1;                                    /* all ones if h >= p (g4 did not go negative) */
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask; mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2; h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;
    h0 = (h0 | (h1 << 26)); h1 = ((h1 >> 6) | (h2 << 20)); h2 = ((h2 >> 12) | (h3 << 14)); h3 = ((h3 >> 18) | (h4 << 8));
    uint64_t f = (uint64_t)h0 + p->pad[0]; put_le32(tag, (uint32_t)f);
    f = (uint64_t)h1 + p->pad[1] + (f >> 32); put_le32(tag + 4, (uint32_t)f);
    f = (uint64_t)h2 + p->pad[2] + (f >> 32); put_le32(tag + 8, (uint32_t)f);
    f = (uint64_t)h3 + p->pad[3] + (f >> 32); put_le32(tag + 12, (uint32_t)f);
}
void caldera_poly1305(const uint8_t key[32], const void *data, size_t length, uint8_t tag[16]) {
    poly_t p; poly_init(&p, key); poly_update(&p, data, length); poly_final(&p, tag);
}

static void mac_data(const uint8_t otk[32], const void *aad, size_t aad_length, const void *cipher, size_t length, uint8_t tag[16]) {
    static const uint8_t zeros[16] = {0};
    poly_t p; poly_init(&p, otk);
    poly_update(&p, aad, aad_length); poly_update(&p, zeros, (16 - aad_length % 16) % 16);
    poly_update(&p, cipher, length); poly_update(&p, zeros, (16 - length % 16) % 16);
    uint8_t lens[16]; put_le64(lens, aad_length); put_le64(lens + 8, length);
    poly_update(&p, lens, 16);
    poly_final(&p, tag);
}
void caldera_aead_seal(const uint8_t key[32], const uint8_t nonce[12], const void *aad, size_t aad_length, const void *plain, size_t length, void *cipher, uint8_t tag[16]) {
    uint8_t otk[64] = {0}, zero[64] = {0};
    caldera_chacha20_xor(key, 0, nonce, zero, otk, 64);                  /* block 0 yields the one-time Poly1305 key */
    caldera_chacha20_xor(key, 1, nonce, plain, cipher, length);
    mac_data(otk, aad, aad_length, cipher, length, tag);
}
int caldera_aead_open(const uint8_t key[32], const uint8_t nonce[12], const void *aad, size_t aad_length, const void *cipher, size_t length, const uint8_t tag[16], void *plain) {
    uint8_t otk[64] = {0}, zero[64] = {0}, want[16];
    caldera_chacha20_xor(key, 0, nonce, zero, otk, 64);
    mac_data(otk, aad, aad_length, cipher, length, want);
    uint8_t diff = 0;
    for (int i = 0; i < 16; ++i) diff |= (uint8_t)(want[i] ^ tag[i]);
    if (diff) return 0;
    caldera_chacha20_xor(key, 1, nonce, cipher, plain, length);
    return 1;
}
