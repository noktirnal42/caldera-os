#include "update_manifest.h"

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int hexval(char c) { return is_digit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1; }
static size_t slen(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
static int starts(const char *s, const char *p) { while (*p) if (*s++ != *p++) return 0; return 1; }

const char *caldera_manifest_error(int code) {
    switch (code) {
    case MANIFEST_OK: return "ok"; case MANIFEST_E_TOO_BIG: return "manifest too large"; case MANIFEST_E_HEADER: return "not a caldera manifest (version 1)";
    case MANIFEST_E_SYNTAX: return "malformed line"; case MANIFEST_E_PATH: return "a file path is not allowed"; case MANIFEST_E_DUPLICATE: return "a path is listed twice";
    case MANIFEST_E_TOO_MANY: return "too many files"; case MANIFEST_E_MISSING: return "a required field is missing"; case MANIFEST_E_NUMBER: return "bad number";
    case MANIFEST_E_HEX: return "bad hexadecimal digest"; default: return "unknown error";
    }
}

int caldera_manifest_path_ok(const char *p) {
    size_t n = slen(p);
    if (n < 6 || n >= CALDERA_MANIFEST_PATH_MAX) return 0;
    if (!starts(p, "/BIN/") && !starts(p, "/ETC/")) return 0;
    size_t comp = 0;                                                      /* length of the current component */
    for (size_t i = 1; i <= n; ++i) {
        char c = p[i];
        if (c == '/' || c == 0) {
            if (comp == 0) return 0;                                      /* "//" or a trailing slash */
            if (comp == 1 && p[i - 1] == '.') return 0;
            if (comp == 2 && p[i - 1] == '.' && p[i - 2] == '.') return 0;
            comp = 0;
            continue;
        }
        if (!(is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '_' || c == '-')) return 0;
        ++comp;
    }
    return 1;
}

static int parse_u64(const char *s, size_t n, uint64_t *out) {
    if (n == 0 || n > 18) return 0;                                       /* at most 18 digits: no overflow, and plenty for a serial or a size */
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) { if (!is_digit(s[i])) return 0; v = v * 10 + (uint64_t)(s[i] - '0'); }
    *out = v;
    return 1;
}
static int parse_hex(const char *s, size_t n, uint8_t *out, size_t bytes) {
    if (n != bytes * 2) return 0;
    for (size_t i = 0; i < bytes; ++i) { int a = hexval(s[2 * i]), b = hexval(s[2 * i + 1]); if (a < 0 || b < 0) return 0; out[i] = (uint8_t)(a * 16 + b); }
    return 1;
}
static int simple_word(const char *s, size_t n, char *out, size_t cap) {  /* [A-Za-z0-9._-]+ */
    if (n == 0 || n >= cap) return 0;
    for (size_t i = 0; i < n; ++i) { char c = s[i]; if (!(is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '_' || c == '-')) return 0; out[i] = c; }
    out[n] = 0;
    return 1;
}

int caldera_manifest_parse(const char *text, size_t length, caldera_manifest *m) {
    if (!text || !m) return MANIFEST_E_SYNTAX;
    for (size_t i = 0; i < sizeof *m; ++i) ((char *)m)[i] = 0;
    if (length > CALDERA_MANIFEST_MAX_BYTES) return MANIFEST_E_TOO_BIG;
    int have_channel = 0, have_serial = 0, have_version = 0, line_no = 0;
    size_t pos = 0;
    while (pos < length) {
        size_t start = pos, end = pos;
        while (end < length && text[end] != '\n') ++end;
        if (end == length) return MANIFEST_E_SYNTAX;                      /* every line, including the last, ends with a newline: a cut-off file is rejected */
        size_t n = end - start;
        const char *l = text + start;
        pos = end + 1;
        if (n && l[n - 1] == '\r') --n;
        for (size_t i = 0; i < n; ++i) if ((unsigned char)l[i] < 0x20 || (unsigned char)l[i] > 0x7E) return MANIFEST_E_SYNTAX;
        if (m->has_signature) return MANIFEST_E_SYNTAX;                   /* nothing may follow the signature */
        if (n == 0) continue;
        if (line_no++ == 0) { if (n != 18 || !starts(l, "caldera-manifest 1")) return MANIFEST_E_HEADER; continue; }
        size_t sp = 0; while (sp < n && l[sp] != ' ') ++sp;
        if (sp == n) return MANIFEST_E_SYNTAX;
        const char *key = l, *val = l + sp + 1; size_t vn = n - sp - 1;
        if (sp == 7 && starts(key, "channel")) { if (have_channel || !simple_word(val, vn, m->channel, sizeof m->channel)) return MANIFEST_E_SYNTAX; have_channel = 1; }
        else if (sp == 6 && starts(key, "serial")) { if (have_serial || !parse_u64(val, vn, &m->serial)) return MANIFEST_E_NUMBER; have_serial = 1; }
        else if (sp == 7 && starts(key, "version")) { if (have_version || !simple_word(val, vn, m->version, sizeof m->version)) return MANIFEST_E_SYNTAX; have_version = 1; }
        else if (sp == 4 && starts(key, "file")) {
            if (m->count >= CALDERA_MANIFEST_MAX_FILES) return MANIFEST_E_TOO_MANY;
            size_t a = 0; while (a < vn && val[a] != ' ') ++a;
            size_t b = a + 1; while (b < vn && val[b] != ' ') ++b;
            if (a == vn || b >= vn) return MANIFEST_E_SYNTAX;
            caldera_manifest_file *f = &m->files[m->count];
            if (a >= CALDERA_MANIFEST_PATH_MAX) return MANIFEST_E_PATH;
            for (size_t i = 0; i < a; ++i) f->path[i] = val[i];
            f->path[a] = 0;
            if (!caldera_manifest_path_ok(f->path)) return MANIFEST_E_PATH;
            if (!parse_u64(val + a + 1, b - a - 1, &f->size)) return MANIFEST_E_NUMBER;
            if (!parse_hex(val + b + 1, vn - b - 1, f->sha256, 32)) return MANIFEST_E_HEX;
            for (unsigned i = 0; i < m->count; ++i) { const char *x = m->files[i].path, *y = f->path; size_t k = 0; while (x[k] && x[k] == y[k]) ++k; if (!x[k] && !y[k]) return MANIFEST_E_DUPLICATE; }
            ++m->count;
        }
        else if (sp == 6 && starts(key, "kernel")) {
            if (m->has_kernel) return MANIFEST_E_DUPLICATE;
            size_t a = 0; while (a < vn && val[a] != ' ') ++a;
            if (a == vn) return MANIFEST_E_SYNTAX;
            if (!parse_u64(val, a, &m->kernel_size) || m->kernel_size < 64 || m->kernel_size > 0x80000u) return MANIFEST_E_NUMBER;
            if (!parse_hex(val + a + 1, vn - a - 1, m->kernel_sha256, 32)) return MANIFEST_E_HEX;
            m->has_kernel = 1;
        }
        else if (sp == 6 && starts(key, "loader")) {
            if (m->has_loader) return MANIFEST_E_DUPLICATE;
            size_t a = 0; while (a < vn && val[a] != ' ') ++a;
            if (a == vn) return MANIFEST_E_SYNTAX;
            if (!parse_u64(val, a, &m->loader_size) || m->loader_size < 512 || m->loader_size > 0x100000u) return MANIFEST_E_NUMBER;
            if (!parse_hex(val + a + 1, vn - a - 1, m->loader_sha256, 32)) return MANIFEST_E_HEX;
            m->has_loader = 1;
        }
        else if (sp == 5 && starts(key, "trust")) { if (m->ntrust >= CALDERA_MANIFEST_MAX_KEYS) return MANIFEST_E_TOO_MANY; if (!parse_hex(val, vn, m->trust[m->ntrust], 32)) return MANIFEST_E_HEX; ++m->ntrust; }
        else if (sp == 6 && starts(key, "revoke")) { if (m->nrevoke >= CALDERA_MANIFEST_MAX_KEYS) return MANIFEST_E_TOO_MANY; if (!parse_hex(val, vn, m->revoke[m->nrevoke], 32)) return MANIFEST_E_HEX; ++m->nrevoke; }
        else if (sp == 3 && starts(key, "sig")) { if (!parse_hex(val, vn, m->signature, 64)) return MANIFEST_E_HEX; m->has_signature = 1; m->signed_length = start; }
        else return MANIFEST_E_SYNTAX;
    }
    if (line_no == 0) return MANIFEST_E_HEADER;
    if (!have_channel || !have_serial || !have_version) return MANIFEST_E_MISSING;
    return MANIFEST_OK;
}
