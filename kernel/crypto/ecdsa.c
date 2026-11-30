#include "ecdsa.h"
#include "bignum.h"
#include "sha256.h"
#include "sha512.h"

#define L 12u
typedef struct { uint32_t x[L], y[L], z[L]; } jp;
typedef struct { uint32_t n; bn_mont p, q; uint32_t b[L], gx[L], gy[L], pm2[L], qm2[L]; int ready; size_t bytes; } curve_t;
static curve_t curves[2];

static int hexv(char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }
static void parse_hex(uint32_t *out, const char *h) {
    size_t len = 0; while (h[len]) ++len;
    uint8_t buf[48];
    for (size_t i = 0; i < len / 2; ++i) buf[i] = (uint8_t)(hexv(h[2 * i]) * 16 + hexv(h[2 * i + 1]));
    bn_from_bytes(out, L, buf, len / 2);
}
static void minus2(uint32_t *r, const uint32_t *m, uint32_t n) { uint64_t borrow = 2; for (uint32_t i = 0; i < n; ++i) { uint64_t d = (uint64_t)m[i] - borrow; r[i] = (uint32_t)d; borrow = (d >> 63) & 1; } }

static curve_t *curve_get(caldera_curve k) {
    curve_t *c = &curves[k];
    if (c->ready) return c;
    uint32_t p[L], q[L];
    if (k == CALDERA_P256) {
        c->n = 8; c->bytes = 32;
        parse_hex(p, "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff");
        parse_hex(q, "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551");
        parse_hex(c->b, "5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b");
        parse_hex(c->gx, "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296");
        parse_hex(c->gy, "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5");
    } else {
        c->n = 12; c->bytes = 48;
        parse_hex(p, "fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff");
        parse_hex(q, "ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973");
        parse_hex(c->b, "b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef");
        parse_hex(c->gx, "aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7");
        parse_hex(c->gy, "3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f");
    }
    bn_mont_init(&c->p, p, c->n); bn_mont_init(&c->q, q, c->n);
    minus2(c->pm2, p, c->n); minus2(c->qm2, q, c->n);
    c->ready = 1;
    return c;
}

static void cp(uint32_t *d, const uint32_t *s, uint32_t n) { for (uint32_t i = 0; i < n; ++i) d[i] = s[i]; }
static int jinf(const curve_t *c, const jp *a) { return bn_is_zero(a->z, c->n); }

static void jdouble(const curve_t *c, jp *r, const jp *a) {
    const bn_mont *f = &c->p; uint32_t n = c->n;
    if (jinf(c, a)) { *r = *a; return; }
    static uint32_t delta[L], gamma[L], beta[L], alpha[L], t1[L], t2[L], x3[L], z3[L], y3[L];      /* static scratch: user stacks are 8 KiB */
    bn_mont_mul(f, delta, a->z, a->z); bn_mont_mul(f, gamma, a->y, a->y); bn_mont_mul(f, beta, a->x, gamma);
    bn_mod_sub(f, t1, a->x, delta); bn_mod_add(f, t2, a->x, delta); bn_mont_mul(f, alpha, t1, t2);
    bn_mod_add(f, t1, alpha, alpha); bn_mod_add(f, alpha, t1, alpha);                         /* 3 (X - Z^2)(X + Z^2) */
    bn_mont_mul(f, t1, alpha, alpha); bn_mod_add(f, t2, beta, beta); bn_mod_add(f, t2, t2, t2); bn_mod_add(f, t2, t2, t2);   /* 8 beta in t2 */
    bn_mod_sub(f, x3, t1, t2);
    bn_mod_add(f, t1, a->y, a->z); bn_mont_mul(f, t1, t1, t1); bn_mod_sub(f, t1, t1, gamma); bn_mod_sub(f, z3, t1, delta);
    bn_mod_add(f, t1, beta, beta); bn_mod_add(f, t1, t1, t1); bn_mod_sub(f, t1, t1, x3); bn_mont_mul(f, t1, alpha, t1);          /* alpha (4 beta - X3) */
    bn_mont_mul(f, t2, gamma, gamma); bn_mod_add(f, t2, t2, t2); bn_mod_add(f, t2, t2, t2); bn_mod_add(f, t2, t2, t2);          /* 8 gamma^2 */
    bn_mod_sub(f, y3, t1, t2);
    cp(r->x, x3, n); cp(r->y, y3, n); cp(r->z, z3, n);
}

static void jadd(const curve_t *c, jp *r, const jp *p, const jp *q) {
    const bn_mont *f = &c->p; uint32_t n = c->n;
    if (jinf(c, p)) { *r = *q; return; }
    if (jinf(c, q)) { *r = *p; return; }
    static uint32_t z1z1[L], z2z2[L], u1[L], u2[L], s1[L], s2[L], h[L], i[L], j[L], rr[L], v[L], t[L], x3[L], y3[L], z3[L];
    bn_mont_mul(f, z1z1, p->z, p->z); bn_mont_mul(f, z2z2, q->z, q->z);
    bn_mont_mul(f, u1, p->x, z2z2); bn_mont_mul(f, u2, q->x, z1z1);
    bn_mont_mul(f, t, q->z, z2z2); bn_mont_mul(f, s1, p->y, t);
    bn_mont_mul(f, t, p->z, z1z1); bn_mont_mul(f, s2, q->y, t);
    bn_mod_sub(f, h, u2, u1); bn_mod_sub(f, rr, s2, s1);
    if (bn_is_zero(h, n)) { if (bn_is_zero(rr, n)) { jdouble(c, r, p); return; } for (uint32_t k = 0; k < n; ++k) { r->x[k] = r->y[k] = r->z[k] = 0; } return; }
    bn_mod_add(f, rr, rr, rr);
    bn_mod_add(f, i, h, h); bn_mont_mul(f, i, i, i); bn_mont_mul(f, j, h, i); bn_mont_mul(f, v, u1, i);
    bn_mont_mul(f, x3, rr, rr); bn_mod_sub(f, x3, x3, j); bn_mod_sub(f, x3, x3, v); bn_mod_sub(f, x3, x3, v);
    bn_mod_sub(f, t, v, x3); bn_mont_mul(f, y3, rr, t); bn_mont_mul(f, t, s1, j); bn_mod_add(f, t, t, t); bn_mod_sub(f, y3, y3, t);
    bn_mod_add(f, t, p->z, q->z); bn_mont_mul(f, t, t, t); bn_mod_sub(f, t, t, z1z1); bn_mod_sub(f, t, t, z2z2); bn_mont_mul(f, z3, t, h);
    cp(r->x, x3, n); cp(r->y, y3, n); cp(r->z, z3, n);
}

static int on_curve(const curve_t *c, const uint32_t *x, const uint32_t *y) {         /* x, y normal domain */
    const bn_mont *f = &c->p; uint32_t n = c->n;
    if (bn_cmp(x, f->m, n) >= 0 || bn_cmp(y, f->m, n) >= 0) return 0;
    static uint32_t xm[L], ym[L], bm[L], l[L], r[L], t[L];
    bn_to_mont(f, xm, x); bn_to_mont(f, ym, y); bn_to_mont(f, bm, c->b);
    bn_mont_mul(f, l, ym, ym);
    bn_mont_mul(f, r, xm, xm); bn_mont_mul(f, r, r, xm);                              /* x^3 */
    bn_mod_add(f, t, xm, xm); bn_mod_add(f, t, t, xm); bn_mod_sub(f, r, r, t);        /* - 3x */
    bn_mod_add(f, r, r, bm);
    return bn_cmp(l, r, n) == 0;
}

int caldera_ecdsa_verify(caldera_curve k, const uint8_t *pub, size_t pub_len, const uint8_t *hash, size_t hash_len,
                         const uint8_t *rb, size_t r_len, const uint8_t *sb, size_t s_len) {
    if ((k != CALDERA_P256 && k != CALDERA_P384) || !pub || !hash || !rb || !sb) return 0;
    curve_t *c = curve_get(k); uint32_t n = c->n; size_t cb = c->bytes;
    if (pub_len != 1 + 2 * cb || pub[0] != 4 || r_len == 0 || s_len == 0 || hash_len == 0) return 0;
    static uint32_t qx[L], qy[L], r[L], s[L];
    if (!bn_from_bytes(qx, L, pub + 1, cb) || !bn_from_bytes(qy, L, pub + 1 + cb, cb)) return 0;
    if (!bn_from_bytes(r, L, rb, r_len) || !bn_from_bytes(s, L, sb, s_len)) return 0;
    if (bn_is_zero(r, n) || bn_is_zero(s, n) || bn_cmp(r, c->q.m, n) >= 0 || bn_cmp(s, c->q.m, n) >= 0) return 0;
    for (uint32_t i = n; i < L; ++i) if (r[i] || s[i]) return 0;
    if (!on_curve(c, qx, qy)) return 0;
    /* e = leftmost bits of the hash, reduced mod n */
    static uint32_t e[L]; bn_from_bytes(e, L, hash, hash_len > cb ? cb : hash_len);
    if (bn_cmp(e, c->q.m, n) >= 0) bn_mod_sub(&c->q, e, e, c->q.m);
    /* w = s^-1; u1 = e w; u2 = r w (mod n) */
    static uint32_t w[L], wm[L], u1[L], u2[L];
    bn_mod_exp(&c->q, w, s, c->qm2, n); bn_to_mont(&c->q, wm, w);
    bn_mont_mul(&c->q, u1, e, wm); bn_mont_mul(&c->q, u2, r, wm);
    /* R = u1 G + u2 Q (Shamir's trick) */
    static jp g, q, gq, acc, tab[4];
    static uint32_t one[L]; bn_mod_one(&c->p, one);
    bn_to_mont(&c->p, g.x, c->gx); bn_to_mont(&c->p, g.y, c->gy); cp(g.z, one, n);
    bn_to_mont(&c->p, q.x, qx); bn_to_mont(&c->p, q.y, qy); cp(q.z, one, n);
    jadd(c, &gq, &g, &q);
    tab[1] = g; tab[2] = q; tab[3] = gq;
    for (uint32_t i = 0; i < n; ++i) acc.x[i] = acc.y[i] = acc.z[i] = 0;
    uint32_t bits = bn_bits(u1, n), b2 = bn_bits(u2, n); if (b2 > bits) bits = b2;
    for (uint32_t i = bits; i-- > 0;) {
        jdouble(c, &acc, &acc);
        unsigned sel = ((u1[i / 32] >> (i % 32)) & 1u) | (((u2[i / 32] >> (i % 32)) & 1u) << 1);
        if (sel) jadd(c, &acc, &acc, &tab[sel]);
    }
    if (jinf(c, &acc)) return 0;
    static uint32_t zn[L], zi[L], zim[L], zi2[L], xm[L], xr[L];
    bn_from_mont(&c->p, zn, acc.z); bn_mod_exp(&c->p, zi, zn, c->pm2, n); bn_to_mont(&c->p, zim, zi);
    bn_mont_mul(&c->p, zi2, zim, zim); bn_mont_mul(&c->p, xm, acc.x, zi2); bn_from_mont(&c->p, xr, xm);
    if (bn_cmp(xr, c->q.m, n) >= 0) bn_mod_sub(&c->q, xr, xr, c->q.m);
    return bn_cmp(xr, r, n) == 0;
}

/* ---- RSA ---- */
static size_t hlen_of(caldera_hash_alg a) { return a == CALDERA_HASH_SHA384 ? 48 : 32; }
static int rsa_public(const uint8_t *nb, size_t nl, const uint8_t *eb, size_t el, const uint8_t *sig, size_t sl, uint8_t *em, size_t *emlen) {
    while (nl && nb[0] == 0) { ++nb; --nl; }
    if (nl < 256 || nl > 512 || sl != nl || el == 0 || el > 4) return 0;
    static uint32_t nm[BN_MAX_LIMBS], s[BN_MAX_LIMBS], e[2], r[BN_MAX_LIMBS];
    uint32_t limbs = (uint32_t)((nl + 3) / 4);
    if (!bn_from_bytes(nm, limbs, nb, nl) || !bn_from_bytes(s, limbs, sig, sl) || !bn_from_bytes(e, 2, eb, el)) return 0;
    static bn_mont ctx;
    if (!bn_mont_init(&ctx, nm, limbs)) return 0;
    if (bn_cmp(s, nm, limbs) >= 0 || (e[0] & 1) == 0 || (e[0] < 3 && !e[1])) return 0;
    bn_mod_exp(&ctx, r, s, e, 2);
    bn_to_bytes(em, nl, r, limbs); *emlen = nl;
    return 1;
}
int caldera_rsa_pkcs1_verify(const uint8_t *n, size_t n_len, const uint8_t *e, size_t e_len, caldera_hash_alg alg, const uint8_t *hash, const uint8_t *sig, size_t sig_len) {
    static const uint8_t p256[] = { 0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20 };
    static const uint8_t p384[] = { 0x30,0x41,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x02,0x05,0x00,0x04,0x30 };
    const uint8_t *pre = alg == CALDERA_HASH_SHA384 ? p384 : p256; size_t pl = alg == CALDERA_HASH_SHA384 ? sizeof p384 : sizeof p256, hl = hlen_of(alg);
    static uint8_t em[512]; size_t k;
    if (!rsa_public(n, n_len, e, e_len, sig, sig_len, em, &k)) return 0;
    size_t t = pl + hl;
    if (k < t + 11) return 0;
    uint8_t bad = em[0] ^ 0x00; bad |= em[1] ^ 0x01;
    size_t ps = k - t - 3;
    for (size_t i = 0; i < ps; ++i) bad |= em[2 + i] ^ 0xFF;
    bad |= em[2 + ps];
    for (size_t i = 0; i < pl; ++i) bad |= em[3 + ps + i] ^ pre[i];
    for (size_t i = 0; i < hl; ++i) bad |= em[3 + ps + pl + i] ^ hash[i];
    return bad == 0;
}
static void hash_buf(caldera_hash_alg a, const uint8_t *d, size_t n, uint8_t *out) { if (a == CALDERA_HASH_SHA384) caldera_sha384(d, n, out); else caldera_sha256(d, n, out); }
int caldera_rsa_pss_verify(const uint8_t *n, size_t n_len, const uint8_t *e, size_t e_len, caldera_hash_alg alg, const uint8_t *hash, const uint8_t *sig, size_t sig_len) {
    size_t hl = hlen_of(alg), k; static uint8_t emfull[512];
    if (!rsa_public(n, n_len, e, e_len, sig, sig_len, emfull, &k)) return 0;
    /* the encoded message is emBits = modBits - 1 bits long: drop the leading zero byte when the modulus top bit is set */
    while (n_len && n[0] == 0) { ++n; --n_len; }
    unsigned top = n[0], bitsin = 0; while (top) { ++bitsin; top >>= 1; }
    size_t modbits = (n_len - 1) * 8 + bitsin, embits = modbits - 1, emlen = (embits + 7) / 8;
    const uint8_t *em = emfull + (k - emlen);
    if (emlen < hl + hl + 2 || em[emlen - 1] != 0xBC) return 0;
    size_t dblen = emlen - hl - 1;
    static uint8_t db[512], mask[512 + 64]; const uint8_t *h = em + dblen;
    unsigned unused = (unsigned)(8 * emlen - embits);
    if (em[0] >> (8 - unused) && unused) return 0;
    /* MGF1 */
    uint8_t seed[48 + 4], dig[48];
    for (size_t i = 0; i < hl; ++i) seed[i] = h[i];
    for (uint32_t ctr = 0; (size_t)ctr * hl < dblen; ++ctr) { seed[hl] = (uint8_t)(ctr >> 24); seed[hl + 1] = (uint8_t)(ctr >> 16); seed[hl + 2] = (uint8_t)(ctr >> 8); seed[hl + 3] = (uint8_t)ctr; hash_buf(alg, seed, hl + 4, dig); for (size_t i = 0; i < hl; ++i) mask[ctr * hl + i] = dig[i]; }
    for (size_t i = 0; i < dblen; ++i) db[i] = em[i] ^ mask[i];
    if (unused) db[0] &= (uint8_t)(0xFF >> unused);
    size_t pad = dblen - hl - 1; uint8_t bad = 0;
    for (size_t i = 0; i < pad; ++i) bad |= db[i];
    bad |= db[pad] ^ 0x01;
    if (bad) return 0;
    static uint8_t mp[8 + 48 + 48]; for (int i = 0; i < 8; ++i) mp[i] = 0;
    for (size_t i = 0; i < hl; ++i) { mp[8 + i] = hash[i]; mp[8 + hl + i] = db[dblen - hl + i]; }
    hash_buf(alg, mp, 8 + 2 * hl, dig);
    for (size_t i = 0; i < hl; ++i) bad |= dig[i] ^ h[i];
    return bad == 0;
}
