#ifndef CALDERA_TLS_H
#define CALDERA_TLS_H
#include <stddef.h>
#include <stdint.h>
#include "x509.h"
#include "crypto/sha256.h"
/* A TLS 1.3 (RFC 8446) CLIENT as a sans-I/O state machine, in the same style as kernel/tether.h: it never touches a socket, clock or random
 * source. The caller feeds received bytes, sends the bytes it wants sent, and supplies randomness and the current time at initialisation.
 *
 * One cipher suite (TLS_CHACHA20_POLY1305_SHA256), one key exchange (X25519), server authentication by certificate chain (X509: caldera_x509_verify_chain
 * against the given trust anchors and the host name) with CertificateVerify in ECDSA P-256/P-384 or RSA-PSS (SHA-256/384).
 * Not supported (the connection fails cleanly): HelloRetryRequest, client certificates, PSK/resumption/0-RTT, other cipher suites or groups,
 * TLS 1.2 and below, compression, renegotiation. Certificate revocation is not checked. `now` = 0 means the system has no clock: validity dates are
 * then NOT checked (tls_time_checked() reports it so the caller can warn). */
#define TLS_RECORD_MAX 16640u                       /* 5-byte header + 16384 + 256 */
#define TLS_APP_MAX 16000u                          /* application bytes per record we send */
#define TLS_HS_MAX 24576u                           /* the largest handshake message we reassemble (certificate chains are 3-12 KB) */
#define TLS_OK 0
#define TLS_E_ARG (-1)
#define TLS_E_BUSY (-2)                             /* output waiting or application data waiting: drain/read, then call again */
#define TLS_E_PROTOCOL (-3)                         /* malformed or unexpected message */
#define TLS_E_CRYPTO (-4)                           /* record authentication failed, bad key share, bad Finished or CertificateVerify */
#define TLS_E_CERT (-5)                             /* the certificate chain was rejected: see tls_cert_error() */
#define TLS_E_UNSUPPORTED (-6)                      /* the server asked for something this client does not do */
#define TLS_E_ALERT (-7)                            /* the server sent a fatal alert: see tls_alert() */
#define TLS_E_STATE (-8)
#define TLS_E_CLOSED (-9)                           /* the server sent close_notify: a clean end of the stream */
#define TLS_E_TOO_BIG (-10)
typedef enum { TLS_S_NEW = 0, TLS_S_WAIT_SH, TLS_S_WAIT_EE, TLS_S_WAIT_CERT, TLS_S_WAIT_CV, TLS_S_WAIT_FIN, TLS_S_CONNECTED, TLS_S_CLOSED, TLS_S_FAILED } tls_state;
typedef struct {
    tls_state state; int error, cert_error, alert;
    char host[256];
    const caldera_trust_anchors *anchors; int64_t now; int time_checked;
    uint8_t eph_priv[32], eph_pub[32], client_random[32], session_id[32];
    caldera_sha256_ctx transcript;
    uint8_t hs_secret[32], master_secret[32], c_hs[32], s_hs[32];            /* secrets (traffic secrets are kept for finished keys and key updates) */
    uint8_t k_send[32], iv_send[12], k_recv[32], iv_recv[12]; uint64_t seq_send, seq_recv; int enc_send, enc_recv;
    uint8_t c_ap[32], s_ap[32];
    uint8_t in[TLS_RECORD_MAX]; size_t in_have;
    uint8_t out[TLS_RECORD_MAX]; size_t out_len, out_pos;
    uint8_t hs[TLS_HS_MAX]; size_t hs_have;                                   /* reassembled handshake bytes */
    uint8_t app[TLS_RECORD_MAX]; size_t app_len, app_pos; int app_ready;
    int leaf_type; caldera_curve leaf_curve; uint8_t leaf_pt[97]; size_t leaf_pt_len; uint8_t leaf_n[512], leaf_e[8]; size_t leaf_n_len, leaf_e_len;   /* the server's key, copied out of the handshake buffer */
} tls_t;
/* rand96: 32 bytes of X25519 private key, 32 bytes client random, 32 bytes session id: all from a hardware-seeded generator. */
void caldera_tls_init(tls_t *t, const uint8_t rand96[96], const char *host, const caldera_trust_anchors *anchors, int64_t now);
int caldera_tls_start(tls_t *t);                                          /* queue the ClientHello */
const uint8_t *caldera_tls_out(const tls_t *t, size_t *len);
void caldera_tls_out_consume(tls_t *t, size_t n);
int caldera_tls_input(tls_t *t, const uint8_t *data, size_t len, size_t *consumed);   /* consumes up to one record's worth of progress; stops when there is output or application data */
int caldera_tls_is_connected(const tls_t *t);
/* Application data: read returns the number of bytes copied (0 if none waiting). write sends up to TLS_APP_MAX bytes as one record. */
size_t caldera_tls_read(tls_t *t, void *buf, size_t cap);
int caldera_tls_write(tls_t *t, const void *data, size_t len);
int caldera_tls_close(tls_t *t);                                          /* queue close_notify */
int caldera_tls_time_checked(const tls_t *t);
int caldera_tls_cert_error(const tls_t *t);                               /* an X509_E_* code once TLS_E_CERT was returned */
int caldera_tls_alert(const tls_t *t);                                    /* the alert description, once TLS_E_ALERT was returned */
const char *caldera_tls_error(int code);
#endif
