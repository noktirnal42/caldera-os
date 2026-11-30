#ifndef CALDERA_TETHER_H
#define CALDERA_TETHER_H
#include <stddef.h>
#include <stdint.h>
/* Tether v1 handshake and record layer (docs/TETHER.md): a sans-I/O state machine. It never reads a socket, a clock or a random
 * source; the caller feeds it received bytes, drains the bytes it wants sent, and supplies the random seeds at initialisation.
 * That makes it deterministic, host-testable, fuzzable and usable from any program.
 *
 * Suite: X25519 key exchange (ephemeral, both sides), Ed25519 host and user identity, HKDF-SHA-256, ChaCha20-Poly1305 records.
 *
 * Wire format (all integers big-endian). Every frame is  u16 length | body.
 *   1. client -> server  CLIENT_HELLO  (38 bytes, plaintext): "TETH" | 0x01 | 0x01 | client_ephemeral_pub[32]
 *   2. server -> client  SERVER_HELLO  (134 bytes, plaintext): "TETH" | 0x01 | 0x02 | server_ephemeral_pub[32] | host_pub[32] | host_sig[64]
 *        h        = SHA-256(CLIENT_HELLO body || SERVER_HELLO body[0..70))     (everything but the signature)
 *        host_sig = Ed25519(host_key, "Tether v1 host\0" || h)
 *   3. both: shared = X25519(own_ephemeral, peer_ephemeral)  (all-zero result is rejected)
 *        okm = HKDF-SHA-256(salt = h, ikm = shared, info = "tether v1 keys", 96 bytes) = k_c2s[32] | k_s2c[32] | session_id[32]
 *   4. Every later frame body is ChaCha20-Poly1305: ciphertext(plaintext) | tag[16], nonce = 0000 || counter (u64, big-endian, per direction,
 *      starting at 0), AAD = the two length bytes. Plaintext = type[1] | payload.
 *   5. client -> server  AUTH (type 3): user_pub[32] | Ed25519(user_key, "Tether v1 user\0" || session_id)
 *      server -> client  AUTH_OK (type 4) or AUTH_FAIL (type 5), no payload; AUTH_FAIL is the same for every reason.
 *   6. DATA (0x10, payload up to TETHER_MAX_DATA bytes) in either direction; CLOSE (0x11) ends the session.
 * The client identifies itself only inside the encrypted channel; the server's identity is public (it is signed over the transcript).
 * Channels, flow control and rekeying sit above this layer and are not part of it yet. */
#define TETHER_VERSION 1
#define TETHER_MAX_PLAIN 1024u                  /* type byte plus payload */
#define TETHER_MAX_DATA (TETHER_MAX_PLAIN - 1u)
#define TETHER_FRAME_MAX (2u + TETHER_MAX_PLAIN + 16u)
#define TETHER_CLIENT_HELLO_LEN 38u
#define TETHER_SERVER_HELLO_LEN 134u
#define TETHER_COUNTER_LIMIT (1ull << 32)      /* a direction stops here (rekeying is future work) rather than ever reusing a nonce */

#define TETHER_OK 0
#define TETHER_E_ARG (-1)
#define TETHER_E_BUSY (-2)       /* output waiting to be drained, or received data waiting to be read: do that, then call again */
#define TETHER_E_FRAME (-3)      /* malformed length, magic, version or type */
#define TETHER_E_CRYPTO (-4)     /* record failed authentication, or a degenerate key exchange */
#define TETHER_E_HOSTSIG (-5)    /* the server's signature over the transcript is invalid */
#define TETHER_E_HOSTKEY (-6)    /* the host key is not the pinned one, or the caller refused it */
#define TETHER_E_AUTH (-7)       /* user authentication failed (rejected by the server, or reported by it) */
#define TETHER_E_STATE (-8)      /* call not valid in this state */
#define TETHER_E_EXHAUSTED (-9)  /* nonce counter limit reached */
#define TETHER_E_CLOSED (-10)    /* the peer closed the session cleanly */

typedef enum {
    TETHER_S_NEW = 0,
    TETHER_S_C_WAIT_SERVER_HELLO, TETHER_S_C_WAIT_HOST_DECISION, TETHER_S_C_WAIT_AUTH_RESULT,
    TETHER_S_S_WAIT_CLIENT_HELLO, TETHER_S_S_WAIT_AUTH,
    TETHER_S_ESTABLISHED, TETHER_S_CLOSED, TETHER_S_FAILED
} tether_state;

typedef struct {
    int server;                          /* 1: server role */
    tether_state state;
    int error;                           /* first error, sticky; 0 if none */
    uint8_t eph_priv[32], eph_pub[32];
    uint8_t id_seed[32], id_pub[32];     /* own long-term identity: the user key (client) or the host key (server) */
    uint8_t peer_host_pub[32];           /* client: the server's host key as received */
    uint8_t peer_user_pub[32];           /* server: the client's user key once authenticated */
    const uint8_t *pinned_host;          /* client: expected host key (32 bytes) or NULL to decide after seeing it */
    const uint8_t *authorized; size_t n_authorized;   /* server: n * 32 bytes of acceptable user keys (borrowed) */
    uint8_t hello[TETHER_CLIENT_HELLO_LEN + 70];       /* the transcript bytes hashed into h */
    size_t hello_len;
    uint8_t k_send[32], k_recv[32], session_id[32];
    uint64_t n_send, n_recv;
    int keys_ready, user_known;
    uint8_t in[TETHER_FRAME_MAX]; size_t in_have;
    uint8_t out[TETHER_FRAME_MAX]; size_t out_len, out_pos;
    uint8_t app[TETHER_MAX_PLAIN]; size_t app_len; int app_ready;
} tether_t;

/* Initialise a role. All seeds come from the caller (the kernel's getrandom without the weak flag); never pass predictable bytes.
 * `pinned_host` (client) is the expected 32-byte host public key, or NULL to be asked via tether_host_decision. The arrays and pinned
 * key are borrowed and must outlive the machine. */
void tether_client_init(tether_t *t, const uint8_t eph_seed[32], const uint8_t user_seed[32], const uint8_t *pinned_host);
void tether_server_init(tether_t *t, const uint8_t eph_seed[32], const uint8_t host_seed[32], const uint8_t *authorized, size_t n_authorized);
/* Client: queue CLIENT_HELLO. Server: just arms the machine. Call once, first. */
int tether_start(tether_t *t);

/* Bytes the machine wants sent (valid until consumed), and acknowledgement of how many the transport accepted. Output is available
 * even after a failure (the server's AUTH_FAIL). */
const uint8_t *tether_out(const tether_t *t, size_t *len);
void tether_out_consume(tether_t *t, size_t n);

/* Feed received bytes. Consumes as many as it can use and stops early when it has produced output or received application data; the
 * caller drains/reads and calls again with the rest. Returns TETHER_OK, TETHER_E_BUSY (nothing consumed: drain/read first), TETHER_E_CLOSED
 * after the peer's CLOSE, or an error (the machine is then FAILED and wiped). */
int tether_input(tether_t *t, const uint8_t *data, size_t len, size_t *consumed);

/* Client with no pinned key: after the server's identity is verified the machine waits here. tether_peer_host() is the key to show the
 * user (trust on first use). accept=1 sends AUTH; accept=0 fails with TETHER_E_HOSTKEY. */
int tether_host_decision(tether_t *t, int accept);

/* Application data. read: 1 and fills buf if a record is waiting (the buffer must hold TETHER_MAX_DATA), 0 if none. write: sends up to
 * TETHER_MAX_DATA bytes as one record; TETHER_E_BUSY if earlier output has not been drained. */
int tether_read(tether_t *t, uint8_t *buf, size_t cap, size_t *len);
int tether_write(tether_t *t, const void *data, size_t len);
int tether_close(tether_t *t);           /* queue CLOSE and move to CLOSED */

int tether_is_established(const tether_t *t);
const uint8_t *tether_peer_host(const tether_t *t);   /* client: the host key; server: its own */
const uint8_t *tether_peer_user(const tether_t *t);   /* server: the authenticated user key; NULL before that */
const uint8_t *tether_session_id(const tether_t *t);  /* NULL before the keys exist; unique per session, safe to log */
#endif
