#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/tether.h"
#include "../kernel/crypto/ed25519.h"
#include "../kernel/crypto/x25519.h"

/* ---- deterministic test randomness (the machine itself never draws any) ---- */
static uint64_t rs = 1;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }
static void seed32(uint8_t out[32], uint8_t tag) { for (int i = 0; i < 32; ++i) out[i] = (uint8_t)(i * 37 + tag * 11 + 5); }

typedef struct { uint8_t d[4096]; size_t n; } buf_t;
static void buf_add(buf_t *b, const uint8_t *p, size_t n) { assert(b->n + n <= sizeof b->d); memcpy(b->d + b->n, p, n); b->n += n; }
static void buf_drop(buf_t *b, size_t n) { assert(n <= b->n); memmove(b->d, b->d + n, b->n - n); b->n -= n; }

/* ---- a two-party runner with an optional corrupting wire ---- */
enum { M_NONE, M_FLIP, M_DROP, M_DUP, M_SWAP, M_TRUNC, M_GARBAGE, M_ZERO, M_COUNT };
typedef struct {
    tether_t c, s;
    buf_t to_c, to_s;                       /* bytes in flight */
    int mode, target, frames_seen, applied;  /* corruption: which frame number and how */
    uint8_t held[2000]; size_t held_n; int holding_for; /* for M_SWAP */
    int chunky;                              /* feed the peer in random small chunks */
    int c_msgs, s_msgs;                      /* script lengths */
    int c_sent, s_sent, c_got, s_got;
    int bad_delivery;                        /* a delivered message differed from what the peer sent: must never happen */
    int c_closed, s_closed;
    int tofu;                                /* client has no pinned key and accepts after the decision */
    buf_t cap_c2s, cap_s2c;                  /* the clean byte streams as they left each side (before corruption), for the oracle */
} run_t;

static size_t msg_len(int side, int i) { return 1 + (size_t)((i * 211 + side * 97) % 1023); }
static void msg_fill(int side, int i, uint8_t *p, size_t n) { for (size_t k = 0; k < n; ++k) p[k] = (uint8_t)(k * 7 + i * 13 + side * 101 + 3); }

static void wire(run_t *r, int from_client, const uint8_t *frame, size_t n) {
    buf_t *dst = from_client ? &r->to_s : &r->to_c;
    if (from_client) buf_add(&r->cap_c2s, frame, n); else buf_add(&r->cap_s2c, frame, n);
    int idx = r->frames_seen++;
    uint8_t tmp[2000]; memcpy(tmp, frame, n);
    if (r->holding_for) { buf_add(dst, tmp, n); buf_add(dst, r->held, r->held_n); r->holding_for = 0; return; }   /* the held frame goes second */
    if (r->mode == M_NONE || idx != r->target) { buf_add(dst, tmp, n); return; }
    r->applied = 1;
    switch (r->mode) {
    case M_FLIP: tmp[rnd() % n] ^= (uint8_t)(1u << (rnd() % 8)); buf_add(dst, tmp, n); break;
    case M_DROP: break;
    case M_DUP: buf_add(dst, tmp, n); buf_add(dst, tmp, n); break;
    case M_SWAP: memcpy(r->held, tmp, n); r->held_n = n; r->holding_for = 1; break;
    case M_TRUNC: if (n < 2) { r->applied = 0; buf_add(dst, tmp, n); } else buf_add(dst, tmp, 1 + rnd() % (n - 1)); break;
    case M_GARBAGE: { uint8_t g[60]; for (size_t i = 0; i < sizeof g; ++i) g[i] = (uint8_t)rnd(); buf_add(dst, g, sizeof g); buf_add(dst, tmp, n); break; }
    case M_ZERO: memset(tmp, 0, n); buf_add(dst, tmp, n); break;
    default: buf_add(dst, tmp, n);
    }
}

static void side_step(run_t *r, int is_client) {
    tether_t *t = is_client ? &r->c : &r->s;
    buf_t *inbox = is_client ? &r->to_c : &r->to_s;
    int *sent = is_client ? &r->c_sent : &r->s_sent, nmsg = is_client ? r->c_msgs : r->s_msgs;
    int *got = is_client ? &r->c_got : &r->s_got;
    int peer_side = is_client ? 1 : 0, own_side = is_client ? 0 : 1;
    int *closed = is_client ? &r->c_closed : &r->s_closed;
    size_t n;
    const uint8_t *o = tether_out(t, &n);
    if (n) { uint8_t f[2000]; memcpy(f, o, n); tether_out_consume(t, n); wire(r, is_client, f, n); return; }
    uint8_t app[TETHER_MAX_DATA + 8]; size_t alen;
    if (tether_read(t, app, sizeof app, &alen) == 1) {
        uint8_t want[1100];
        if (*got >= nmsg + 8) { r->bad_delivery = 1; return; }
        size_t wl = msg_len(peer_side, *got); msg_fill(peer_side, *got, want, wl);
        int peer_msgs = is_client ? r->s_msgs : r->c_msgs;
        if (*got >= peer_msgs || alen != wl || memcmp(app, want, wl)) r->bad_delivery = 1;
        ++*got;
        return;
    }
    if (is_client && t->state == TETHER_S_C_WAIT_HOST_DECISION && r->tofu) {
        const uint8_t *hk = tether_peer_host(t); assert(hk);
        tether_host_decision(t, 1); return;
    }
    if (tether_is_established(t)) {
        if (*sent < nmsg) { uint8_t m[1100]; size_t l = msg_len(own_side, *sent); msg_fill(own_side, *sent, m, l); if (tether_write(t, m, l) == TETHER_OK) ++*sent; return; }
        if (is_client && *got >= r->s_msgs && *sent >= nmsg) { if (tether_close(t) == TETHER_OK) *closed = 1; return; }
    }
    if (inbox->n) {
        size_t chunk = r->chunky ? 1 + rnd() % 7 : inbox->n;
        if (chunk > inbox->n) chunk = inbox->n;
        size_t used = 0;
        int rc = tether_input(t, inbox->d, chunk, &used);
        buf_drop(inbox, used);
        if (rc == TETHER_E_CLOSED && !is_client) *closed = 1;
        if (rc != TETHER_OK && rc != TETHER_E_BUSY && rc != TETHER_E_CLOSED) { assert(t->state == TETHER_S_FAILED && t->error == rc); inbox->n = 0; }   /* a failed machine: discard the rest */
    }
}

static void run_init(run_t *r, int tofu, const uint8_t *authorized, size_t n_auth, const uint8_t *pinned, int c_msgs, int s_msgs, uint8_t salt) {
    memset(r, 0, sizeof *r);
    uint8_t ce[32], se[32], us[32], hs[32];
    seed32(ce, (uint8_t)(1 + salt)); seed32(se, (uint8_t)(2 + salt)); seed32(us, 3); seed32(hs, 4);
    tether_client_init(&r->c, ce, us, pinned);
    tether_server_init(&r->s, se, hs, authorized, n_auth);
    r->tofu = tofu; r->c_msgs = c_msgs; r->s_msgs = s_msgs;
    assert(tether_start(&r->c) == TETHER_OK && tether_start(&r->s) == TETHER_OK);
}
/* Run until nothing changes for a while (or the step cap): a state fingerprint decides whether a round made progress. */
static size_t fingerprint(const run_t *r) {
    return r->to_c.n * 3 + r->to_s.n * 5 + (size_t)r->c.state * 7 + (size_t)r->s.state * 11 + r->c.in_have * 13 + r->s.in_have * 17 + r->c.out_len * 19 + r->s.out_len * 23
         + (size_t)(r->c_sent + r->s_sent + r->c_got + r->s_got) * 29 + r->c.n_send * 31 + r->s.n_send * 37 + r->c.n_recv * 41 + r->s.n_recv * 43 + (size_t)r->frames_seen * 47 + r->c_closed * 53 + r->s_closed * 59;
}
static void run_go(run_t *r, int steps) {
    int idle = 0; size_t last = fingerprint(r) + 1;
    for (int i = 0; i < steps && idle < 6; ++i) {
        side_step(r, 1); side_step(r, 0);
        size_t f = fingerprint(r);
        idle = f == last ? idle + 1 : 0; last = f;
    }
}
static int run_success(const run_t *r) { return r->c_closed && r->s_closed && r->c_got == r->s_msgs && r->s_got == r->c_msgs && !r->bad_delivery; }

static uint8_t host_pub[32], user_pub[32], other_pub[32];
static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; ++i) printf("%02x", p[i]); }


#include "../kernel/crypto/chacha20poly1305.h"
/* A second, test-side implementation of the record layer, used to hand-craft frames a well-behaved machine would never send. */
static size_t test_seal(const tether_t *t, uint64_t counter, uint8_t type, const uint8_t *payload, size_t plen, uint8_t *frame) {
    uint8_t plain[TETHER_MAX_PLAIN], nonce[12] = {0};
    size_t pl = 1 + plen, flen = pl + 16;
    plain[0] = type; if (plen) memcpy(plain + 1, payload, plen);
    frame[0] = (uint8_t)(flen >> 8); frame[1] = (uint8_t)flen;
    for (int i = 0; i < 8; ++i) nonce[4 + i] = (uint8_t)(counter >> (56 - 8 * i));
    caldera_aead_seal(t->k_send, nonce, frame, 2, plain, pl, frame + 2, frame + 2 + pl);
    return 2 + flen;
}
/* Drive a handshake directly (no corruption) until both ends are established, with the client trusting the host on first use. */
static int manual_handshake(tether_t *c, tether_t *sv) {
    for (int i = 0; i < 100 && !(tether_is_established(c) && tether_is_established(sv)); ++i) {
        size_t n; const uint8_t *o;
        o = tether_out(c, &n); if (n) { uint8_t f[2000]; memcpy(f, o, n); tether_out_consume(c, n); size_t u; if (tether_input(sv, f, n, &u) != TETHER_OK || u != n) return 0; }
        o = tether_out(sv, &n); if (n) { uint8_t f[2000]; memcpy(f, o, n); tether_out_consume(sv, n); size_t u; if (tether_input(c, f, n, &u) != TETHER_OK || u != n) return 0; }
        if (c->state == TETHER_S_C_WAIT_HOST_DECISION) tether_host_decision(c, 1);
    }
    return tether_is_established(c) && tether_is_established(sv);
}
static int take_frame(tether_t *t, uint8_t *f, size_t *n) { size_t l; const uint8_t *o = tether_out(t, &l); if (!l) return 0; memcpy(f, o, l); *n = l; tether_out_consume(t, l); return 1; }
static void new_pair(tether_t *c, tether_t *sv, uint8_t salt) {
    uint8_t ce[32], se[32], us[32], hs[32];
    seed32(ce, (uint8_t)(1 + salt)); seed32(se, (uint8_t)(2 + salt)); seed32(us, 3); seed32(hs, 4);
    tether_client_init(c, ce, us, 0); tether_server_init(sv, se, hs, user_pub, 1);
    assert(tether_start(c) == TETHER_OK && tether_start(sv) == TETHER_OK);
    assert(manual_handshake(c, sv));
}

int main(void) {
    uint8_t s[32];
    seed32(s, 4); caldera_ed25519_pubkey(host_pub, s);
    seed32(s, 3); caldera_ed25519_pubkey(user_pub, s);
    seed32(s, 99); caldera_ed25519_pubkey(other_pub, s);
    run_t *r = calloc(1, sizeof *r);

    /* 1. happy path, pinned host key, authorised user, whole-buffer delivery and 1-7 byte chunks */
    for (int chunky = 0; chunky < 2; ++chunky) {
        run_init(r, 0, user_pub, 1, host_pub, 6, 5, 0); r->chunky = chunky; rs = 77;
        run_go(r, 60000);
        assert(run_success(r) && r->c.state == TETHER_S_CLOSED && r->s.state == TETHER_S_CLOSED);
        assert(!memcmp(tether_peer_user(&r->s), user_pub, 32) && !memcmp(tether_peer_host(&r->c), host_pub, 32));
        assert(!memcmp(tether_session_id(&r->c), tether_session_id(&r->s), 32));
        uint8_t zero[32] = {0};
        assert(!memcmp(r->c.k_send, zero, 32) && !memcmp(r->s.k_recv, zero, 32) && !memcmp(r->c.eph_priv, zero, 32));   /* secrets are wiped after close */
    }

    /* 2. trust on first use: the client waits, input is refused meanwhile, accept proceeds */
    run_init(r, 1, user_pub, 1, 0, 2, 2, 0); rs = 5;
    for (int i = 0; i < 40 && r->c.state != TETHER_S_C_WAIT_HOST_DECISION; ++i) { r->tofu = 0; side_step(r, 1); side_step(r, 0); }
    assert(r->c.state == TETHER_S_C_WAIT_HOST_DECISION && !memcmp(tether_peer_host(&r->c), host_pub, 32));
    { size_t used; uint8_t b = 1; assert(tether_input(&r->c, &b, 1, &used) == TETHER_E_BUSY && used == 0); size_t n; tether_out(&r->c, &n); assert(n == 0); }   /* no AUTH sent yet */
    assert(tether_host_decision(&r->c, 1) == TETHER_OK && tether_host_decision(&r->c, 1) == TETHER_E_STATE);
    r->tofu = 1; run_go(r, 60000); assert(run_success(r));

    /* 3. the user refuses the host key: failure, and not a single AUTH byte is produced */
    run_init(r, 0, user_pub, 1, 0, 1, 1, 0);
    for (int i = 0; i < 40 && r->c.state != TETHER_S_C_WAIT_HOST_DECISION; ++i) { side_step(r, 1); side_step(r, 0); }
    assert(tether_host_decision(&r->c, 0) == TETHER_E_HOSTKEY && r->c.state == TETHER_S_FAILED);
    { size_t n; tether_out(&r->c, &n); assert(n == 0); uint8_t z[32] = {0}; assert(!memcmp(r->c.k_send, z, 32)); }

    /* 4. wrong pinned host key: refused after verifying the signature, nothing sent */
    run_init(r, 0, user_pub, 1, other_pub, 1, 1, 0); run_go(r, 100);
    assert(r->c.state == TETHER_S_FAILED && r->c.error == TETHER_E_HOSTKEY && r->s.state != TETHER_S_ESTABLISHED && r->c_got == 0);

    /* 5. unauthorised user: both sides fail with the auth error, and the client learns it */
    run_init(r, 0, other_pub, 1, host_pub, 1, 1, 0); run_go(r, 100);
    assert(r->s.state == TETHER_S_FAILED && r->s.error == TETHER_E_AUTH && r->c.state == TETHER_S_FAILED && r->c.error == TETHER_E_AUTH && !r->s.user_known);
    run_init(r, 0, 0, 0, host_pub, 1, 1, 0); run_go(r, 100);                    /* an empty authorised list admits nobody */
    assert(r->s.error == TETHER_E_AUTH && r->c.error == TETHER_E_AUTH);

    /* 6. valid encryption but a bad user signature: the server still answers AUTH_FAIL and fails */
    run_init(r, 0, user_pub, 1, 0, 1, 1, 0);
    for (int i = 0; i < 40 && r->c.state != TETHER_S_C_WAIT_HOST_DECISION; ++i) { side_step(r, 1); side_step(r, 0); }
    { uint8_t payload[96], f[TETHER_FRAME_MAX]; memcpy(payload, user_pub, 32); memset(payload + 32, 0x42, 64);      /* the right key, a made-up signature */
      size_t fl = test_seal(&r->c, 0, 3, payload, sizeof payload, f); size_t u;
      assert(tether_input(&r->s, f, fl, &u) == TETHER_E_AUTH && r->s.state == TETHER_S_FAILED);
      size_t n; const uint8_t *o = tether_out(&r->s, &n); assert(n > 2);                  /* an AUTH_FAIL record is queued */
      uint8_t reply[200]; memcpy(reply, o, n); r->c.state = TETHER_S_C_WAIT_AUTH_RESULT; r->c.n_send = 1;
      assert(tether_input(&r->c, reply, n, &u) == TETHER_E_AUTH && r->c.state == TETHER_S_FAILED); }

    /* 7. a low-order ephemeral key in CLIENT_HELLO: the server refuses and sends nothing */
    { uint8_t hs[32], es[32]; seed32(hs, 4); seed32(es, 2); tether_t srv; tether_server_init(&srv, es, hs, user_pub, 1); tether_start(&srv);
      uint8_t hello[2 + TETHER_CLIENT_HELLO_LEN] = { 0, TETHER_CLIENT_HELLO_LEN, 'T', 'E', 'T', 'H', 1, 1 };      /* the 32 key bytes stay zero */
      size_t used; assert(tether_input(&srv, hello, sizeof hello, &used) == TETHER_E_CRYPTO && srv.state == TETHER_S_FAILED);
      size_t n; tether_out(&srv, &n); assert(n == 0); }

    /* 8. malformed frames: oversized length, wrong magic/version/type, zero length, input after failure */
    { uint8_t hs[32], es[32]; seed32(hs, 4); seed32(es, 2); tether_t srv; size_t used;
      const uint8_t big[] = { 0xFF, 0xFF, 1, 2, 3 };
      tether_server_init(&srv, es, hs, user_pub, 1); tether_start(&srv); assert(tether_input(&srv, big, sizeof big, &used) == TETHER_E_FRAME && used == 2);
      uint8_t hello[2 + TETHER_CLIENT_HELLO_LEN] = { 0, TETHER_CLIENT_HELLO_LEN, 'T', 'E', 'T', 'H', 1, 1 };
      for (int field = 2; field < 8; ++field) { uint8_t h2[sizeof hello]; memcpy(h2, hello, sizeof hello); h2[field] ^= 0x20;
          tether_server_init(&srv, es, hs, user_pub, 1); tether_start(&srv); assert(tether_input(&srv, h2, sizeof h2, &used) == TETHER_E_FRAME); }
      tether_server_init(&srv, es, hs, user_pub, 1); tether_start(&srv); const uint8_t zero_len[] = { 0, 0 }; assert(tether_input(&srv, zero_len, 2, &used) == TETHER_E_FRAME);
      assert(tether_input(&srv, big, 3, &used) == TETHER_E_FRAME && used == 0);          /* sticky: a failed machine stays failed */
      tether_t unstarted; tether_server_init(&unstarted, es, hs, user_pub, 1); assert(tether_input(&unstarted, big, 2, &used) == TETHER_E_STATE);
      assert(tether_write(&unstarted, "x", 1) == TETHER_E_STATE && tether_close(&unstarted) == TETHER_E_STATE && tether_start(&unstarted) == TETHER_OK && tether_start(&unstarted) == TETHER_E_STATE); }

    /* 9. record layer: replay, reordering, bit flips, truncation, wrong types, limits, close */
    { tether_t c, sv; uint8_t f1[TETHER_FRAME_MAX], f2[TETHER_FRAME_MAX], f3[TETHER_FRAME_MAX], rd[TETHER_MAX_DATA]; size_t n1, n2, n3, u, rl;
      new_pair(&c, &sv, 0);
      { uint8_t z[32] = {0}; assert(!memcmp(c.eph_priv, z, 32) && !memcmp(sv.eph_priv, z, 32)); }      /* forward secrecy: the ephemeral private keys are gone once the keys are derived */
      assert(tether_write(&c, "one", 3) == TETHER_OK && tether_write(&c, "two", 3) == TETHER_E_BUSY);            /* one frame at a time */
      take_frame(&c, f1, &n1); assert(tether_write(&c, "two", 3) == TETHER_OK); take_frame(&c, f2, &n2);
      assert(tether_write(&c, "three", 5) == TETHER_OK); take_frame(&c, f3, &n3);
      assert(tether_write(&c, "", 0) == TETHER_E_ARG && tether_write(&c, "x", TETHER_MAX_DATA + 1) == TETHER_E_ARG);
      { uint8_t big[TETHER_MAX_DATA]; memset(big, 7, sizeof big); assert(tether_write(&c, big, sizeof big) == TETHER_OK); size_t nn; uint8_t ff[TETHER_FRAME_MAX]; take_frame(&c, ff, &nn); assert(nn == TETHER_FRAME_MAX);
        /* in order: all delivered (counter is 1+3 = 4 at the big one, so deliver f1..f3 first) */ }
      assert(tether_input(&sv, f1, n1, &u) == TETHER_OK && u == n1 && tether_read(&sv, rd, sizeof rd, &rl) == 1 && rl == 3 && !memcmp(rd, "one", 3));
      assert(tether_input(&sv, f2, n2, &u) == TETHER_OK && tether_read(&sv, rd, sizeof rd, &rl) == 1 && !memcmp(rd, "two", 3));
      assert(tether_input(&sv, f3, n3, &u) == TETHER_OK && tether_read(&sv, rd, sizeof rd, &rl) == 1 && rl == 5);
      assert(tether_read(&sv, rd, sizeof rd, &rl) == 0);
      assert(tether_input(&sv, f2, n2, &u) == TETHER_E_CRYPTO && sv.state == TETHER_S_FAILED);                  /* replay of an old record */
      new_pair(&c, &sv, 1); tether_write(&c, "one", 3); take_frame(&c, f1, &n1); tether_write(&c, "two", 3); take_frame(&c, f2, &n2);
      assert(tether_input(&sv, f2, n2, &u) == TETHER_E_CRYPTO);                                                   /* out of order */
      /* every single-bit flip of a record is rejected; flips in the length bytes either fail or leave the machine waiting, never deliver */
      new_pair(&c, &sv, 2); tether_write(&c, "one", 3); take_frame(&c, f1, &n1);
      { tether_t sv0 = sv;
        for (size_t pos = 0; pos < n1; ++pos) for (int bit = 0; bit < 8; ++bit) {
          sv = sv0;
          uint8_t m[TETHER_FRAME_MAX]; memcpy(m, f1, n1); m[pos] ^= (uint8_t)(1u << bit);
          int rc = tether_input(&sv, m, n1, &u);
          assert(tether_read(&sv, rd, sizeof rd, &rl) == 0);
          if (pos >= 2) assert(rc == TETHER_E_CRYPTO); else assert(rc == TETHER_E_CRYPTO || rc == TETHER_E_FRAME || rc == TETHER_OK);
        } }
      new_pair(&c, &sv, 3); tether_write(&c, "one", 3); take_frame(&c, f1, &n1);
      assert(tether_input(&sv, f1, n1 - 1, &u) == TETHER_OK && !sv.app_ready && sv.state == TETHER_S_ESTABLISHED);   /* truncated: waits */
      assert(tether_input(&sv, f1 + n1 - 1, 1, &u) == TETHER_OK && sv.app_ready);                                   /* the last byte completes it */
      /* unknown record types and a repeated AUTH after the handshake */
      new_pair(&c, &sv, 4); n1 = test_seal(&c, c.n_send, 0x77, (const uint8_t *)"x", 1, f1); assert(tether_input(&sv, f1, n1, &u) == TETHER_E_FRAME);
      new_pair(&c, &sv, 5); { uint8_t pl[96] = {0}; n1 = test_seal(&c, c.n_send, 3, pl, sizeof pl, f1); assert(tether_input(&sv, f1, n1, &u) == TETHER_E_FRAME); }
      new_pair(&c, &sv, 6); n1 = test_seal(&c, c.n_send, 0x11, (const uint8_t *)"zz", 2, f1); assert(tether_input(&sv, f1, n1, &u) == TETHER_E_FRAME);   /* CLOSE with a payload */
      /* a record sealed under the wrong direction key is rejected (no reflection) */
      new_pair(&c, &sv, 7); tether_write(&sv, "echo", 4); take_frame(&sv, f1, &n1); assert(tether_input(&sv, f1, n1, &u) == TETHER_E_CRYPTO);
      /* nonce exhaustion: the counter stops at the limit instead of wrapping */
      new_pair(&c, &sv, 8); c.n_send = TETHER_COUNTER_LIMIT - 1; sv.n_recv = TETHER_COUNTER_LIMIT - 1;
      assert(tether_write(&c, "last", 4) == TETHER_OK); take_frame(&c, f1, &n1);
      assert(tether_input(&sv, f1, n1, &u) == TETHER_OK && tether_read(&sv, rd, sizeof rd, &rl) == 1);
      assert(tether_write(&c, "more", 4) == TETHER_E_EXHAUSTED && c.state == TETHER_S_FAILED);
      new_pair(&c, &sv, 9); sv.n_recv = TETHER_COUNTER_LIMIT; tether_write(&c, "x", 1); take_frame(&c, f1, &n1); assert(tether_input(&sv, f1, n1, &u) == TETHER_E_EXHAUSTED);
      /* clean close */
      new_pair(&c, &sv, 10);
      assert(tether_close(&c) == TETHER_OK && c.state == TETHER_S_CLOSED && tether_write(&c, "x", 1) == TETHER_E_STATE);
      take_frame(&c, f1, &n1); assert(tether_input(&sv, f1, n1, &u) == TETHER_E_CLOSED && sv.state == TETHER_S_CLOSED && tether_input(&sv, f1, n1, &u) == TETHER_E_CLOSED);
      /* an application record the machine has not been read blocks further input (back-pressure) */
      new_pair(&c, &sv, 11); tether_write(&c, "a", 1); take_frame(&c, f1, &n1); tether_write(&c, "b", 1); take_frame(&c, f2, &n2);
      uint8_t both[2 * TETHER_FRAME_MAX]; memcpy(both, f1, n1); memcpy(both + n1, f2, n2);
      assert(tether_input(&sv, both, n1 + n2, &u) == TETHER_OK && u == n1);                                      /* stops after the first record */
      assert(tether_input(&sv, both + u, n2, &u) == TETHER_E_BUSY && u == 0);
      assert(tether_read(&sv, rd, sizeof rd, &rl) == 1 && tether_input(&sv, both + n1, n2, &u) == TETHER_OK && tether_read(&sv, rd, sizeof rd, &rl) == 1 && rd[0] == 'b');
    }

    /* 10. random garbage at every stage never crashes and never delivers data */
    for (int iter = 0; iter < 3000; ++iter) {
        rs = 1000 + (uint64_t)iter * 7919;
        uint8_t g[1300]; size_t gl = 1 + rnd() % sizeof g; for (size_t i = 0; i < gl; ++i) g[i] = (uint8_t)rnd();
        tether_t a, b; uint8_t ce[32], se[32], us[32], hs[32]; seed32(ce, 1); seed32(se, 2); seed32(us, 3); seed32(hs, 4);
        int stage = iter % 4;
        if (stage == 0) { tether_server_init(&a, se, hs, user_pub, 1); tether_start(&a); }
        else if (stage == 1) { tether_client_init(&a, ce, us, host_pub); tether_start(&a); size_t n; tether_out_consume(&a, 100000); (void)n; }
        else if (stage == 2) { tether_server_init(&a, se, hs, user_pub, 1); tether_start(&a); g[0] = 0; g[1] = TETHER_CLIENT_HELLO_LEN; memcpy(g + 2, "TETH\x01\x01", 6); if (gl < 40) gl = 40; }
        else { new_pair(&a, &b, (uint8_t)iter); }
        size_t off = 0, used;
        while (off < gl) { size_t chunk = 1 + rnd() % 200; if (chunk > gl - off) chunk = gl - off; int rc = tether_input(&a, g + off, chunk, &used); off += used;
            size_t n; tether_out(&a, &n); if (n) tether_out_consume(&a, n);
            uint8_t rd[TETHER_MAX_DATA]; size_t rl; assert(stage != 3 || tether_read(&a, rd, sizeof rd, &rl) == 0);
            if (rc != TETHER_OK) break; if (used == 0) break; }
    }

    /* 11. the corrupting wire: one mutation per run, in every mode, at every frame position; the delivered data is always exactly what was sent */
    { int runs = 0, clean_ok = 0, mutated_applied = 0;
      int iters = getenv("TETHER_FUZZ_ITERS") ? atoi(getenv("TETHER_FUZZ_ITERS")) : 4000;
      for (int iter = 0; iter < iters; ++iter) {
          rs = 12345 + (uint64_t)iter * 2654435761u;
          int cm = 1 + (int)(rnd() % 4), sm = 1 + (int)(rnd() % 4), pin = rnd() & 1;
          run_init(r, !pin, user_pub, 1, pin ? host_pub : 0, cm, sm, (uint8_t)iter);
          r->mode = iter % M_COUNT; r->chunky = (iter / M_COUNT) & 1;
          r->target = (int)(rnd() % (unsigned)(5 + cm + sm));
          run_go(r, 60000);
          ++runs;
          assert(!r->bad_delivery);
          int exempt = r->mode == M_DUP && (r->target == r->frames_seen - 1 || r->to_c.n || r->to_s.n);   /* a duplicate nobody ever read (the final CLOSE, or bytes left after the client finished) changes nothing */
          if (r->mode == M_NONE || !r->applied) { assert(run_success(r)); ++clean_ok; }
          else if (!exempt) { if (run_success(r)) fprintf(stderr, "UNDETECTED: iter=%d mode=%d target=%d frames=%d pin=%d cm=%d sm=%d chunky=%d\n", iter, r->mode, r->target, r->frames_seen, pin, cm, sm, r->chunky); assert(!run_success(r)); ++mutated_applied; }
      }
      printf("corrupting wire: %d runs, %d clean completions, %d mutated runs all rejected\n", runs, clean_ok, mutated_applied); }

    /* 11b. a man in the middle who swaps an ephemeral key (the signature must cover the whole transcript, both hellos) */
    { uint8_t ce[32], se[32], us[32], hs[32], as[32], ap[32]; seed32(ce, 1); seed32(se, 2); seed32(us, 3); seed32(hs, 4); seed32(as, 50); caldera_x25519_base(ap, as);
      uint8_t ch[200], sh[200]; size_t chn, shn, u; tether_t c, sv;
      /* the server's ephemeral key replaced on its way to the client */
      tether_client_init(&c, ce, us, host_pub); tether_server_init(&sv, se, hs, user_pub, 1); tether_start(&c); tether_start(&sv);
      assert(take_frame(&c, ch, &chn) && tether_input(&sv, ch, chn, &u) == TETHER_OK && take_frame(&sv, sh, &shn));
      memcpy(sh + 2 + 6, ap, 32);
      assert(tether_input(&c, sh, shn, &u) == TETHER_E_HOSTSIG && c.state == TETHER_S_FAILED);
      size_t n; tether_out(&c, &n); assert(n == 0);
      /* the client's ephemeral key replaced on its way to the server: the server cannot know, the client must notice */
      tether_client_init(&c, ce, us, host_pub); tether_server_init(&sv, se, hs, user_pub, 1); tether_start(&c); tether_start(&sv);
      assert(take_frame(&c, ch, &chn)); memcpy(ch + 2 + 6, ap, 32);
      assert(tether_input(&sv, ch, chn, &u) == TETHER_OK && take_frame(&sv, sh, &shn));
      assert(tether_input(&c, sh, shn, &u) == TETHER_E_HOSTSIG);
      /* a valid server hello for someone else's client hello, replayed to this client */
      uint8_t se2[32], ce2[32]; seed32(se2, 60); seed32(ce2, 61); tether_t c2, sv2; uint8_t ch2[200], sh2[200]; size_t chn2, shn2;
      tether_client_init(&c2, ce2, us, host_pub); tether_server_init(&sv2, se2, hs, user_pub, 1); tether_start(&c2); tether_start(&sv2);
      assert(take_frame(&c2, ch2, &chn2) && tether_input(&sv2, ch2, chn2, &u) == TETHER_OK && take_frame(&sv2, sh2, &shn2));
      tether_client_init(&c, ce, us, host_pub); tether_start(&c); assert(take_frame(&c, ch, &chn));
      assert(tether_input(&c, sh2, shn2, &u) == TETHER_E_HOSTSIG); }

    /* 12. deterministic transcript for the independent Python oracle */
    run_init(r, 0, user_pub, 1, host_pub, 3, 3, 0); rs = 1; run_go(r, 60000);
    assert(run_success(r));
    printf("kat c2s "); hex(r->cap_c2s.d, r->cap_c2s.n); printf("\nkat s2c "); hex(r->cap_s2c.d, r->cap_s2c.n); printf("\n");
    printf("kat session "); hex(tether_session_id(&r->c), 32); printf("\n");
    printf("tether handshake test passed\n");
    free(r);
    return 0;
}
