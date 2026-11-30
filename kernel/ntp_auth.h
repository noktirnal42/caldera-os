#ifndef CALDERA_NTP_AUTH_H
#define CALDERA_NTP_AUTH_H
#include <stddef.h>
#include <stdint.h>
#include "sntp.h"
/* NTP symmetric-key authentication (RFC 5905 section 7.3): a request and its reply each end with a 32-bit key identifier and a message digest,
 * digest = H(key || the 48-byte NTP header), H being SHA-256, SHA-384 or SHA-512 (the same construction chrony uses for its SHA2 keys). A reply is trusted
 * only if its digest verifies under our key, so a man in the middle without the key can neither forge the time nor strip the authentication: a reply with no
 * MAC, a wrong key id, a different length, or a bad digest is refused, and a crypto-NAK (key id 0) is reported as such.
 * MD5 and SHA-1 keys are refused (weak); keys shorter than 128 bits are refused. This proves the server knows the shared secret: it needs the secret to be
 * distributed out of band and is not NTS (RFC 8915), which would need a TLS-based key exchange and AES-SIV. Not interoperability-tested against ntpd/chrony.
 * The key file (/ETC/NTP.KEYS) uses chrony's format: one `ID TYPE KEY` per line, KEY ASCII or `HEX:...`, `#` comments. */
enum { NTPKEY_SHA256 = 1, NTPKEY_SHA384 = 2, NTPKEY_SHA512 = 3 };
enum { NTPKEY_OK = 0, NTPKEY_E_NOTFOUND = -1, NTPKEY_E_BAD = -2, NTPKEY_E_WEAK = -3 };
#define NTPKEY_MAX 64
#define NTPKEY_MIN 16
typedef struct { uint32_t id; int alg; uint8_t key[NTPKEY_MAX]; unsigned key_len; } caldera_ntp_key;
/* Find key `id` in the file text. NTPKEY_E_NOTFOUND, NTPKEY_E_WEAK (MD5/SHA1 or a key under 128 bits), or NTPKEY_E_BAD (malformed, an unknown type, or the id appears twice). */
int caldera_ntp_key_find(const char *text, size_t len, uint32_t id, caldera_ntp_key *out);
unsigned caldera_ntp_mac_len(int alg);                                                          /* digest bytes: 32, 48 or 64 (0 for an unknown algorithm) */
/* Append the MAC to the 48-byte request in `packet` (capacity `cap`, at least 48 + 4 + 64). Returns the total length, or 0 on a bad key or capacity. */
size_t caldera_ntp_sign(uint8_t *packet, size_t cap, const caldera_ntp_key *key);
/* Verify a reply of `n` bytes against `key` and then judge it like caldera_sntp_parse_response; SNTP_E_AUTH or SNTP_E_NAK when the MAC fails. On success r->authenticated = 1. */
int caldera_ntp_parse_response_auth(const uint8_t *packet, size_t n, uint64_t t1_fixed, uint64_t t4_fixed, const caldera_ntp_key *key, caldera_sntp_result *r);
#endif
