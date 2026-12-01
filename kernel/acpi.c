#include "acpi.h"
static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }
static int sum_ok(const uint8_t *p, uint32_t n) { uint8_t s = 0; for (uint32_t i = 0; i < n; ++i) s = (uint8_t)(s + p[i]); return s == 0; }
static int sig(const uint8_t *p, const char *s) { for (int i = 0; s[i]; ++i) if (p[i] != (uint8_t)s[i]) return 0; return 1; }

int caldera_acpi_find_ecam(uint64_t rsdp, caldera_acpi_read rd, void *ctx, uint64_t *base, uint64_t *size) {
    const uint8_t *r = rd(ctx, rsdp, 36);
    if (!r || !sig(r, "RSD PTR ") || r[15] < 2 || !sum_ok(r, 20)) return 0;                    /* revision 2+ has the 64-bit XSDT address and an extended checksum */
    uint32_t rlen = le32(r + 20); if (rlen < 36 || rlen > 4096) return 0;
    r = rd(ctx, rsdp, rlen); if (!r || !sum_ok(r, rlen)) return 0;
    uint64_t xsdt = le64(r + 24);
    const uint8_t *x = rd(ctx, xsdt, 36);
    if (!x || !sig(x, "XSDT")) return 0;
    uint32_t xlen = le32(x + 4); if (xlen < 36 || xlen > (1u << 20)) return 0;
    x = rd(ctx, xsdt, xlen); if (!x || !sum_ok(x, xlen)) return 0;
    for (uint32_t off = 36; off + 8 <= xlen; off += 8) {
        uint64_t t = le64(x + off);
        const uint8_t *h = rd(ctx, t, 36);
        if (!h || !sig(h, "MCFG")) continue;
        uint32_t tlen = le32(h + 4); if (tlen < 44 + 16 || tlen > (1u << 16)) continue;
        h = rd(ctx, t, tlen); if (!h || !sum_ok(h, tlen)) continue;
        for (uint32_t e = 44; e + 16 <= tlen; e += 16) {
            uint16_t seg = (uint16_t)(h[e + 8] | h[e + 9] << 8); uint8_t sb = h[e + 10], eb = h[e + 11];
            if (seg == 0 && eb >= sb) { *base = le64(h + e); *size = (uint64_t)(eb - sb + 1) << 20; return 1; }
        }
    }
    return 0;
}
