#include "ed25519.h"
#include "sha512.h"
/* Ed25519 (RFC 8032) in the compact TweetNaCl style: 16x16-bit-limb field arithmetic, extended twisted-Edwards coordinates. The curve
 * constants below were computed with Python integers when this file was generated (d = -121665/121666, the base point from y = 4/5,
 * sqrt(-1) = 2^((p-1)/4), the group order L), not typed in. Verification also rejects S >= L (RFC 8032 section 5.1.7) so signatures
 * cannot be malleated. Public keys are not checked for a non-canonical y (>= p); callers that need that should compare encodings. */
typedef int64_t gf[16];
static const gf gf0 = {0}, gf1 = {1};
static const gf D  = { 0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203 };
static const gf D2 = { 0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406 };
static const gf X  = { 0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169 };
static const gf Y  = { 0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666 };
static const gf I  = { 0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83 };
static const int64_t L[32] = { 237, 211, 245, 92, 26, 99, 18, 88, 214, 156, 247, 162, 222, 249, 222, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16 };
static void car25519(gf o) {
    for (int i = 0; i < 16; ++i) {
        o[i] += (int64_t)1 << 16;
        int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * ((int64_t)1 << 16);
    }
}
static void sel25519(gf p, gf q, int b) {
    int64_t c = ~((int64_t)b - 1);
    for (int i = 0; i < 16; ++i) { int64_t t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
static void pack25519(uint8_t *o, const gf n) {
    gf m, t;
    for (int i = 0; i < 16; ++i) t[i] = n[i];
    car25519(t); car25519(t); car25519(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) { o[2 * i] = (uint8_t)(t[i] & 0xff); o[2 * i + 1] = (uint8_t)(t[i] >> 8); }
}
static void unpack25519(gf o, const uint8_t *n) {
    for (int i = 0; i < 16; ++i) o[i] = n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}
static void A(gf o, const gf a, const gf b) { for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i]; }
static void Z(gf o, const gf a, const gf b) { for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i]; }
static void M(gf o, const gf a, const gf b) {
    int64_t t[31];
    for (int i = 0; i < 31; ++i) t[i] = 0;
    for (int i = 0; i < 16; ++i) for (int j = 0; j < 16; ++j) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i) o[i] = t[i];
    car25519(o); car25519(o);
}
static void S(gf o, const gf a) { M(o, a, a); }
static void inv25519(gf o, const gf i) {
    gf c;
    for (int a = 0; a < 16; ++a) c[a] = i[a];
    for (int a = 253; a >= 0; --a) { S(c, c); if (a != 2 && a != 4) M(c, c, i); }
    for (int a = 0; a < 16; ++a) o[a] = c[a];
}


static int vn(const uint8_t *x, const uint8_t *y, int n) { uint32_t d = 0; for (int i = 0; i < n; ++i) d |= (uint32_t)(x[i] ^ y[i]); return (int)((1u & ((d - 1) >> 8)) - 1); }   /* 0 if equal, -1 if not */
static void set25519(gf r, const gf a) { for (int i = 0; i < 16; ++i) r[i] = a[i]; }
static void pow2523(gf o, const gf i) {
    gf c; set25519(c, i);
    for (int a = 250; a >= 0; --a) { S(c, c); if (a != 1) M(c, c, i); }
    set25519(o, c);
}
static int neq25519(const gf a, const gf b) { uint8_t c[32], d[32]; pack25519(c, a); pack25519(d, b); return vn(c, d, 32); }
static uint8_t par25519(const gf a) { uint8_t d[32]; pack25519(d, a); return d[0] & 1; }

static void add(gf p[4], gf q[4]) {
    gf a, b, c, d, t, e, f, g, h;
    Z(a, p[1], p[0]); Z(t, q[1], q[0]); M(a, a, t);
    A(b, p[0], p[1]); A(t, q[0], q[1]); M(b, b, t);
    M(c, p[3], q[3]); M(c, c, D2);
    M(d, p[2], q[2]); A(d, d, d);
    Z(e, b, a); Z(f, d, c); A(g, d, c); A(h, b, a);
    M(p[0], e, f); M(p[1], h, g); M(p[2], g, f); M(p[3], e, h);
}
static void cswap(gf p[4], gf q[4], uint8_t b) { for (int i = 0; i < 4; ++i) sel25519(p[i], q[i], b); }
static void pack(uint8_t *r, gf p[4]) {
    gf tx, ty, zi;
    inv25519(zi, p[2]); M(tx, p[0], zi); M(ty, p[1], zi);
    pack25519(r, ty); r[31] ^= (uint8_t)(par25519(tx) << 7);
}
static void scalarmult(gf p[4], gf q[4], const uint8_t *s) {
    set25519(p[0], gf0); set25519(p[1], gf1); set25519(p[2], gf1); set25519(p[3], gf0);
    for (int i = 255; i >= 0; --i) {
        uint8_t b = (uint8_t)((s[i / 8] >> (i & 7)) & 1);
        cswap(p, q, b); add(q, p); add(p, p); cswap(p, q, b);
    }
}
static void scalarbase(gf p[4], const uint8_t *s) {
    gf q[4];
    set25519(q[0], X); set25519(q[1], Y); set25519(q[2], gf1); M(q[3], X, Y);
    scalarmult(p, q, s);
}
static void modL(uint8_t *r, int64_t x[64]) {
    int64_t carry; int i, j;
    for (i = 63; i >= 32; --i) {
        carry = 0;
        for (j = i - 32; j < i - 12; ++j) { x[j] += carry - 16 * x[i] * L[j - (i - 32)]; carry = (x[j] + 128) >> 8; x[j] -= carry * 256; }
        x[j] += carry; x[i] = 0;
    }
    carry = 0;
    for (j = 0; j < 32; ++j) { x[j] += carry - (x[31] >> 4) * L[j]; carry = x[j] >> 8; x[j] &= 255; }
    for (j = 0; j < 32; ++j) x[j] -= carry * L[j];
    for (i = 0; i < 32; ++i) { x[i + 1] += x[i] >> 8; r[i] = (uint8_t)(x[i] & 255); }
}
static void reduce(uint8_t *r) {                     /* a 64-byte little-endian number, in place, mod L (result in r[0..31]) */
    int64_t x[64];
    for (int i = 0; i < 64; ++i) x[i] = (int64_t)r[i];
    for (int i = 0; i < 64; ++i) r[i] = 0;
    modL(r, x);
}
static int unpackneg(gf r[4], const uint8_t p[32]) {
    gf t, chk, num, den, den2, den4, den6;
    set25519(r[2], gf1); unpack25519(r[1], p);
    S(num, r[1]); M(den, num, D); Z(num, num, r[2]); A(den, r[2], den);
    S(den2, den); S(den4, den2); M(den6, den4, den2); M(t, den6, num); M(t, t, den);
    pow2523(t, t); M(t, t, num); M(t, t, den); M(t, t, den); M(r[0], t, den);
    S(chk, r[0]); M(chk, chk, den); if (neq25519(chk, num)) M(r[0], r[0], I);
    S(chk, r[0]); M(chk, chk, den); if (neq25519(chk, num)) return -1;
    if (par25519(r[0]) == (p[31] >> 7)) Z(r[0], gf0, r[0]);
    M(r[3], r[0], r[1]);
    return 0;
}
static void expand_seed(const uint8_t seed[32], uint8_t d[64]) {
    caldera_sha512(seed, 32, d);
    d[0] &= 248; d[31] &= 127; d[31] |= 64;
}
void caldera_ed25519_pubkey(uint8_t pub[32], const uint8_t seed[32]) {
    uint8_t d[64]; gf p[4];
    expand_seed(seed, d);
    scalarbase(p, d);
    pack(pub, p);
}
void caldera_ed25519_sign(uint8_t sig[64], const void *msg, size_t length, const uint8_t seed[32], const uint8_t pub[32]) {
    uint8_t d[64], r[64], h[64]; gf p[4]; caldera_sha512_ctx c;
    expand_seed(seed, d);
    caldera_sha512_init(&c); caldera_sha512_update(&c, d + 32, 32); caldera_sha512_update(&c, msg, length); caldera_sha512_final(&c, r);
    reduce(r);
    scalarbase(p, r); pack(sig, p);                                              /* R = r*B */
    caldera_sha512_init(&c); caldera_sha512_update(&c, sig, 32); caldera_sha512_update(&c, pub, 32); caldera_sha512_update(&c, msg, length); caldera_sha512_final(&c, h);
    reduce(h);
    int64_t x[64];
    for (int i = 0; i < 64; ++i) x[i] = 0;
    for (int i = 0; i < 32; ++i) x[i] = (int64_t)r[i];
    for (int i = 0; i < 32; ++i) for (int j = 0; j < 32; ++j) x[i + j] += (int64_t)h[i] * (int64_t)d[j];
    modL(sig + 32, x);                                                            /* S = r + h*a mod L */
}
int caldera_ed25519_verify(const uint8_t sig[64], const void *msg, size_t length, const uint8_t pub[32]) {
    uint8_t h[64], t[32]; gf p[4], q[4]; caldera_sha512_ctx c;
    /* S must be below L, or the signature could be altered without invalidating it */
    { int less = 0, decided = 0; for (int i = 31; i >= 0 && !decided; --i) { if (sig[32 + i] < L[i]) { less = 1; decided = 1; } else if (sig[32 + i] > L[i]) decided = 1; } if (!less) return 0; }
    if (unpackneg(q, pub)) return 0;
    caldera_sha512_init(&c); caldera_sha512_update(&c, sig, 32); caldera_sha512_update(&c, pub, 32); caldera_sha512_update(&c, msg, length); caldera_sha512_final(&c, h);
    reduce(h);
    scalarmult(p, q, h);                                                          /* h * (-A) */
    scalarbase(q, sig + 32); add(p, q);                                           /* S*B - h*A */
    pack(t, p);
    return vn(sig, t, 32) == 0;
}
