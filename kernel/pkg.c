#include "pkg.h"
static int ci_eq(const char *a, const char *b) { for (;; ++a, ++b) { char x = *a, y = *b; if (x >= 'a' && x <= 'z') x = (char)(x - 32); if (y >= 'a' && y <= 'z') y = (char)(y - 32); if (x != y) return 0; if (!x) return 1; } }
static size_t slen(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
int pkg_valid_name(const char *s) { size_t n = slen(s); if (n < 1 || n > 8) return 0; for (size_t i = 0; i < n; ++i) { char c = s[i]; if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return 0; } return 1; }
int pkg_valid_path(const char *s) {
    size_t n = slen(s); if (n < 1 || n > 40) return 0;
    int comps = 0; size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i < n && s[i] != '/') { char c = s[i]; if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-')) return 0; continue; }
        size_t len = i - start; if (len < 1 || len > 12 || s[start] == '.') return 0;
        if (++comps > 3) return 0; start = i + 1;
    }
    return 1;
}
static int same(const char *a, const char *b, size_t n) { for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return 0; return 1; }
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
/* One line at a time: the text up to '\n' (every line must end with one). Returns the length without the newline, or -1. */
static long next_line(const char *t, size_t n, size_t *pos) { size_t i = *pos; while (i < n && t[i] != '\n') ++i; if (i >= n) return -1; long len = (long)(i - *pos); *pos = i + 1; return len; }
static int starts(const char *line, long len, const char *key) { size_t k = slen(key); return (size_t)len > k && line[k] == ' ' && same(line, key, k); }
int pkg_parse(const char *t, size_t n, pkg_manifest *m) {
    unsigned char *z = (unsigned char *)m; for (size_t i = 0; i < sizeof *m; ++i) z[i] = 0;
    if (n == 0 || n > PKG_MAX_MANIFEST) return PKG_E_SYNTAX;
    for (size_t i = 0; i < n; ++i) { unsigned char c = (unsigned char)t[i]; if (c != '\n' && (c < 0x20 || c > 0x7E)) return PKG_E_SYNTAX; }
    size_t pos = 0; const char *line; long len;
    line = t + pos; len = next_line(t, n, &pos);
    if (len != 17 || !same(line, "caldera-package 1", 17)) return PKG_E_SYNTAX;
    line = t + pos; len = next_line(t, n, &pos);
    if (len < 0 || !starts(line, len, "name")) return PKG_E_SYNTAX;
    { char nm[40]; size_t l = (size_t)len - 5; if (l >= sizeof nm) return PKG_E_NAME; for (size_t i = 0; i < l; ++i) nm[i] = line[5 + i]; nm[l] = 0; if (!pkg_valid_name(nm)) return PKG_E_NAME; for (size_t i = 0; i <= l; ++i) m->name[i] = nm[i]; }
    line = t + pos; len = next_line(t, n, &pos);
    if (len < 0 || !starts(line, len, "version")) return PKG_E_SYNTAX;
    { size_t l = (size_t)len - 8; if (l < 1 || l > 10 || line[8] == '0') return PKG_E_VERSION; uint64_t v = 0; for (size_t i = 0; i < l; ++i) { char c = line[8 + i]; if (c < '0' || c > '9') return PKG_E_VERSION; v = v * 10 + (uint64_t)(c - '0'); } if (v < 1 || v > 2147483647u) return PKG_E_VERSION; m->version = (uint32_t)v; }
    line = t + pos; size_t save = pos; len = next_line(t, n, &pos);
    if (len >= 0 && starts(line, len, "caps")) {
        static const struct { const char *name; uint32_t bit; } caps[] = { { "debug", 1 }, { "spawn", 2 }, { "net", 4 }, { "time", 16 }, { "gui", 32 }, { "screen", 128 } };
        size_t i = 5, end = (size_t)len; uint32_t seen = 0; if (i >= end) return PKG_E_CAPS;
        while (i < end) {
            size_t j = i; while (j < end && line[j] != ',') ++j;
            int found = 0; for (unsigned c = 0; c < 6; ++c) { size_t k = slen(caps[c].name); if (k == j - i && same(line + i, caps[c].name, k)) { if (seen & caps[c].bit) return PKG_E_CAPS; seen |= caps[c].bit; found = 1; } }
            if (!found) return PKG_E_CAPS;
            if (j == end) break;
            i = j + 1; if (i == end) return PKG_E_CAPS;                                                  /* a trailing comma */
        }
        m->caps = seen;
    } else pos = save;
    while (pos < n) {
        line = t + pos; len = next_line(t, n, &pos);
        if (len < 0 || !starts(line, len, "file")) return PKG_E_SYNTAX;
        if (m->nfiles >= PKG_MAX_FILES) return PKG_E_TOOMANY;
        size_t i = 5, end = (size_t)len, j = i; while (j < end && line[j] != ' ') ++j;
        if (j - i >= PKG_PATH) return PKG_E_PATH;
        pkg_file *f = &m->f[m->nfiles]; for (size_t k = 0; k < j - i; ++k) f->path[k] = line[i + k]; f->path[j - i] = 0;
        if (!pkg_valid_path(f->path)) return PKG_E_PATH;
        if (j >= end) return PKG_E_SIZE;                                                                 /* a path with nothing after it: the size is what is missing */
        size_t s0 = j + 1, s1 = s0; while (s1 < end && line[s1] != ' ') ++s1;
        if (s1 == s0 || s1 - s0 > 7) return PKG_E_SIZE;
        if (line[s0] == '0' && s1 - s0 > 1) return PKG_E_SIZE;
        uint32_t size = 0; for (size_t k = s0; k < s1; ++k) { char c = line[k]; if (c < '0' || c > '9') return PKG_E_SIZE; size = size * 10 + (uint32_t)(c - '0'); }
        if (size > PKG_MAX_FILE) return PKG_E_SIZE;
        if (s1 >= end) return PKG_E_SYNTAX;                                                              /* a size with no hash after it */
        size_t h0 = s1 + 1; if (end - h0 != 64) return PKG_E_SYNTAX;
        for (unsigned b = 0; b < 32; ++b) { int hi = hexv(line[h0 + 2 * b]), lo = hexv(line[h0 + 2 * b + 1]); if (hi < 0 || lo < 0) return PKG_E_SYNTAX; f->sha[b] = (uint8_t)(hi << 4 | lo); }
        f->size = size;
        for (unsigned k = 0; k < m->nfiles; ++k) if (ci_eq(m->f[k].path, f->path)) return PKG_E_DUP;
        m->total += size; if (m->total > PKG_MAX_TOTAL) return PKG_E_SIZE;
        ++m->nfiles;
    }
    return m->nfiles ? PKG_OK : PKG_E_EMPTY;
}
int pkg_archive_header(const uint8_t *b, size_t n, uint32_t *mlen) {
    if (n < 8 || b[0] != 'C' || b[1] != 'A' || b[2] != 'P' || b[3] != 'P') return PKG_E_ARCHIVE;
    uint32_t l = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    if (l < 1 || l > PKG_MAX_MANIFEST) return PKG_E_ARCHIVE;
    *mlen = l; return PKG_OK;
}
