#ifndef CALDERA_X509_H
#define CALDERA_X509_H
#include <stddef.h>
#include <stdint.h>
#include "crypto/ecdsa.h"
/* A strict, small X.509 (RFC 5280) reader and TLS server-certificate chain validator. Freestanding and allocation-free: a parsed certificate
 * points into the DER buffer it came from, which must outlive it.
 * Supported: v3 certificates; ECDSA (P-256/P-384, SHA-256/384) and RSA PKCS#1 v1.5 (SHA-256/384) signatures and keys; basicConstraints, keyUsage,
 * extendedKeyUsage, subjectAltName (dNSName). Unknown CRITICAL extensions make a certificate invalid (RFC 5280), as do name constraints.
 * Not supported: RSA-PSS or Ed25519 certificate signatures, certificate revocation (CRL/OCSP), name constraints, policy processing, IDNs beyond
 * plain ASCII comparison, and common-name fallback for host names (a subjectAltName is required). */
#define X509_MAX_SAN 24
enum { X509_KEY_NONE = 0, X509_KEY_EC, X509_KEY_RSA };
enum { X509_SIG_NONE = 0, X509_SIG_ECDSA_SHA256, X509_SIG_ECDSA_SHA384, X509_SIG_RSA_SHA256, X509_SIG_RSA_SHA384 };
typedef struct { const uint8_t *p; size_t n; } x509_span;
typedef struct {
    x509_span der, tbs, issuer, subject, signature;     /* issuer/subject are the complete Name TLVs, compared byte for byte */
    int sig_alg;
    int64_t not_before, not_after;                      /* seconds since 1970-01-01 UTC */
    int key_type; caldera_curve curve;
    x509_span ec_point, rsa_n, rsa_e;
    int has_bc, is_ca, path_len;                        /* path_len -1: unlimited */
    int has_ku; uint32_t ku;                            /* bit 5 (value 0x04 in the first byte) is keyCertSign: stored as flag below */
    int ku_cert_sign, ku_digital_signature;
    int has_eku, eku_server_auth;
    x509_span san[X509_MAX_SAN]; unsigned n_san;
} caldera_x509;
enum { X509_OK = 0, X509_E_PARSE = -1, X509_E_ALG = -2, X509_E_CRITICAL = -3, X509_E_NO_ANCHOR = -4, X509_E_SIGNATURE = -5, X509_E_EXPIRED = -6,
       X509_E_NOT_YET = -7, X509_E_HOSTNAME = -8, X509_E_NOT_CA = -9, X509_E_PATHLEN = -10, X509_E_USAGE = -11, X509_E_CHAIN_TOO_LONG = -12, X509_E_EMPTY = -13 };
int caldera_x509_parse(const uint8_t *der, size_t len, caldera_x509 *c);
const char *caldera_x509_error(int code);
/* Trust anchors: a buffer of records `u32 big-endian length | DER certificate`, concatenated (made by tools/make-trust.py). */
typedef struct { const uint8_t *data; size_t len; } caldera_trust_anchors;
typedef struct { int time_checked; int anchor_index; } caldera_x509_result;
#define X509_MAX_CHAIN 8
/* Validate a presented chain (certs[0] is the server's certificate, each next one should certify the previous; the last must be certified by, or be,
 * a trust anchor). `host` is the name being connected to. `now` is the current time in seconds since 1970, or 0 if the system has no clock: then
 * validity dates are NOT checked and result->time_checked is 0 (the caller must tell the user). Returns X509_OK or a negative X509_E_*. */
int caldera_x509_verify_chain(const x509_span *certs, unsigned n, const caldera_trust_anchors *anchors, const char *host, int64_t now, caldera_x509_result *res);
/* Verify that `sig` (a signature in the TLS/X.509 DER encoding for ECDSA, raw for RSA) over `hash` was made by the key of `c`; `hash_alg` as in TLS signature schemes. */
int caldera_x509_check_signature(const caldera_x509 *signer, int sig_alg, const uint8_t *msg, size_t msg_len, const uint8_t *sig, size_t sig_len);
int caldera_x509_host_matches(const caldera_x509 *c, const char *host);
#endif
