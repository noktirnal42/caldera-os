#ifndef CALDERA_UPDATE_TRUST_H
#define CALDERA_UPDATE_TRUST_H
#include <stddef.h>
#include <stdint.h>
#include "update_manifest.h"
/* The set of Ed25519 keys the updater trusts, and how it changes (docs/UPDATES.md, "Key rotation and revocation").
 *
 * /ETC/UPDATE.KEY holds one entry per line: `<64 hex digits>` is a trusted key, `revoked <64 hex digits>` a key that is trusted no more
 * (blank lines and `#` comments are ignored; a file with one bare key, the original format, still works). A manifest must be signed by a
 * trusted, non-revoked key. A *verified* manifest may carry `trust` and `revoke` lines, which change the set:
 *   - a revoked key stays revoked for ever and can never be trusted again (so a leaked old key cannot be brought back);
 *   - the change is refused if it would leave no trusted key (a typo must not lock every future update out);
 *   - the set is changed all-or-nothing, and the caller persists it before installing anything.
 * Honest limit: a client that has not yet seen the revoking manifest still trusts the leaked key; revocation protects clients as they update,
 * and rotation should happen before a key is retired, signing the rotation with the old key. */
#define CALDERA_TRUST_MAX_ACTIVE 8
#define CALDERA_TRUST_MAX_REVOKED 16
typedef struct {
    uint8_t active[CALDERA_TRUST_MAX_ACTIVE][32]; unsigned n_active;
    uint8_t revoked[CALDERA_TRUST_MAX_REVOKED][32]; unsigned n_revoked;
} caldera_trust;
enum { TRUST_OK = 0, TRUST_E_SYNTAX = -1, TRUST_E_FULL = -2, TRUST_E_NO_KEYS = -3, TRUST_E_RETRUST_REVOKED = -4, TRUST_E_LOCKOUT = -5 };
/* Parse a key file. TRUST_E_NO_KEYS if no usable (non-revoked) key results, TRUST_E_SYNTAX for anything malformed. */
int caldera_trust_parse(const char *text, size_t length, caldera_trust *t);
/* 1 if `sig` is a valid signature of text[0..length) by a trusted key; *signer (optional) is that key's index. */
int caldera_trust_verify(const caldera_trust *t, const void *text, size_t length, const uint8_t sig[64], unsigned *signer);
/* Apply the manifest's trust/revoke lines to *t. On any error *t is left untouched. */
int caldera_trust_apply(caldera_trust *t, const caldera_manifest *m);
/* Write the set in file form; returns the length, or 0 if it does not fit. */
size_t caldera_trust_serialize(const caldera_trust *t, char *out, size_t capacity);
const char *caldera_trust_error(int code);
#endif
