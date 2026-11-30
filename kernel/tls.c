#include "tls.h"
#include "crypto/x25519.h"
#include "crypto/hkdf.h"
#include "crypto/chacha20poly1305.h"
#include "crypto/sha512.h"

static void wipe(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }
static void copy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; for (size_t i = 0; i < n; ++i) a[i] = b[i]; }
static size_t slen(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
static int tls_fail(tls_t *t, int err) {
    if (!t->error) t->error = err;
    t->state = TLS_S_FAILED;
    wipe(t->eph_priv, 32); wipe(t->hs_secret, 32); wipe(t->master_secret, 32); wipe(t->c_hs, 32); wipe(t->s_hs, 32); wipe(t->c_ap, 32); wipe(t->s_ap, 32);
    wipe(t->k_send, 32); wipe(t->k_recv, 32); wipe(t->iv_send, 12); wipe(t->iv_recv, 12); wipe(t->app, sizeof t->app);
    t->app_ready = 0;
    return t->error;
}

/* HKDF-Expand-Label (RFC 8446 section 7.1) */
static void expand_label(const uint8_t secret[32], const char *label, const uint8_t *ctx, size_t ctxlen, uint8_t *out, size_t outlen) {
    uint8_t info[2 + 1 + 6 + 12 + 1 + 32]; size_t ll = slen(label), o = 0;
    info[o++] = (uint8_t)(outlen >> 8); info[o++] = (uint8_t)outlen; info[o++] = (uint8_t)(6 + ll);
    copy(info + o, "tls13 ", 6); o += 6; copy(info + o, label, ll); o += ll;
    info[o++] = (uint8_t)ctxlen; if (ctxlen) { copy(info + o, ctx, ctxlen); o += ctxlen; }
    caldera_hkdf_expand(secret, info, o, out, outlen);
}
static void empty_hash(uint8_t out[32]) { caldera_sha256("", 0, out); }
static void derive_secret(const uint8_t secret[32], const char *label, const uint8_t hash[32], uint8_t out[32]) { expand_label(secret, label, hash, 32, out, 32); }
static void traffic_keys(const uint8_t secret[32], uint8_t key[32], uint8_t iv[12]) { expand_label(secret, "key", 0, 0, key, 32); expand_label(secret, "iv", 0, 0, iv, 12); }
static void transcript_hash(const tls_t *t, uint8_t out[32]) { caldera_sha256_ctx c = t->transcript; caldera_sha256_final(&c, out); }
static void transcript_add(tls_t *t, const uint8_t *msg, size_t n) { caldera_sha256_update(&t->transcript, msg, n); }

static void nonce_of(const uint8_t iv[12], uint64_t seq, uint8_t nonce[12]) { copy(nonce, iv, 12); for (int i = 0; i < 8; ++i) nonce[11 - i] ^= (uint8_t)(seq >> (8 * i)); }

/* queue one record; encrypted records carry the real type inside */
static int queue_record(tls_t *t, uint8_t type, const uint8_t *body, size_t len) {
    if (len > 16384) return TLS_E_TOO_BIG;
    if (!t->enc_send) {
        t->out[0] = type; t->out[1] = 3; t->out[2] = 3; t->out[3] = (uint8_t)(len >> 8); t->out[4] = (uint8_t)len;
        copy(t->out + 5, body, len); t->out_len = 5 + len; t->out_pos = 0;
        return TLS_OK;
    }
    size_t pl = len + 1, flen = pl + 16;
    uint8_t nonce[12]; nonce_of(t->iv_send, t->seq_send++, nonce);
    t->out[0] = 23; t->out[1] = 3; t->out[2] = 3; t->out[3] = (uint8_t)(flen >> 8); t->out[4] = (uint8_t)flen;
    copy(t->out + 5, body, len); t->out[5 + len] = type;
    caldera_aead_seal(t->k_send, nonce, t->out, 5, t->out + 5, pl, t->out + 5, t->out + 5 + pl);
    t->out_len = 5 + flen; t->out_pos = 0;
    return TLS_OK;
}

void caldera_tls_init(tls_t *t, const uint8_t rand96[96], const char *host, const caldera_trust_anchors *anchors, int64_t now) {
    wipe(t, sizeof *t);
    copy(t->eph_priv, rand96, 32); copy(t->client_random, rand96 + 32, 32); copy(t->session_id, rand96 + 64, 32);
    caldera_x25519_base(t->eph_pub, t->eph_priv);
    size_t hl = slen(host); if (hl > sizeof t->host - 1) hl = sizeof t->host - 1;
    copy(t->host, host, hl); t->host[hl] = 0;
    t->anchors = anchors; t->now = now; t->time_checked = now != 0;
    caldera_sha256_init(&t->transcript);
}

static size_t put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; return 2; }
int caldera_tls_start(tls_t *t) {
    if (!t || t->state != TLS_S_NEW) return TLS_E_STATE;
    size_t hl = slen(t->host);
    if (hl == 0 || hl > 253) return TLS_E_ARG;
    static uint8_t m[600]; size_t o = 4;
    o += put16(m + o, 0x0303); copy(m + o, t->client_random, 32); o += 32;
    m[o++] = 32; copy(m + o, t->session_id, 32); o += 32;
    o += put16(m + o, 2); o += put16(m + o, 0x1303); m[o++] = 1; m[o++] = 0;
    size_t ext_len_at = o; o += 2; size_t ext_start = o;
    o += put16(m + o, 0); o += put16(m + o, (unsigned)(hl + 5)); o += put16(m + o, (unsigned)(hl + 3)); m[o++] = 0; o += put16(m + o, (unsigned)hl); copy(m + o, t->host, hl); o += hl;   /* server_name */
    o += put16(m + o, 10); o += put16(m + o, 4); o += put16(m + o, 2); o += put16(m + o, 0x001d);                                                                                   /* supported_groups: x25519 */
    static const uint16_t algs[] = { 0x0403, 0x0503, 0x0804, 0x0805, 0x0401, 0x0501 };
    for (int k = 0; k < 2; ++k) { o += put16(m + o, k ? 50 : 13); o += put16(m + o, 2 + 2 * 6); o += put16(m + o, 2 * 6); for (int i = 0; i < 6; ++i) o += put16(m + o, algs[i]); }              /* signature_algorithms (+_cert) */
    o += put16(m + o, 43); o += put16(m + o, 3); m[o++] = 2; o += put16(m + o, 0x0304);                                                                                              /* supported_versions: 1.3 */
    o += put16(m + o, 51); o += put16(m + o, 38); o += put16(m + o, 36); o += put16(m + o, 0x001d); o += put16(m + o, 32); copy(m + o, t->eph_pub, 32); o += 32;                       /* key_share */
    put16(m + ext_len_at, (unsigned)(o - ext_start));
    m[0] = 1; m[1] = (uint8_t)((o - 4) >> 16); m[2] = (uint8_t)((o - 4) >> 8); m[3] = (uint8_t)(o - 4);
    transcript_add(t, m, o);
    int r = queue_record(t, 22, m, o);
    if (r == TLS_OK) t->state = TLS_S_WAIT_SH;
    return r;
}

const uint8_t *caldera_tls_out(const tls_t *t, size_t *len) { if (!t || !len) return 0; *len = t->out_len - t->out_pos; return t->out + t->out_pos; }
void caldera_tls_out_consume(tls_t *t, size_t n) { size_t left = t->out_len - t->out_pos; t->out_pos += n > left ? left : n; if (t->out_pos == t->out_len) t->out_pos = t->out_len = 0; }

__attribute__((noinline)) static int on_server_hello(tls_t *t, const uint8_t *msg, size_t n) {              /* msg: whole handshake message */
    if (n < 4 + 2 + 32 + 1) return tls_fail(t, TLS_E_PROTOCOL);
    const uint8_t *b = msg + 4; size_t bl = n - 4, o = 0;
    if (b[0] != 3 || b[1] != 3) return tls_fail(t, TLS_E_PROTOCOL);
    static const uint8_t hrr[32] = { 0xCF,0x21,0xAD,0x74,0xE5,0x9A,0x61,0x11,0xBE,0x1D,0x8C,0x02,0x1E,0x65,0xB8,0x91,0xC2,0xA2,0x11,0x16,0x7A,0xBB,0x8C,0x5E,0x07,0x9E,0x09,0xE2,0xC8,0xA8,0x33,0x9C };
    { int same = 1; for (int i = 0; i < 32; ++i) if (b[2 + i] != hrr[i]) same = 0; if (same) return tls_fail(t, TLS_E_UNSUPPORTED); }   /* HelloRetryRequest */
    o = 34; size_t sl = b[o++]; if (sl != 32 || o + sl + 2 + 1 + 2 > bl) return tls_fail(t, TLS_E_PROTOCOL);
    for (size_t i = 0; i < 32; ++i) if (b[o + i] != t->session_id[i]) return tls_fail(t, TLS_E_PROTOCOL);
    o += sl;
    if (b[o] != 0x13 || b[o + 1] != 0x03) return tls_fail(t, TLS_E_UNSUPPORTED);
    o += 2; if (b[o++] != 0) return tls_fail(t, TLS_E_PROTOCOL);
    size_t el = ((size_t)b[o] << 8) | b[o + 1]; o += 2; if (o + el != bl) return tls_fail(t, TLS_E_PROTOCOL);
    int have_ver = 0; const uint8_t *share = 0;
    while (o < bl) {
        if (o + 4 > bl) return tls_fail(t, TLS_E_PROTOCOL);
        unsigned type = ((unsigned)b[o] << 8) | b[o + 1]; size_t l = ((size_t)b[o + 2] << 8) | b[o + 3]; o += 4; if (o + l > bl) return tls_fail(t, TLS_E_PROTOCOL);
        if (type == 43) { if (l != 2 || b[o] != 3 || b[o + 1] != 4) return tls_fail(t, TLS_E_UNSUPPORTED); have_ver = 1; }
        else if (type == 51) { if (l != 36 || b[o] != 0x00 || b[o + 1] != 0x1d || b[o + 2] != 0 || b[o + 3] != 32) return tls_fail(t, TLS_E_UNSUPPORTED); share = b + o + 4; }
        else return tls_fail(t, TLS_E_PROTOCOL);
        o += l;
    }
    if (!have_ver || !share) return tls_fail(t, TLS_E_PROTOCOL);
    uint8_t ecdhe[32];
    if (!caldera_x25519(ecdhe, t->eph_priv, share)) { wipe(ecdhe, 32); return tls_fail(t, TLS_E_CRYPTO); }
    wipe(t->eph_priv, 32);
    transcript_add(t, msg, n);
    uint8_t zeros[32] = {0}, early[32], derived[32], eh[32], th[32];
    caldera_hkdf_extract(0, 0, zeros, 32, early);
    empty_hash(eh); derive_secret(early, "derived", eh, derived);
    caldera_hkdf_extract(derived, 32, ecdhe, 32, t->hs_secret); wipe(ecdhe, 32);
    transcript_hash(t, th);
    derive_secret(t->hs_secret, "c hs traffic", th, t->c_hs); derive_secret(t->hs_secret, "s hs traffic", th, t->s_hs);
    traffic_keys(t->s_hs, t->k_recv, t->iv_recv); t->seq_recv = 0; t->enc_recv = 1;
    traffic_keys(t->c_hs, t->k_send, t->iv_send);                                  /* used for our Finished; sending stays unencrypted until then in no case: nothing is sent before it */
    t->seq_send = 0;
    derive_secret(t->hs_secret, "derived", eh, derived); caldera_hkdf_extract(derived, 32, zeros, 32, t->master_secret);
    t->state = TLS_S_WAIT_EE;
    return TLS_OK;
}

__attribute__((noinline)) static int on_certificate(tls_t *t, const uint8_t *msg, size_t n) {
    if (n < 4 + 1 + 3) return tls_fail(t, TLS_E_PROTOCOL);
    const uint8_t *b = msg + 4; size_t bl = n - 4, o = 0;
    if (b[o++] != 0) return tls_fail(t, TLS_E_PROTOCOL);                           /* certificate_request_context must be empty */
    size_t ll = ((size_t)b[o] << 16) | ((size_t)b[o + 1] << 8) | b[o + 2]; o += 3; if (o + ll != bl) return tls_fail(t, TLS_E_PROTOCOL);
    static x509_span chain[X509_MAX_CHAIN]; unsigned nc = 0;
    while (o < bl) {
        if (o + 3 > bl) return tls_fail(t, TLS_E_PROTOCOL);
        size_t cl = ((size_t)b[o] << 16) | ((size_t)b[o + 1] << 8) | b[o + 2]; o += 3; if (cl == 0 || o + cl + 2 > bl) return tls_fail(t, TLS_E_PROTOCOL);
        if (nc >= X509_MAX_CHAIN) { t->cert_error = X509_E_CHAIN_TOO_LONG; return tls_fail(t, TLS_E_CERT); }
        chain[nc].p = b + o; chain[nc].n = cl; ++nc; o += cl;
        size_t xl = ((size_t)b[o] << 8) | b[o + 1]; o += 2; if (o + xl > bl) return tls_fail(t, TLS_E_PROTOCOL); o += xl;
    }
    caldera_x509_result res;
    int r = caldera_x509_verify_chain(chain, nc, t->anchors, t->host, t->now, &res);
    if (r != X509_OK) { t->cert_error = r; return tls_fail(t, TLS_E_CERT); }
    static caldera_x509 leaf; caldera_x509_parse(chain[0].p, chain[0].n, &leaf);
    t->leaf_type = leaf.key_type; t->leaf_curve = leaf.curve;
    if (leaf.key_type == X509_KEY_EC) { if (leaf.ec_point.n > sizeof t->leaf_pt) return tls_fail(t, TLS_E_UNSUPPORTED); copy(t->leaf_pt, leaf.ec_point.p, leaf.ec_point.n); t->leaf_pt_len = leaf.ec_point.n; }
    else if (leaf.key_type == X509_KEY_RSA) { if (leaf.rsa_n.n > sizeof t->leaf_n || leaf.rsa_e.n > sizeof t->leaf_e) return tls_fail(t, TLS_E_UNSUPPORTED); copy(t->leaf_n, leaf.rsa_n.p, leaf.rsa_n.n); t->leaf_n_len = leaf.rsa_n.n; copy(t->leaf_e, leaf.rsa_e.p, leaf.rsa_e.n); t->leaf_e_len = leaf.rsa_e.n; }
    else return tls_fail(t, TLS_E_UNSUPPORTED);
    t->state = TLS_S_WAIT_CV;
    return TLS_OK;
}

__attribute__((noinline)) static int on_cert_verify(tls_t *t, const uint8_t *msg, size_t n) {
    if (n < 4 + 4) return tls_fail(t, TLS_E_PROTOCOL);
    const uint8_t *b = msg + 4; size_t bl = n - 4;
    unsigned scheme = ((unsigned)b[0] << 8) | b[1]; size_t sl = ((size_t)b[2] << 8) | b[3]; if (4 + sl != bl) return tls_fail(t, TLS_E_PROTOCOL);
    const uint8_t *sig = b + 4;
    static uint8_t content[64 + 34 + 32]; size_t o = 0;
    for (int i = 0; i < 64; ++i) content[o++] = 0x20;
    copy(content + o, "TLS 1.3, server CertificateVerify", 33); o += 33; content[o++] = 0;
    transcript_hash(t, content + o); o += 32;                                       /* hash through the Certificate message */
    int ok = 0;
    caldera_x509 k; wipe(&k, sizeof k); k.key_type = t->leaf_type; k.curve = t->leaf_curve;
    k.ec_point.p = t->leaf_pt; k.ec_point.n = t->leaf_pt_len; k.rsa_n.p = t->leaf_n; k.rsa_n.n = t->leaf_n_len; k.rsa_e.p = t->leaf_e; k.rsa_e.n = t->leaf_e_len;
    if (scheme == 0x0403 && t->leaf_type == X509_KEY_EC && t->leaf_curve == CALDERA_P256) ok = caldera_x509_check_signature(&k, X509_SIG_ECDSA_SHA256, content, o, sig, sl);
    else if (scheme == 0x0503 && t->leaf_type == X509_KEY_EC && t->leaf_curve == CALDERA_P384) ok = caldera_x509_check_signature(&k, X509_SIG_ECDSA_SHA384, content, o, sig, sl);
    else if ((scheme == 0x0804 || scheme == 0x0805) && t->leaf_type == X509_KEY_RSA) {
        uint8_t h[48]; int s384 = scheme == 0x0805; if (s384) caldera_sha384(content, o, h); else caldera_sha256(content, o, h);
        ok = caldera_rsa_pss_verify(t->leaf_n, t->leaf_n_len, t->leaf_e, t->leaf_e_len, s384 ? CALDERA_HASH_SHA384 : CALDERA_HASH_SHA256, h, sig, sl);
    } else return tls_fail(t, TLS_E_UNSUPPORTED);
    if (!ok) return tls_fail(t, TLS_E_CRYPTO);
    t->state = TLS_S_WAIT_FIN;
    return TLS_OK;
}

__attribute__((noinline)) static int on_finished(tls_t *t, const uint8_t *msg, size_t n) {
    if (n != 4 + 32) return tls_fail(t, TLS_E_PROTOCOL);
    uint8_t fk[32], th[32], mac[32];
    expand_label(t->s_hs, "finished", 0, 0, fk, 32); transcript_hash(t, th);
    caldera_hmac_sha256(fk, 32, th, 32, mac); wipe(fk, 32);
    if (!caldera_digest_equal(mac, msg + 4, 32)) return tls_fail(t, TLS_E_CRYPTO);
    transcript_add(t, msg, n);
    transcript_hash(t, th);                                                          /* through the server's Finished */
    derive_secret(t->master_secret, "c ap traffic", th, t->c_ap); derive_secret(t->master_secret, "s ap traffic", th, t->s_ap);
    /* our Finished, under the handshake keys */
    uint8_t cf[4 + 32]; expand_label(t->c_hs, "finished", 0, 0, fk, 32); caldera_hmac_sha256(fk, 32, th, 32, cf + 4); wipe(fk, 32);
    cf[0] = 20; cf[1] = 0; cf[2] = 0; cf[3] = 32;
    t->enc_send = 1;
    int r = queue_record(t, 22, cf, sizeof cf);
    if (r != TLS_OK) return tls_fail(t, r);
    traffic_keys(t->c_ap, t->k_send, t->iv_send); t->seq_send = 0;
    traffic_keys(t->s_ap, t->k_recv, t->iv_recv); t->seq_recv = 0;
    wipe(t->hs_secret, 32); wipe(t->master_secret, 32); wipe(t->c_hs, 32); wipe(t->s_hs, 32);
    t->state = TLS_S_CONNECTED;
    return TLS_OK;
}

__attribute__((noinline)) static int on_post_handshake(tls_t *t, uint8_t type, const uint8_t *msg, size_t n) {
    if (type == 4) return TLS_OK;                                                    /* NewSessionTicket: no resumption, ignored */
    if (type == 24 && n == 5 && msg[4] <= 1) {                                       /* KeyUpdate */
        uint8_t ns[32]; expand_label(t->s_ap, "traffic upd", 0, 0, ns, 32); copy(t->s_ap, ns, 32); wipe(ns, 32);
        traffic_keys(t->s_ap, t->k_recv, t->iv_recv); t->seq_recv = 0;
        if (msg[4] == 1) {
            const uint8_t ku[5] = { 24, 0, 0, 1, 0 };
            int r = queue_record(t, 22, ku, 5); if (r != TLS_OK) return tls_fail(t, r);
            expand_label(t->c_ap, "traffic upd", 0, 0, ns, 32); copy(t->c_ap, ns, 32); wipe(ns, 32);
            traffic_keys(t->c_ap, t->k_send, t->iv_send); t->seq_send = 0;
        }
        return TLS_OK;
    }
    return tls_fail(t, TLS_E_PROTOCOL);
}

/* Process complete handshake messages in the reassembly buffer. */
static int handshake_data(tls_t *t) {
    for (;;) {
        if (t->hs_have < 4) return TLS_OK;
        size_t bl = ((size_t)t->hs[1] << 16) | ((size_t)t->hs[2] << 8) | t->hs[3];
        if (bl + 4 > TLS_HS_MAX) return tls_fail(t, TLS_E_TOO_BIG);
        if (t->hs_have < bl + 4) return TLS_OK;
        uint8_t type = t->hs[0]; size_t n = bl + 4; int r = TLS_OK; int add = 1;
        switch (t->state) {
        case TLS_S_WAIT_SH: if (type != 2) return tls_fail(t, TLS_E_PROTOCOL); r = on_server_hello(t, t->hs, n); add = 0; break;     /* adds itself */
        case TLS_S_WAIT_EE: if (type != 8) return tls_fail(t, type == 13 ? TLS_E_UNSUPPORTED : TLS_E_PROTOCOL); t->state = TLS_S_WAIT_CERT; break;
        case TLS_S_WAIT_CERT: if (type != 11) return tls_fail(t, type == 13 ? TLS_E_UNSUPPORTED : TLS_E_PROTOCOL); r = on_certificate(t, t->hs, n); break;
        case TLS_S_WAIT_CV: if (type != 15) return tls_fail(t, TLS_E_PROTOCOL); r = on_cert_verify(t, t->hs, n); break;
        case TLS_S_WAIT_FIN: if (type != 20) return tls_fail(t, TLS_E_PROTOCOL); r = on_finished(t, t->hs, n); add = 0; break;          /* adds itself */
        case TLS_S_CONNECTED: r = on_post_handshake(t, type, t->hs, n); add = 0; break;
        default: return tls_fail(t, TLS_E_STATE);
        }
        if (r != TLS_OK) return r;
        if (add) transcript_add(t, t->hs, n);
        for (size_t i = 0; i + n < t->hs_have; ++i) t->hs[i] = t->hs[i + n];
        t->hs_have -= n;
        if (t->out_len) return TLS_OK;                                               /* something must be sent before the rest is handled */
    }
}

static int on_record(tls_t *t) {
    uint8_t type = t->in[0]; size_t len = ((size_t)t->in[3] << 8) | t->in[4]; uint8_t *body = t->in + 5;
    if (type == 20) { if (len == 1 && body[0] == 1 && t->state != TLS_S_CONNECTED) return TLS_OK; return tls_fail(t, TLS_E_PROTOCOL); }   /* middlebox-compatibility ChangeCipherSpec */
    uint8_t itype; size_t ilen;
    if (type == 23) {
        if (!t->enc_recv || len < 17) return tls_fail(t, TLS_E_PROTOCOL);
        uint8_t nonce[12]; nonce_of(t->iv_recv, t->seq_recv, nonce);
        if (!caldera_aead_open(t->k_recv, nonce, t->in, 5, body, len - 16, body + len - 16, body)) return tls_fail(t, TLS_E_CRYPTO);
        ++t->seq_recv;
        ilen = len - 16; while (ilen && body[ilen - 1] == 0) --ilen;
        if (!ilen) return tls_fail(t, TLS_E_PROTOCOL);
        itype = body[ilen - 1]; --ilen;
    } else if (type == 22 || type == 21) {
        if (type == 22 && t->state != TLS_S_WAIT_SH) return tls_fail(t, TLS_E_PROTOCOL);       /* plaintext handshake data is only the ServerHello */
        if (type == 21 && t->enc_recv) return tls_fail(t, TLS_E_PROTOCOL);
        itype = type; ilen = len;
    } else return tls_fail(t, TLS_E_PROTOCOL);
    switch (itype) {
    case 22:
        if (ilen == 0) return tls_fail(t, TLS_E_PROTOCOL);
        if (t->hs_have + ilen > TLS_HS_MAX) return tls_fail(t, TLS_E_TOO_BIG);
        copy(t->hs + t->hs_have, body, ilen); t->hs_have += ilen;
        return handshake_data(t);
    case 23:
        if (t->state != TLS_S_CONNECTED) return tls_fail(t, TLS_E_PROTOCOL);
        if (ilen == 0) return TLS_OK;
        copy(t->app, body, ilen); t->app_len = ilen; t->app_pos = 0; t->app_ready = 1;
        return TLS_OK;
    case 21:
        if (ilen != 2) return tls_fail(t, TLS_E_PROTOCOL);
        t->alert = body[1];
        if (body[1] == 0) { t->state = TLS_S_CLOSED; return TLS_E_CLOSED; }
        return tls_fail(t, TLS_E_ALERT);
    default: return tls_fail(t, TLS_E_PROTOCOL);
    }
}

int caldera_tls_input(tls_t *t, const uint8_t *data, size_t len, size_t *consumed) {
    if (!t || !consumed || (!data && len)) return TLS_E_ARG;
    *consumed = 0;
    if (t->state == TLS_S_FAILED) return t->error;
    if (t->state == TLS_S_CLOSED) return TLS_E_CLOSED;
    if (t->state == TLS_S_NEW) return TLS_E_STATE;
    if (t->out_pos < t->out_len || t->app_ready) return TLS_E_BUSY;
    while (*consumed < len) {
        size_t need = t->in_have < 5 ? 5 - t->in_have : 5 + (((size_t)t->in[3] << 8) | t->in[4]) - t->in_have;
        size_t take = len - *consumed < need ? len - *consumed : need;
        copy(t->in + t->in_have, data + *consumed, take); t->in_have += take; *consumed += take;
        if (t->in_have < 5) continue;
        size_t rl = ((size_t)t->in[3] << 8) | t->in[4];
        if (rl > 16384 + 256) return tls_fail(t, TLS_E_PROTOCOL);
        if (t->in_have < 5 + rl) continue;
        t->in_have = 0;
        int r = on_record(t);
        if (r != TLS_OK) return r;
        if (t->out_len || t->app_ready) break;
    }
    return TLS_OK;
}

int caldera_tls_is_connected(const tls_t *t) { return t && t->state == TLS_S_CONNECTED; }
size_t caldera_tls_read(tls_t *t, void *buf, size_t cap) {
    if (!t || !buf || !t->app_ready) return 0;
    size_t n = t->app_len - t->app_pos; if (n > cap) n = cap;
    copy(buf, t->app + t->app_pos, n); t->app_pos += n;
    if (t->app_pos == t->app_len) { wipe(t->app, t->app_len); t->app_ready = 0; t->app_len = t->app_pos = 0; }
    return n;
}
int caldera_tls_write(tls_t *t, const void *data, size_t len) {
    if (!t || (!data && len) || len == 0 || len > TLS_APP_MAX) return TLS_E_ARG;
    if (t->state != TLS_S_CONNECTED) return TLS_E_STATE;
    if (t->out_len) return TLS_E_BUSY;
    return queue_record(t, 23, data, len);
}
int caldera_tls_close(tls_t *t) {
    if (!t || t->state != TLS_S_CONNECTED) return TLS_E_STATE;
    if (t->out_len) return TLS_E_BUSY;
    const uint8_t a[2] = { 1, 0 };
    int r = queue_record(t, 21, a, 2); t->state = TLS_S_CLOSED;
    return r;
}
int caldera_tls_time_checked(const tls_t *t) { return t->time_checked; }
int caldera_tls_cert_error(const tls_t *t) { return t->cert_error; }
int caldera_tls_alert(const tls_t *t) { return t->alert; }
const char *caldera_tls_error(int c) {
    switch (c) { case TLS_OK: return "ok"; case TLS_E_PROTOCOL: return "protocol error"; case TLS_E_CRYPTO: return "cryptographic check failed"; case TLS_E_CERT: return "certificate rejected";
    case TLS_E_UNSUPPORTED: return "unsupported by this client"; case TLS_E_ALERT: return "the server sent an alert"; case TLS_E_CLOSED: return "closed"; case TLS_E_TOO_BIG: return "message too large"; default: return "error"; }
}
