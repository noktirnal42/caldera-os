#include "update_trust.h"
#include "crypto/ed25519.h"

static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int parse_key(const char *s, size_t n, uint8_t out[32]) {
    if (n != 64) return 0;
    for (size_t i = 0; i < 32; ++i) { int a = hexval(s[2 * i]), b = hexval(s[2 * i + 1]); if (a < 0 || b < 0) return 0; out[i] = (uint8_t)(a * 16 + b); }
    return 1;
}
static int same(const uint8_t *a, const uint8_t *b) { uint8_t d = 0; for (int i = 0; i < 32; ++i) d |= (uint8_t)(a[i] ^ b[i]); return d == 0; }
static int find(const uint8_t (*list)[32], unsigned n, const uint8_t *key) { for (unsigned i = 0; i < n; ++i) if (same(list[i], key)) return (int)i; return -1; }
static void copy32(uint8_t *d, const uint8_t *s) { for (int i = 0; i < 32; ++i) d[i] = s[i]; }
static void zero(void *p, size_t n) { uint8_t *b = p; for (size_t i = 0; i < n; ++i) b[i] = 0; }

static int add_revoked(caldera_trust *t, const uint8_t *key) {
    int a = find(t->active, t->n_active, key);
    if (a >= 0) { for (unsigned i = (unsigned)a; i + 1 < t->n_active; ++i) copy32(t->active[i], t->active[i + 1]); --t->n_active; }
    if (find(t->revoked, t->n_revoked, key) >= 0) return TRUST_OK;
    if (t->n_revoked >= CALDERA_TRUST_MAX_REVOKED) return TRUST_E_FULL;
    copy32(t->revoked[t->n_revoked++], key);
    return TRUST_OK;
}

int caldera_trust_parse(const char *text, size_t length, caldera_trust *t) {
    if (!text || !t) return TRUST_E_SYNTAX;
    zero(t, sizeof *t);
    size_t pos = 0;
    uint8_t key[32];
    /* two passes so that "revoked" wins regardless of line order */
    for (int pass = 0; pass < 2; ++pass) {
        pos = 0;
        while (pos < length) {
            size_t s = pos, e = pos; while (e < length && text[e] != '\n') ++e;
            pos = e + 1;
            size_t n = e - s; const char *l = text + s;
            while (n && (l[n - 1] == '\r' || l[n - 1] == ' ' || l[n - 1] == '\t')) --n;
            while (n && (*l == ' ' || *l == '\t')) { ++l; --n; }
            if (n == 0 || l[0] == '#') continue;
            for (size_t i = 0; i < n; ++i) if ((unsigned char)l[i] < 0x20 || (unsigned char)l[i] > 0x7E) return TRUST_E_SYNTAX;
            int revoked = n > 8 && l[0] == 'r' && l[1] == 'e' && l[2] == 'v' && l[3] == 'o' && l[4] == 'k' && l[5] == 'e' && l[6] == 'd' && l[7] == ' ';
            if (!parse_key(revoked ? l + 8 : l, revoked ? n - 8 : n, key)) return TRUST_E_SYNTAX;
            if (pass == 0 && revoked) { int r = add_revoked(t, key); if (r) return r; }
            if (pass == 1 && !revoked && find(t->revoked, t->n_revoked, key) < 0 && find(t->active, t->n_active, key) < 0) {
                if (t->n_active >= CALDERA_TRUST_MAX_ACTIVE) return TRUST_E_FULL;
                copy32(t->active[t->n_active++], key);
            }
        }
    }
    return t->n_active ? TRUST_OK : TRUST_E_NO_KEYS;
}

int caldera_trust_verify(const caldera_trust *t, const void *text, size_t length, const uint8_t sig[64], unsigned *signer) {
    if (!t || !text || !sig) return 0;
    for (unsigned i = 0; i < t->n_active; ++i)
        if (caldera_ed25519_verify(sig, text, length, t->active[i])) { if (signer) *signer = i; return 1; }
    return 0;
}

int caldera_trust_apply(caldera_trust *t, const caldera_manifest *m) {
    if (!t || !m) return TRUST_E_SYNTAX;
    caldera_trust w = *t;
    for (unsigned i = 0; i < m->ntrust; ++i) {
        if (find(w.revoked, w.n_revoked, m->trust[i]) >= 0) return TRUST_E_RETRUST_REVOKED;
        for (unsigned j = 0; j < m->nrevoke; ++j) if (same(m->trust[i], m->revoke[j])) return TRUST_E_RETRUST_REVOKED;   /* trusting and revoking the same key in one breath is nonsense */
        if (find(w.active, w.n_active, m->trust[i]) >= 0) continue;
        if (w.n_active >= CALDERA_TRUST_MAX_ACTIVE) return TRUST_E_FULL;
        copy32(w.active[w.n_active++], m->trust[i]);
    }
    for (unsigned i = 0; i < m->nrevoke; ++i) { int r = add_revoked(&w, m->revoke[i]); if (r) return r; }
    if (w.n_active == 0) return TRUST_E_LOCKOUT;
    *t = w;
    return TRUST_OK;
}

size_t caldera_trust_serialize(const caldera_trust *t, char *out, size_t cap) {
    static const char hx[] = "0123456789abcdef";
    size_t need = (size_t)t->n_active * 65 + (size_t)t->n_revoked * 73;
    if (!out || need + 1 > cap) return 0;
    size_t o = 0;
    for (unsigned i = 0; i < t->n_active; ++i) { for (int k = 0; k < 32; ++k) { out[o++] = hx[t->active[i][k] >> 4]; out[o++] = hx[t->active[i][k] & 15]; } out[o++] = '\n'; }
    for (unsigned i = 0; i < t->n_revoked; ++i) { const char *p = "revoked "; while (*p) out[o++] = *p++; for (int k = 0; k < 32; ++k) { out[o++] = hx[t->revoked[i][k] >> 4]; out[o++] = hx[t->revoked[i][k] & 15]; } out[o++] = '\n'; }
    out[o] = 0;
    return o;
}

const char *caldera_trust_error(int code) {
    switch (code) {
    case TRUST_OK: return "ok";
    case TRUST_E_SYNTAX: return "malformed key file";
    case TRUST_E_FULL: return "too many keys";
    case TRUST_E_NO_KEYS: return "no trusted key";
    case TRUST_E_RETRUST_REVOKED: return "a revoked key cannot be trusted again";
    case TRUST_E_LOCKOUT: return "this would leave no trusted key";
    default: return "unknown error";
    }
}
