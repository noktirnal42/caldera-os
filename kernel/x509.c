#include "x509.h"
#include "crypto/sha256.h"
#include "crypto/sha512.h"

typedef struct { const uint8_t *p; size_t n; } der_t;
static int der_next(der_t *in, uint8_t *tag, der_t *val, der_t *whole) {
    if (in->n < 2) return 0;
    const uint8_t *s = in->p; *tag = s[0];
    if ((s[0] & 0x1F) == 0x1F) return 0;                       /* high tag numbers are not used here */
    size_t len = s[1], hdr = 2;
    if (len & 0x80) {
        size_t nb = len & 0x7F; if (nb == 0 || nb > 3 || in->n < 2 + nb) return 0;
        len = 0; for (size_t i = 0; i < nb; ++i) len = (len << 8) | s[2 + i];
        hdr = 2 + nb;
        if (len < 128 || (nb > 1 && s[2] == 0)) return 0;     /* DER: minimal length encoding */
    }
    if (len > in->n - hdr) return 0;
    val->p = s + hdr; val->n = len;
    if (whole) { whole->p = s; whole->n = hdr + len; }
    in->p += hdr + len; in->n -= hdr + len;
    return 1;
}
static int expect(der_t *in, uint8_t want, der_t *val, der_t *whole) { uint8_t t; return der_next(in, &t, val, whole) && t == want; }
static int oid_is(der_t o, const uint8_t *oid, size_t n) { if (o.n != n) return 0; for (size_t i = 0; i < n; ++i) if (o.p[i] != oid[i]) return 0; return 1; }
#define OID(v, ...) static const uint8_t v[] = { __VA_ARGS__ }
OID(O_ECDSA256, 0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03,0x02); OID(O_ECDSA384, 0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03,0x03);
OID(O_RSA256, 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0B); OID(O_RSA384, 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0C);
OID(O_RSAENC, 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x01); OID(O_ECPUB, 0x2A,0x86,0x48,0xCE,0x3D,0x02,0x01);
OID(O_P256, 0x2A,0x86,0x48,0xCE,0x3D,0x03,0x01,0x07); OID(O_P384, 0x2B,0x81,0x04,0x00,0x22);
OID(O_BC, 0x55,0x1D,0x13); OID(O_KU, 0x55,0x1D,0x0F); OID(O_SAN, 0x55,0x1D,0x11); OID(O_EKU, 0x55,0x1D,0x25); OID(O_NC, 0x55,0x1D,0x1E);
OID(O_SKI, 0x55,0x1D,0x0E); OID(O_AKI, 0x55,0x1D,0x23); OID(O_POL, 0x55,0x1D,0x20); OID(O_AIA, 0x2B,0x06,0x01,0x05,0x05,0x07,0x01,0x01); OID(O_CRLDP, 0x55,0x1D,0x1F);
OID(O_SCT, 0x2B,0x06,0x01,0x04,0x01,0xD6,0x79,0x02,0x04,0x02);
OID(O_SERVERAUTH, 0x2B,0x06,0x01,0x05,0x05,0x07,0x03,0x01); OID(O_ANYEKU, 0x55,0x1D,0x25,0x00);

static int sig_alg_of(der_t algid) {                          /* algid: the contents of AlgorithmIdentifier */
    der_t in = algid, oid; if (!expect(&in, 0x06, &oid, 0)) return -1;
    if (oid_is(oid, O_ECDSA256, sizeof O_ECDSA256)) return X509_SIG_ECDSA_SHA256;
    if (oid_is(oid, O_ECDSA384, sizeof O_ECDSA384)) return X509_SIG_ECDSA_SHA384;
    if (oid_is(oid, O_RSA256, sizeof O_RSA256)) return X509_SIG_RSA_SHA256;
    if (oid_is(oid, O_RSA384, sizeof O_RSA384)) return X509_SIG_RSA_SHA384;
    return X509_SIG_NONE;
}
static int two(const uint8_t *p) { return (p[0] - '0') * 10 + (p[1] - '0'); }
static int digits(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; ++i) if (p[i] < '0' || p[i] > '9') return 0; return 1; }
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2; int64_t era = (y >= 0 ? y : y - 399) / 400; unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
static int parse_time(uint8_t tag, der_t v, int64_t *out) {
    int64_t y; const uint8_t *p = v.p;
    if (tag == 0x17) { if (v.n != 13 || p[12] != 'Z' || !digits(p, 12)) return 0; y = two(p); y += y < 50 ? 2000 : 1900; p += 2; }
    else if (tag == 0x18) { if (v.n != 15 || p[14] != 'Z' || !digits(p, 14)) return 0; y = two(p) * 100 + two(p + 2); p += 4; }
    else return 0;
    int mo = two(p), d = two(p + 2), h = two(p + 4), mi = two(p + 6), s = two(p + 8);
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60) return 0;
    *out = days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + s;
    return 1;
}
static int span(const der_t *d, x509_span *s) { s->p = d->p; s->n = d->n; return 1; }
static x509_span strip_zero(der_t v) { x509_span s = { v.p, v.n }; while (s.n > 1 && s.p[0] == 0) { ++s.p; --s.n; } return s; }

static int parse_extensions(der_t exts, caldera_x509 *c) {
    der_t seq; if (!expect(&exts, 0x30, &seq, 0) || exts.n) return 0;
    while (seq.n) {
        der_t e, oid, val; uint8_t t; int critical = 0;
        if (!expect(&seq, 0x30, &e, 0) || !expect(&e, 0x06, &oid, 0)) return 0;
        if (e.n && e.p[0] == 0x01) { der_t b; if (!expect(&e, 0x01, &b, 0) || b.n != 1) return 0; critical = b.p[0] != 0; }
        if (!expect(&e, 0x04, &val, 0) || e.n) return 0;
        if (oid_is(oid, O_BC, sizeof O_BC)) {
            der_t s = val, in; if (!expect(&s, 0x30, &in, 0) || s.n) return 0;
            c->has_bc = 1; c->is_ca = 0; c->path_len = -1;
            if (in.n && in.p[0] == 0x01) { der_t b; if (!expect(&in, 0x01, &b, 0) || b.n != 1) return 0; c->is_ca = b.p[0] != 0; }
            if (in.n && in.p[0] == 0x02) { der_t b; if (!expect(&in, 0x02, &b, 0) || b.n != 1 || (b.p[0] & 0x80)) return 0; c->path_len = b.p[0]; }
            if (in.n) return 0;
        } else if (oid_is(oid, O_KU, sizeof O_KU)) {
            der_t s = val, bits; if (!expect(&s, 0x03, &bits, 0) || s.n || bits.n < 2) return 0;
            c->has_ku = 1; c->ku_digital_signature = (bits.p[1] & 0x80) != 0; c->ku_cert_sign = (bits.p[1] & 0x04) != 0;
        } else if (oid_is(oid, O_EKU, sizeof O_EKU)) {
            der_t s = val, in; if (!expect(&s, 0x30, &in, 0) || s.n) return 0;
            c->has_eku = 1;
            while (in.n) { der_t o; if (!expect(&in, 0x06, &o, 0)) return 0; if (oid_is(o, O_SERVERAUTH, sizeof O_SERVERAUTH) || oid_is(o, O_ANYEKU, sizeof O_ANYEKU)) c->eku_server_auth = 1; }
        } else if (oid_is(oid, O_SAN, sizeof O_SAN)) {
            der_t s = val, in; if (!expect(&s, 0x30, &in, 0) || s.n) return 0;
            while (in.n) { der_t g; if (!der_next(&in, &t, &g, 0)) return 0; if (t == 0x82) { if (c->n_san < X509_MAX_SAN) span(&g, &c->san[c->n_san++]); } }
        } else if (oid_is(oid, O_SKI, sizeof O_SKI) || oid_is(oid, O_AKI, sizeof O_AKI) || oid_is(oid, O_POL, sizeof O_POL) || oid_is(oid, O_AIA, sizeof O_AIA) || oid_is(oid, O_CRLDP, sizeof O_CRLDP) || oid_is(oid, O_SCT, sizeof O_SCT)) {
            /* understood well enough to ignore */
        } else if (critical) return -1;                       /* unknown or unsupported critical extension (including name constraints) */
        (void)O_NC;
    }
    return 1;
}

int caldera_x509_parse(const uint8_t *der, size_t len, caldera_x509 *c) {
    for (size_t i = 0; i < sizeof *c; ++i) ((uint8_t *)c)[i] = 0;
    c->path_len = -1;
    der_t in = { der, len }, cert, whole;
    if (!expect(&in, 0x30, &cert, &whole) || in.n) return X509_E_PARSE;
    c->der.p = whole.p; c->der.n = whole.n;
    der_t tbs, tbs_whole, algid, sigbits;
    if (!expect(&cert, 0x30, &tbs, &tbs_whole) || !expect(&cert, 0x30, &algid, 0) || !expect(&cert, 0x03, &sigbits, 0) || cert.n) return X509_E_PARSE;
    c->tbs.p = tbs_whole.p; c->tbs.n = tbs_whole.n;
    if (sigbits.n < 2 || sigbits.p[0] != 0) return X509_E_PARSE;
    c->signature.p = sigbits.p + 1; c->signature.n = sigbits.n - 1;
    int alg = sig_alg_of(algid); if (alg < 0) return X509_E_PARSE;
    c->sig_alg = alg;
    der_t t = tbs, ver, serial, inner_alg, issuer, validity, subject, spki, issuer_w, subject_w;
    if (t.n && t.p[0] == 0xA0) { der_t v; if (!expect(&t, 0xA0, &ver, 0) || !expect(&ver, 0x02, &v, 0) || ver.n || v.n != 1 || v.p[0] != 2) return X509_E_PARSE; }   /* v3 only */
    else return X509_E_PARSE;
    if (!expect(&t, 0x02, &serial, 0) || !expect(&t, 0x30, &inner_alg, 0)) return X509_E_PARSE;
    if (inner_alg.n != algid.n) return X509_E_PARSE;
    for (size_t i = 0; i < algid.n; ++i) if (inner_alg.p[i] != algid.p[i]) return X509_E_PARSE;           /* the two signature algorithm fields must agree */
    if (!expect(&t, 0x30, &issuer, &issuer_w) || !expect(&t, 0x30, &validity, 0) || !expect(&t, 0x30, &subject, &subject_w) || !expect(&t, 0x30, &spki, 0)) return X509_E_PARSE;
    c->issuer.p = issuer_w.p; c->issuer.n = issuer_w.n; c->subject.p = subject_w.p; c->subject.n = subject_w.n;
    { uint8_t t1, t2; der_t a, b; if (!der_next(&validity, &t1, &a, 0) || !der_next(&validity, &t2, &b, 0) || validity.n || !parse_time(t1, a, &c->not_before) || !parse_time(t2, b, &c->not_after)) return X509_E_PARSE; }
    { der_t alg, bits, oid, params; if (!expect(&spki, 0x30, &alg, 0) || !expect(&spki, 0x03, &bits, 0) || spki.n || !expect(&alg, 0x06, &oid, 0) || bits.n < 2 || bits.p[0] != 0) return X509_E_PARSE;
      if (oid_is(oid, O_ECPUB, sizeof O_ECPUB)) {
          if (!expect(&alg, 0x06, &params, 0) || alg.n) return X509_E_PARSE;
          if (oid_is(params, O_P256, sizeof O_P256)) c->curve = CALDERA_P256; else if (oid_is(params, O_P384, sizeof O_P384)) c->curve = CALDERA_P384; else return X509_E_ALG;
          c->key_type = X509_KEY_EC; c->ec_point.p = bits.p + 1; c->ec_point.n = bits.n - 1;
      } else if (oid_is(oid, O_RSAENC, sizeof O_RSAENC)) {
          der_t k = { bits.p + 1, bits.n - 1 }, seq, nn, ee; if (!expect(&k, 0x30, &seq, 0) || k.n || !expect(&seq, 0x02, &nn, 0) || !expect(&seq, 0x02, &ee, 0) || seq.n) return X509_E_PARSE;
          c->key_type = X509_KEY_RSA; c->rsa_n = strip_zero(nn); c->rsa_e = strip_zero(ee);
      } else return X509_E_ALG; }
    /* optional issuerUniqueID [1], subjectUniqueID [2] are ignored; extensions are [3] */
    while (t.n) {
        uint8_t tag; der_t v; if (!der_next(&t, &tag, &v, 0)) return X509_E_PARSE;
        if (tag == 0xA3) { int r = parse_extensions(v, c); if (r < 0) return X509_E_CRITICAL; if (!r) return X509_E_PARSE; if (t.n) return X509_E_PARSE; }
        else if (tag != 0xA1 && tag != 0xA2) return X509_E_PARSE;
    }
    return X509_OK;
}

static unsigned lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int has_dot(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; ++i) if (p[i] == '.') return 1; return 0; }          /* *.com is not a valid wildcard */
static int label_eq(const uint8_t *a, size_t an, const char *b, size_t bn) { if (an != bn) return 0; for (size_t i = 0; i < an; ++i) if (lower(a[i]) != lower((unsigned char)b[i])) return 0; return 1; }
int caldera_x509_host_matches(const caldera_x509 *c, const char *host) {
    size_t hl = 0; while (host[hl]) ++hl;
    if (!hl) return 0;
    for (unsigned i = 0; i < c->n_san; ++i) {
        const uint8_t *p = c->san[i].p; size_t n = c->san[i].n;
        if (n >= 3 && p[0] == '*' && p[1] == '.') {
            size_t dot = 0; while (dot < hl && host[dot] != '.') ++dot;                      /* the wildcard stands for exactly the first label */
            if (dot == 0 || dot >= hl) continue;
            for (size_t k = 2; k < n; ++k) if (p[k] == '*') { dot = hl; break; }
            if (dot < hl && label_eq(p + 1, n - 1, host + dot, hl - dot) && has_dot(p + 2, n - 2)) return 1;
        } else if (label_eq(p, n, host, hl)) return 1;
    }
    return 0;
}

/* ECDSA signatures in X.509 and TLS are DER: SEQUENCE { INTEGER r, INTEGER s } */
static int ecdsa_der(const uint8_t *sig, size_t len, x509_span *r, x509_span *s) {
    der_t in = { sig, len }, seq, a, b;
    if (!expect(&in, 0x30, &seq, 0) || in.n || !expect(&seq, 0x02, &a, 0) || !expect(&seq, 0x02, &b, 0) || seq.n) return 0;
    if (!a.n || !b.n || (a.p[0] & 0x80) || (b.p[0] & 0x80)) return 0;
    *r = strip_zero(a); *s = strip_zero(b);
    return 1;
}
int caldera_x509_check_signature(const caldera_x509 *k, int alg, const uint8_t *msg, size_t msg_len, const uint8_t *sig, size_t sig_len) {
    uint8_t h[48]; size_t hl;
    int ec = alg == X509_SIG_ECDSA_SHA256 || alg == X509_SIG_ECDSA_SHA384, sha384 = alg == X509_SIG_ECDSA_SHA384 || alg == X509_SIG_RSA_SHA384;
    if (!ec && alg != X509_SIG_RSA_SHA256 && alg != X509_SIG_RSA_SHA384) return 0;
    if (sha384) { caldera_sha384(msg, msg_len, h); hl = 48; } else { caldera_sha256(msg, msg_len, h); hl = 32; }
    if (ec) {
        if (k->key_type != X509_KEY_EC) return 0;
        x509_span r, s; if (!ecdsa_der(sig, sig_len, &r, &s)) return 0;
        return caldera_ecdsa_verify(k->curve, k->ec_point.p, k->ec_point.n, h, hl, r.p, r.n, s.p, s.n);
    }
    if (k->key_type != X509_KEY_RSA) return 0;
    return caldera_rsa_pkcs1_verify(k->rsa_n.p, k->rsa_n.n, k->rsa_e.p, k->rsa_e.n, sha384 ? CALDERA_HASH_SHA384 : CALDERA_HASH_SHA256, h, sig, sig_len);
}

static int same_span(x509_span a, x509_span b) { if (a.n != b.n) return 0; for (size_t i = 0; i < a.n; ++i) if (a.p[i] != b.p[i]) return 0; return 1; }
static int cert_signed_by(const caldera_x509 *c, const caldera_x509 *issuer) {
    return caldera_x509_check_signature(issuer, c->sig_alg, c->tbs.p, c->tbs.n, c->signature.p, c->signature.n);
}
static int can_certify(const caldera_x509 *ca) { return ca->has_bc && ca->is_ca && (!ca->has_ku || ca->ku_cert_sign); }

int caldera_x509_verify_chain(const x509_span *certs, unsigned n, const caldera_trust_anchors *anchors, const char *host, int64_t now, caldera_x509_result *res) {
    if (res) { res->time_checked = now != 0; res->anchor_index = -1; }
    if (n == 0) return X509_E_EMPTY;
    if (n > X509_MAX_CHAIN) return X509_E_CHAIN_TOO_LONG;
    static caldera_x509 c[X509_MAX_CHAIN];
    for (unsigned i = 0; i < n; ++i) { int r = caldera_x509_parse(certs[i].p, certs[i].n, &c[i]); if (r != X509_OK) return r; }
    /* the server certificate: name, key usage, extended key usage */
    if (!host || !caldera_x509_host_matches(&c[0], host)) return X509_E_HOSTNAME;
    if (c[0].has_eku && !c[0].eku_server_auth) return X509_E_USAGE;
    if (c[0].has_ku && !c[0].ku_digital_signature && c[0].key_type == X509_KEY_EC) return X509_E_USAGE;
    for (unsigned i = 0; i < n; ++i) {
        if (now) { if (now < c[i].not_before) return X509_E_NOT_YET; if (now > c[i].not_after) return X509_E_EXPIRED; }
    }
    /* Walk up the presented chain. At each certificate first ask whether a trust anchor certifies it (or is it): servers often send extra certificates,
     * such as a cross-signed root, which must not stop a shorter path that ends in a trusted root from being accepted. Only then check the next link. */
    for (unsigned j = 0; j < n; ++j) {
        const caldera_x509 *top = &c[j];
        size_t pos = 0; int index = 0; static caldera_x509 a;
        while (anchors && pos + 4 <= anchors->len) {
            size_t al = ((size_t)anchors->data[pos] << 24) | ((size_t)anchors->data[pos + 1] << 16) | ((size_t)anchors->data[pos + 2] << 8) | anchors->data[pos + 3];
            pos += 4; if (al > anchors->len - pos) return X509_E_PARSE;
            const uint8_t *ad = anchors->data + pos; pos += al;
            if (caldera_x509_parse(ad, al, &a) != X509_OK) { ++index; continue; }
            x509_span ads = { ad, al };
            if (same_span(ads, top->der)) { if (res) res->anchor_index = index; return X509_OK; }                           /* the server sent a trusted certificate itself */
            if (same_span(top->issuer, a.subject) && can_certify(&a)) {
                int pl_ok = !(a.path_len >= 0 && (int)j > a.path_len);                                                      /* j intermediates sit between the leaf and this anchor */
                int time_ok = !now || (now >= a.not_before && now <= a.not_after);
                if (pl_ok && time_ok && cert_signed_by(top, &a)) { if (res) res->anchor_index = index; return X509_OK; }
            }
            ++index;
        }
        if (j + 1 == n) break;
        const caldera_x509 *ca = &c[j + 1];
        if (!same_span(c[j].issuer, ca->subject)) return X509_E_NO_ANCHOR;
        if (!can_certify(ca)) return X509_E_NOT_CA;
        if (ca->path_len >= 0 && (int)j > ca->path_len) return X509_E_PATHLEN;            /* j certificates sit below this CA before the leaf */
        if (!cert_signed_by(&c[j], ca)) return X509_E_SIGNATURE;
    }
    return X509_E_NO_ANCHOR;
}

const char *caldera_x509_error(int code) {
    switch (code) {
    case X509_OK: return "ok"; case X509_E_PARSE: return "malformed certificate"; case X509_E_ALG: return "unsupported algorithm";
    case X509_E_CRITICAL: return "unsupported critical extension"; case X509_E_NO_ANCHOR: return "not issued by a trusted authority";
    case X509_E_SIGNATURE: return "bad certificate signature"; case X509_E_EXPIRED: return "certificate has expired";
    case X509_E_NOT_YET: return "certificate is not yet valid"; case X509_E_HOSTNAME: return "certificate is for a different host name";
    case X509_E_NOT_CA: return "issuer is not a certificate authority"; case X509_E_PATHLEN: return "certificate path is longer than allowed";
    case X509_E_USAGE: return "certificate may not be used for this"; case X509_E_CHAIN_TOO_LONG: return "certificate chain too long";
    case X509_E_EMPTY: return "no certificate"; default: return "unknown error";
    }
}
