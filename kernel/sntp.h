#ifndef CALDERA_SNTP_H
#define CALDERA_SNTP_H
#include <stddef.h>
#include <stdint.h>
/* SNTP client messages (RFC 4330): build a request and validate a response. Pure and freestanding. NTP timestamps are 32.32 fixed point seconds since
 * 1900; "fixed" below means that format. Validation: server mode, version 3 or 4, stratum 1-15 (stratum 0 is a "kiss of death" and refused), leap
 * indicator not "unsynchronised", and the response must echo our transmit timestamp (the nonce: an off-path attacker cannot guess it). NTP here is
 * UNAUTHENTICATED unless a symmetric key is used (ntp_auth.h); NTS (RFC 8915) is not implemented. Callers should say which they used. */
#define SNTP_PACKET 48u
#define SNTP_UNIX_OFFSET 2208988800ULL                          /* seconds between 1900 and 1970 */
typedef struct { int64_t offset_us, delay_us; uint8_t stratum, version; int64_t server_unix_us; uint8_t leap, authenticated; } caldera_sntp_result;     /* leap: the server's leap indicator (0 none, 1 insert, 2 delete); authenticated: the reply carried a valid MAC (ntp_auth.h) */
enum { SNTP_OK = 0, SNTP_E_SHORT = -1, SNTP_E_MODE = -2, SNTP_E_VERSION = -3, SNTP_E_STRATUM = -4, SNTP_E_UNSYNC = -5, SNTP_E_ORIGIN = -6, SNTP_E_TIME = -7, SNTP_E_DELAY = -8, SNTP_E_AUTH = -9, SNTP_E_NAK = -10 };
uint64_t caldera_sntp_fixed_from_unix_us(int64_t unix_us);       /* a 32.32 NTP timestamp for a Unix time in microseconds (era 0) */
int64_t caldera_sntp_unix_us_from_fixed(uint64_t fixed);          /* the era is chosen so the result lies in 2024-2160 (NTP era 0 ends in 2036) */
void caldera_sntp_build_request(uint8_t out[SNTP_PACKET], uint64_t transmit_fixed);
/* t1 = the transmit timestamp we put in the request, t4 = when the reply arrived (both fixed). On SNTP_OK the offset (server minus local, microseconds)
 * and the round-trip delay are filled in; a reply with a negative or enormous delay is refused. */
int caldera_sntp_parse_response(const uint8_t *packet, size_t length, uint64_t t1_fixed, uint64_t t4_fixed, caldera_sntp_result *out);
const char *caldera_sntp_error(int code);
#endif
