#include "bootcfg.h"

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int key_is(const char *l, size_t n, const char *k, size_t kn) { if (n != kn) return 0; for (size_t i = 0; i < n; ++i) if (l[i] != k[i]) return 0; return 1; }
static int slot_index(char s) { return s == 'A' ? 0 : s == 'B' ? 1 : -1; }

void bootcfg_default(caldera_bootcfg *c) { unsigned char *p = (unsigned char *)c; for (size_t i = 0; i < sizeof *c; ++i) p[i] = 0; c->active = 'A'; }

int bootcfg_parse(const char *t, size_t n, caldera_bootcfg *c) {
    bootcfg_default(c); c->active = 0;
    if (!t || n > BOOTCFG_MAX_BYTES) return BOOTCFG_E_TOO_BIG;
    size_t pos = 0; int line_no = 0;
    while (pos < n) {
        size_t s = pos, e = pos; while (e < n && t[e] != '\n') ++e;
        if (e == n) return BOOTCFG_E_SYNTAX;                                   /* every line ends with a newline: a cut-off file is refused */
        pos = e + 1; size_t len = e - s; const char *l = t + s;
        if (len && l[len - 1] == '\r') --len;
        for (size_t i = 0; i < len; ++i) if ((unsigned char)l[i] < 0x20 || (unsigned char)l[i] > 0x7E) return BOOTCFG_E_SYNTAX;
        if (len == 0) continue;
        if (line_no++ == 0) { static const char h[] = "caldera-boot 1"; if (len != sizeof h - 1) return BOOTCFG_E_HEADER; for (size_t i = 0; i < len; ++i) if (l[i] != h[i]) return BOOTCFG_E_HEADER; continue; }
        size_t sp = 0; while (sp < len && l[sp] != ' ') ++sp;
        if (sp == len) return BOOTCFG_E_SYNTAX;
        const char *v = l + sp + 1; size_t vl = len - sp - 1;
        #define KEY(k) key_is(l, sp, k, sizeof k - 1)
        if (KEY("active")) { if (c->active || vl != 1 || slot_index(v[0]) < 0) return BOOTCFG_E_VALUE; c->active = v[0]; }
        else if (KEY("trial")) { if (c->trial || vl != 1 || slot_index(v[0]) < 0) return BOOTCFG_E_VALUE; c->trial = v[0]; }
        else if (KEY("failed")) { if (c->failed || vl != 1 || slot_index(v[0]) < 0) return BOOTCFG_E_VALUE; c->failed = v[0]; }
        else if (KEY("tries")) { if (vl != 1 || v[0] < '0' || v[0] > '9') return BOOTCFG_E_VALUE; c->tries = (unsigned)(v[0] - '0'); }
        else if (KEY("hash")) {
            if (vl != 2 + 64 || v[1] != ' ' || slot_index(v[0]) < 0) return BOOTCFG_E_VALUE;
            int k = slot_index(v[0]); if (c->has_hash[k]) return BOOTCFG_E_VALUE;
            for (int i = 0; i < 32; ++i) { int a = hexv(v[2 + 2 * i]), b = hexv(v[3 + 2 * i]); if (a < 0 || b < 0) return BOOTCFG_E_VALUE; c->hash[k][i] = (uint8_t)(a * 16 + b); }
            c->has_hash[k] = 1;
        } else return BOOTCFG_E_SYNTAX;
        #undef KEY
    }
    if (line_no == 0) return BOOTCFG_E_HEADER;
    if (!c->active) return BOOTCFG_E_MISSING;
    if (c->trial == c->active) return BOOTCFG_E_VALUE;                         /* the trial slot is the other one */
    if (!c->trial && c->tries) c->tries = 0;                                    /* tries without a trial mean nothing */
    return BOOTCFG_OK;
}

size_t bootcfg_format(const caldera_bootcfg *c, char *out, size_t cap) {
    static const char hx[] = "0123456789abcdef"; size_t o = 0;
    #define PUT(s) do { for (const char *p_ = (s); *p_; ++p_) { if (o + 1 >= cap) return 0; out[o++] = *p_; } } while (0)
    #define PUTC(ch) do { if (o + 1 >= cap) return 0; out[o++] = (ch); } while (0)
    PUT("caldera-boot 1\n");
    PUT("active "); PUTC(c->active); PUTC('\n');
    if (c->trial) { PUT("trial "); PUTC(c->trial); PUTC('\n'); PUT("tries "); PUTC((char)('0' + (c->tries > 9 ? 9 : c->tries))); PUTC('\n'); }
    if (c->failed) { PUT("failed "); PUTC(c->failed); PUTC('\n'); }
    for (int k = 0; k < 2; ++k) if (c->has_hash[k]) { PUT("hash "); PUTC((char)('A' + k)); PUTC(' '); for (int i = 0; i < 32; ++i) { PUTC(hx[c->hash[k][i] >> 4]); PUTC(hx[c->hash[k][i] & 15]); } PUTC('\n'); }
    out[o] = 0;
    #undef PUT
    #undef PUTC
    return o;
}

bootcfg_choice bootcfg_choose(caldera_bootcfg *c) {
    bootcfg_choice r = { c->active, 0, 0 };
    if (c->trial) {
        if (c->tries > 0) { --c->tries; r.slot = c->trial; r.trial = 1; r.must_write = 1; }
        else { c->failed = c->trial; c->trial = 0; c->tries = 0; r.must_write = 1; }      /* the trial used up its boots without being confirmed */
    }
    return r;
}

char bootcfg_slot_failed(caldera_bootcfg *c, char slot) {
    if (c->trial && slot == c->trial) { c->failed = c->trial; c->trial = 0; c->tries = 0; return c->active; }
    if (slot == c->active && c->trial) return c->trial;                          /* the known-good slot is damaged: the staged one is the only hope */
    return 0;
}

int bootcfg_confirm(caldera_bootcfg *c, char slot) {
    if (!c->trial || slot != c->trial) return 0;
    c->active = c->trial; c->trial = 0; c->tries = 0; c->failed = 0;
    return 1;
}

int bootcfg_stage(caldera_bootcfg *c, char slot, const uint8_t hash[32], unsigned tries) {
    int k = slot_index(slot);
    if (k < 0 || slot == c->active || tries == 0 || tries > BOOTCFG_MAX_TRIES) return -1;
    c->trial = slot; c->tries = tries; c->failed = 0;
    c->has_hash[k] = hash != 0;
    if (hash) for (int i = 0; i < 32; ++i) c->hash[k][i] = hash[i];
    return 0;
}

const char *bootcfg_error(int code) {
    switch (code) { case BOOTCFG_OK: return "ok"; case BOOTCFG_E_SYNTAX: return "malformed line"; case BOOTCFG_E_HEADER: return "bad header";
    case BOOTCFG_E_VALUE: return "bad value"; case BOOTCFG_E_TOO_BIG: return "file too large"; case BOOTCFG_E_MISSING: return "no active slot"; default: return "error"; }
}
