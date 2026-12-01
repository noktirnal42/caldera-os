#include "fdt.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
enum { T_BEGIN = 1, T_END = 2, T_PROP = 3, T_NOP = 4, T_FDT_END = 9 };
#define MAXDEPTH 16

static int str_eq(const uint8_t *a, size_t n, const char *b) { size_t i = 0; for (; b[i]; ++i) if (i >= n || a[i] != (uint8_t)b[i]) return 0; return i < n ? a[i] == 0 : 1; }
/* does a NUL-separated string list contain `want`? */
static int list_has(const uint8_t *p, size_t len, const char *want) {
    size_t i = 0;
    while (i < len) { size_t j = i; while (j < len && p[j]) ++j; if (j < len && str_eq(p + i, j - i + 1, want)) return 1; i = j + 1; }
    return 0;
}
static uint64_t cells(const uint8_t *p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v = v << 32 | be32(p + 4 * i); return v; }

int caldera_fdt_find_ecam(const uint8_t *d, size_t max, uint64_t *base, uint64_t *size) {
    if (!d || max < 40 || be32(d) != 0xd00dfeedu) return 0;
    uint32_t total = be32(d + 4), off_struct = be32(d + 8), off_str = be32(d + 12), size_str = be32(d + 32), size_struct = be32(d + 36);
    if (total > max || total < 40 || off_struct > total || size_struct > total - off_struct || off_str > total || size_str > total - off_str || (off_struct & 3)) return 0;
    const uint8_t *s = d + off_struct, *strs = d + off_str;
    size_t pos = 0, end = size_struct;
    unsigned depth = 0; uint32_t acells[MAXDEPTH + 1], scells[MAXDEPTH + 1]; int match[MAXDEPTH + 1];
    int have_reg[MAXDEPTH + 1]; uint64_t reg_a[MAXDEPTH + 1], reg_s[MAXDEPTH + 1];
    acells[0] = 2; scells[0] = 1; match[0] = 0; have_reg[0] = 0;                                  /* the defaults when a tree says nothing */
    while (pos + 4 <= end) {
        uint32_t tok = be32(s + pos); pos += 4;
        if (tok == T_BEGIN) {
            size_t n = 0; while (pos + n < end && s[pos + n]) ++n;
            if (pos + n >= end) return 0;
            pos = (pos + n + 1 + 3) & ~(size_t)3;
            if (depth + 1 > MAXDEPTH) return 0;
            ++depth; acells[depth] = acells[depth - 1]; scells[depth] = scells[depth - 1]; match[depth] = 0; have_reg[depth] = 0;     /* cells are inherited from the parent */
        } else if (tok == T_END) {
            if (depth == 0) return 0;
            if (match[depth] && have_reg[depth]) { *base = reg_a[depth]; *size = reg_s[depth]; return 1; }
            --depth;
        } else if (tok == T_PROP) {
            if (pos + 8 > end) return 0;
            uint32_t len = be32(s + pos), nameoff = be32(s + pos + 4); pos += 8;
            if (len > end - pos || nameoff >= size_str) return 0;
            const uint8_t *val = s + pos; pos = (pos + len + 3) & ~(size_t)3;
            const uint8_t *name = strs + nameoff; size_t nmax = size_str - nameoff;
            if (str_eq(name, nmax, "#address-cells") && len == 4) acells[depth] = be32(val);
            else if (str_eq(name, nmax, "#size-cells") && len == 4) scells[depth] = be32(val);
            else if (str_eq(name, nmax, "compatible")) { if (list_has(val, len, "pci-host-ecam-generic")) match[depth] = 1; }
            else if (str_eq(name, nmax, "reg")) {
                /* the cells that apply to a node's reg are its PARENT's */
                unsigned pa = depth ? acells[depth - 1] : 2, ps = depth ? scells[depth - 1] : 1;
                if (depth && pa >= 1 && pa <= 2 && ps >= 1 && ps <= 2 && len >= 4u * (pa + ps)) { reg_a[depth] = cells(val, pa); reg_s[depth] = cells(val + 4 * pa, ps); have_reg[depth] = 1; }
            }
        } else if (tok == T_NOP) { }
        else if (tok == T_FDT_END) break;
        else return 0;
    }
    return 0;
}
