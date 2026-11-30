#include "tether.h"
#include "crypto/x25519.h"
#include "crypto/ed25519.h"
#include "crypto/hkdf.h"
#include "crypto/sha256.h"
#include "crypto/chacha20poly1305.h"

enum { T_AUTH = 3, T_AUTH_OK = 4, T_AUTH_FAIL = 5, T_DATA = 0x10, T_CLOSE = 0x11 };
static const char HOST_CTX[15] = "Tether v1 host";    /* 14 characters plus the NUL */
static const char USER_CTX[15] = "Tether v1 user";
static const char KDF_INFO[14] = { 't','e','t','h','e','r',' ','v','1',' ','k','e','y','s' };

static void wipe(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }
static void copy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; for (size_t i = 0; i < n; ++i) a[i] = b[i]; }
static int same(const uint8_t *a, const uint8_t *b, size_t n) { return caldera_digest_equal(a, b, n); }

static void wipe_secrets(tether_t *t) {
    wipe(t->eph_priv, sizeof t->eph_priv); wipe(t->id_seed, sizeof t->id_seed);
    wipe(t->k_send, sizeof t->k_send); wipe(t->k_recv, sizeof t->k_recv);
    wipe(t->in, sizeof t->in); wipe(t->app, sizeof t->app);
    t->in_have = 0; t->app_len = 0; t->app_ready = 0;
}

static int fail(tether_t *t, int err) {
    if (!t->error) t->error = err;
    t->state = TETHER_S_FAILED;
    wipe_secrets(t);                                      /* `out` stays: the server's AUTH_FAIL may still need to go out */
    return t->error;
}

static void nonce_for(uint8_t nonce[12], uint64_t counter) {
    for (int i = 0; i < 4; ++i) nonce[i] = 0;
    for (int i = 0; i < 8; ++i) nonce[4 + i] = (uint8_t)(counter >> (56 - 8 * i));
}

static void queue_plain(tether_t *t, const uint8_t *body, size_t len) {
    t->out[0] = (uint8_t)(len >> 8); t->out[1] = (uint8_t)len;
    copy(t->out + 2, body, len);
    t->out_len = 2 + len; t->out_pos = 0;
}

/* Seal type|payload as one record into the output buffer. */
static int queue_record(tether_t *t, uint8_t type, const uint8_t *payload, size_t plen) {
    if (t->n_send >= TETHER_COUNTER_LIMIT) return TETHER_E_EXHAUSTED;
    uint8_t plain[TETHER_MAX_PLAIN], nonce[12];
    size_t pl = 1 + plen, flen = pl + 16;
    plain[0] = type; copy(plain + 1, payload, plen);
    t->out[0] = (uint8_t)(flen >> 8); t->out[1] = (uint8_t)flen;
    nonce_for(nonce, t->n_send++);
    caldera_aead_seal(t->k_send, nonce, t->out, 2, plain, pl, t->out + 2, t->out + 2 + pl);
    t->out_len = 2 + flen; t->out_pos = 0;
    wipe(plain, sizeof plain);
    return TETHER_OK;
}

static int open_record(tether_t *t, const uint8_t *hdr, const uint8_t *body, size_t blen, uint8_t *plain) {
    if (t->n_recv >= TETHER_COUNTER_LIMIT) return TETHER_E_EXHAUSTED;
    uint8_t nonce[12];
    nonce_for(nonce, t->n_recv);
    if (!caldera_aead_open(t->k_recv, nonce, hdr, 2, body, blen - 16, body + blen - 16, plain)) return TETHER_E_CRYPTO;
    ++t->n_recv;
    return TETHER_OK;
}

static void zero_state(tether_t *t, int server, const uint8_t eph_seed[32], const uint8_t id_seed[32]) {
    wipe(t, sizeof *t);
    t->server = server;
    copy(t->eph_priv, eph_seed, 32);
    caldera_x25519_base(t->eph_pub, t->eph_priv);
    copy(t->id_seed, id_seed, 32);
    caldera_ed25519_pubkey(t->id_pub, t->id_seed);
}

void tether_client_init(tether_t *t, const uint8_t eph_seed[32], const uint8_t user_seed[32], const uint8_t *pinned_host) {
    zero_state(t, 0, eph_seed, user_seed);
    t->pinned_host = pinned_host;
}

void tether_server_init(tether_t *t, const uint8_t eph_seed[32], const uint8_t host_seed[32], const uint8_t *authorized, size_t n_authorized) {
    zero_state(t, 1, eph_seed, host_seed);
    t->authorized = authorized; t->n_authorized = authorized ? n_authorized : 0;
}

static void hello_header(uint8_t *b, uint8_t type) { b[0] = 'T'; b[1] = 'E'; b[2] = 'T'; b[3] = 'H'; b[4] = TETHER_VERSION; b[5] = type; }
static int hello_ok(const uint8_t *b, uint8_t type) { return b[0] == 'T' && b[1] == 'E' && b[2] == 'T' && b[3] == 'H' && b[4] == TETHER_VERSION && b[5] == type; }

int tether_start(tether_t *t) {
    if (!t || t->state != TETHER_S_NEW) return TETHER_E_STATE;
    if (t->server) { t->state = TETHER_S_S_WAIT_CLIENT_HELLO; return TETHER_OK; }
    uint8_t body[TETHER_CLIENT_HELLO_LEN];
    hello_header(body, 1); copy(body + 6, t->eph_pub, 32);
    copy(t->hello, body, sizeof body); t->hello_len = sizeof body;
    queue_plain(t, body, sizeof body);
    t->state = TETHER_S_C_WAIT_SERVER_HELLO;
    return TETHER_OK;
}

const uint8_t *tether_out(const tether_t *t, size_t *len) {
    if (!t || !len) return 0;
    *len = t->out_len - t->out_pos;
    return t->out + t->out_pos;
}
void tether_out_consume(tether_t *t, size_t n) {
    if (!t) return;
    size_t left = t->out_len - t->out_pos;
    t->out_pos += n > left ? left : n;
    if (t->out_pos == t->out_len) t->out_pos = t->out_len = 0;
}

/* Keys from the transcript and the shared secret. `h` is the transcript hash. */
static int derive(tether_t *t, const uint8_t h[32], const uint8_t peer_eph[32]) {
    uint8_t shared[32], okm[96];
    if (!caldera_x25519(shared, t->eph_priv, peer_eph)) { wipe(shared, 32); return TETHER_E_CRYPTO; }     /* low-order point: refuse */
    wipe(t->eph_priv, 32);                                                                                  /* forward secrecy: the ephemeral is gone */
    int ok = caldera_hkdf(h, 32, shared, 32, KDF_INFO, sizeof KDF_INFO, okm, sizeof okm);
    wipe(shared, 32);
    if (!ok) return TETHER_E_CRYPTO;
    copy(t->k_send, okm + (t->server ? 32 : 0), 32);
    copy(t->k_recv, okm + (t->server ? 0 : 32), 32);
    copy(t->session_id, okm + 64, 32);
    wipe(okm, sizeof okm);
    t->keys_ready = 1;
    return TETHER_OK;
}

static void signed_message(uint8_t msg[47], const char ctx[15], const uint8_t tail[32]) { copy(msg, ctx, 15); copy(msg + 15, tail, 32); }

static int send_auth(tether_t *t) {
    uint8_t payload[96], msg[47];
    copy(payload, t->id_pub, 32);
    signed_message(msg, USER_CTX, t->session_id);
    caldera_ed25519_sign(payload + 32, msg, sizeof msg, t->id_seed, t->id_pub);
    int r = queue_record(t, T_AUTH, payload, sizeof payload);
    if (r == TETHER_OK) t->state = TETHER_S_C_WAIT_AUTH_RESULT;
    return r;
}

static int on_client_hello(tether_t *t, const uint8_t *b) {
    if (!hello_ok(b, 1)) return fail(t, TETHER_E_FRAME);
    copy(t->hello, b, TETHER_CLIENT_HELLO_LEN);
    uint8_t sh[TETHER_SERVER_HELLO_LEN];
    hello_header(sh, 2); copy(sh + 6, t->eph_pub, 32); copy(sh + 38, t->id_pub, 32);
    copy(t->hello + TETHER_CLIENT_HELLO_LEN, sh, 70); t->hello_len = sizeof t->hello;
    uint8_t h[32], msg[47];
    caldera_sha256(t->hello, t->hello_len, h);
    signed_message(msg, HOST_CTX, h);
    caldera_ed25519_sign(sh + 70, msg, sizeof msg, t->id_seed, t->id_pub);
    int r = derive(t, h, b + 6);
    if (r != TETHER_OK) return fail(t, r);
    queue_plain(t, sh, sizeof sh);
    t->state = TETHER_S_S_WAIT_AUTH;
    return TETHER_OK;
}

static int on_server_hello(tether_t *t, const uint8_t *b) {
    if (!hello_ok(b, 2)) return fail(t, TETHER_E_FRAME);
    copy(t->hello + TETHER_CLIENT_HELLO_LEN, b, 70); t->hello_len = sizeof t->hello;
    uint8_t h[32], msg[47];
    caldera_sha256(t->hello, t->hello_len, h);
    signed_message(msg, HOST_CTX, h);
    if (!caldera_ed25519_verify(b + 70, msg, sizeof msg, b + 38)) return fail(t, TETHER_E_HOSTSIG);
    copy(t->peer_host_pub, b + 38, 32);
    if (t->pinned_host && !same(t->pinned_host, t->peer_host_pub, 32)) return fail(t, TETHER_E_HOSTKEY);
    int r = derive(t, h, b + 6);
    if (r != TETHER_OK) return fail(t, r);
    if (t->pinned_host) { r = send_auth(t); return r == TETHER_OK ? TETHER_OK : fail(t, r); }
    t->state = TETHER_S_C_WAIT_HOST_DECISION;
    return TETHER_OK;
}

int tether_host_decision(tether_t *t, int accept) {
    if (!t || t->server || t->state != TETHER_S_C_WAIT_HOST_DECISION) return TETHER_E_STATE;
    if (!accept) return fail(t, TETHER_E_HOSTKEY);
    int r = send_auth(t);
    return r == TETHER_OK ? TETHER_OK : fail(t, r);
}

static int user_authorized(const tether_t *t, const uint8_t *pub) {
    int found = 0;
    for (size_t i = 0; i < t->n_authorized; ++i) found |= same(t->authorized + 32 * i, pub, 32);
    return found;
}

static int on_record(tether_t *t, const uint8_t *frame, size_t flen) {
    uint8_t plain[TETHER_MAX_PLAIN];
    int r = open_record(t, frame, frame + 2, flen, plain);
    if (r != TETHER_OK) return fail(t, r);
    size_t pl = flen - 16;
    uint8_t type = plain[0];
    switch (t->state) {
    case TETHER_S_S_WAIT_AUTH: {
        if (type != T_AUTH || pl != 97) { wipe(plain, sizeof plain); return fail(t, TETHER_E_FRAME); }
        uint8_t msg[47];
        signed_message(msg, USER_CTX, t->session_id);
        int ok = user_authorized(t, plain + 1) && caldera_ed25519_verify(plain + 33, msg, sizeof msg, plain + 1);
        if (!ok) {
            queue_record(t, T_AUTH_FAIL, 0, 0);                 /* the same answer whatever was wrong */
            wipe(plain, sizeof plain);
            return fail(t, TETHER_E_AUTH);
        }
        copy(t->peer_user_pub, plain + 1, 32); t->user_known = 1;
        r = queue_record(t, T_AUTH_OK, 0, 0);
        if (r != TETHER_OK) { wipe(plain, sizeof plain); return fail(t, r); }
        t->state = TETHER_S_ESTABLISHED;
        break;
    }
    case TETHER_S_C_WAIT_AUTH_RESULT:
        if (pl != 1 || (type != T_AUTH_OK && type != T_AUTH_FAIL)) { wipe(plain, sizeof plain); return fail(t, TETHER_E_FRAME); }
        if (type == T_AUTH_FAIL) { wipe(plain, sizeof plain); return fail(t, TETHER_E_AUTH); }
        t->state = TETHER_S_ESTABLISHED;
        break;
    case TETHER_S_ESTABLISHED:
        if (type == T_DATA) {
            t->app_len = pl - 1; copy(t->app, plain + 1, t->app_len); t->app_ready = 1;
        } else if (type == T_CLOSE && pl == 1) {
            t->state = TETHER_S_CLOSED; wipe_secrets(t);
            wipe(plain, sizeof plain);
            return TETHER_E_CLOSED;
        } else { wipe(plain, sizeof plain); return fail(t, TETHER_E_FRAME); }
        break;
    default:
        wipe(plain, sizeof plain);
        return fail(t, TETHER_E_STATE);
    }
    wipe(plain, sizeof plain);
    return TETHER_OK;
}

static int frame_len_ok(const tether_t *t, size_t flen) {
    switch (t->state) {
    case TETHER_S_C_WAIT_SERVER_HELLO: return flen == TETHER_SERVER_HELLO_LEN;
    case TETHER_S_S_WAIT_CLIENT_HELLO: return flen == TETHER_CLIENT_HELLO_LEN;
    default: return flen >= 17 && flen <= TETHER_MAX_PLAIN + 16;
    }
}

int tether_input(tether_t *t, const uint8_t *data, size_t len, size_t *consumed) {
    if (!t || !consumed || (!data && len)) return TETHER_E_ARG;
    *consumed = 0;
    if (t->state == TETHER_S_FAILED) return t->error;
    if (t->state == TETHER_S_CLOSED) return TETHER_E_CLOSED;
    if (t->state == TETHER_S_NEW) return TETHER_E_STATE;
    if (t->out_pos < t->out_len || t->app_ready || t->state == TETHER_S_C_WAIT_HOST_DECISION) return TETHER_E_BUSY;
    while (*consumed < len) {
        size_t need;
        if (t->in_have < 2) need = 2 - t->in_have;
        else need = 2 + (((size_t)t->in[0] << 8) | t->in[1]) - t->in_have;
        size_t take = len - *consumed < need ? len - *consumed : need;
        copy(t->in + t->in_have, data + *consumed, take);
        t->in_have += take; *consumed += take;
        if (t->in_have < 2) continue;
        size_t flen = ((size_t)t->in[0] << 8) | t->in[1];
        if (!frame_len_ok(t, flen)) return fail(t, TETHER_E_FRAME);       /* refuse before buffering anything oversized */
        if (t->in_have < 2 + flen) continue;
        int r;
        t->in_have = 0;
        if (t->state == TETHER_S_S_WAIT_CLIENT_HELLO) r = on_client_hello(t, t->in + 2);
        else if (t->state == TETHER_S_C_WAIT_SERVER_HELLO) r = on_server_hello(t, t->in + 2);
        else r = on_record(t, t->in, flen);
        if (r != TETHER_OK) return r;
        if (t->out_len || t->app_ready || t->state == TETHER_S_C_WAIT_HOST_DECISION) break;   /* the caller must act before more input */
    }
    return TETHER_OK;
}

int tether_read(tether_t *t, uint8_t *buf, size_t cap, size_t *len) {
    if (!t || !buf || !len) return TETHER_E_ARG;
    if (!t->app_ready) { *len = 0; return 0; }
    if (cap < t->app_len) return TETHER_E_ARG;
    copy(buf, t->app, t->app_len); *len = t->app_len;
    wipe(t->app, sizeof t->app); t->app_len = 0; t->app_ready = 0;
    return 1;
}

int tether_write(tether_t *t, const void *data, size_t len) {
    if (!t || (!data && len) || len == 0 || len > TETHER_MAX_DATA) return TETHER_E_ARG;
    if (t->state != TETHER_S_ESTABLISHED) return TETHER_E_STATE;
    if (t->out_len) return TETHER_E_BUSY;
    int r = queue_record(t, T_DATA, data, len);
    return r == TETHER_OK ? TETHER_OK : fail(t, r);
}

int tether_close(tether_t *t) {
    if (!t) return TETHER_E_ARG;
    if (t->state != TETHER_S_ESTABLISHED) return TETHER_E_STATE;
    if (t->out_len) return TETHER_E_BUSY;
    int r = queue_record(t, T_CLOSE, 0, 0);
    if (r != TETHER_OK) return fail(t, r);
    t->state = TETHER_S_CLOSED;
    wipe_secrets(t);
    return TETHER_OK;
}

int tether_is_established(const tether_t *t) { return t && t->state == TETHER_S_ESTABLISHED; }
const uint8_t *tether_peer_host(const tether_t *t) { return !t ? 0 : t->server ? t->id_pub : t->peer_host_pub; }
const uint8_t *tether_peer_user(const tether_t *t) { return t && t->server && t->user_known ? t->peer_user_pub : 0; }
const uint8_t *tether_session_id(const tether_t *t) { return t && t->keys_ready ? t->session_id : 0; }
