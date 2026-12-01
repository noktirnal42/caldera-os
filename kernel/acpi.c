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

/* ---- the interrupt controller, serial port and timer ---- */
static const uint8_t *load_xsdt(uint64_t rsdp, caldera_acpi_read rd, void *ctx, uint32_t *xlen) {
    const uint8_t *r = rd(ctx, rsdp, 36);
    if (!r || !sig(r, "RSD PTR ") || r[15] < 2 || !sum_ok(r, 20)) return 0;
    uint32_t rlen = le32(r + 20); if (rlen < 36 || rlen > 4096) return 0;
    r = rd(ctx, rsdp, rlen); if (!r || !sum_ok(r, rlen)) return 0;
    uint64_t xsdt = le64(r + 24);
    const uint8_t *x = rd(ctx, xsdt, 36);
    if (!x || !sig(x, "XSDT")) return 0;
    uint32_t l = le32(x + 4); if (l < 36 || l > (1u << 20)) return 0;
    x = rd(ctx, xsdt, l); if (!x || !sum_ok(x, l)) return 0;
    *xlen = l; return x;
}
/* the first table with this signature whose length is at least `min` and whose checksum is right; its bytes, or 0 */
static const uint8_t *find_table(const uint8_t *x, uint32_t xlen, caldera_acpi_read rd, void *ctx, const char *s, uint32_t min, uint32_t *tlen) {
    for (uint32_t off = 36; off + 8 <= xlen; off += 8) {
        uint64_t t = le64(x + off);
        const uint8_t *h = rd(ctx, t, 36);
        if (!h || !sig(h, s)) continue;
        uint32_t l = le32(h + 4); if (l < min || l > (1u << 20)) continue;
        h = rd(ctx, t, l); if (!h || !sum_ok(h, l)) continue;
        *tlen = l; return h;
    }
    return 0;
}
int caldera_acpi_platform(uint64_t rsdp, caldera_acpi_read rd, void *ctx, caldera_platform *p) {
    uint8_t *z = (uint8_t *)p; for (unsigned i = 0; i < sizeof *p; ++i) z[i] = 0;
    uint32_t xlen, tlen; const uint8_t *x = load_xsdt(rsdp, rd, ctx, &xlen); if (!x) return 0;
    const uint8_t *t = find_table(x, xlen, rd, ctx, "APIC", 44, &tlen);                                  /* the MADT: its interrupt controller structures follow the 44-byte header */
    if (t) {
        uint64_t gicc = 0, gicd = 0, gicr = 0, gicr_len = 0, msi = 0; uint32_t ver = 0; int have_d = 0;
        uint64_t cpus[PLAT_MAX_CPUS]; uint32_t ncpu = 0;
        for (uint32_t e = 44; e + 2 <= tlen; ) {
            uint8_t type = t[e], len = t[e + 1];
            if (len < 2 || e + len > tlen) break;                                                       /* a malformed entry ends the walk: what was read so far still stands */
            if (type == 0xB && len >= 80 && (le32(t + e + 12) & 1) && ncpu < PLAT_MAX_CPUS) { uint64_t m = le64(t + e + 68); cpus[ncpu++] = m & 0xFF00FFFFFFull; }       /* an enabled processor: its MPIDR affinity */
            if (type == 0xB && len >= 40 && !gicc) gicc = le64(t + e + 32);                             /* GICC: the CPU interface's physical base (the first processor's) */
            else if (type == 0xC && len >= 21 && !have_d) { gicd = le64(t + e + 8); ver = t[e + 20]; have_d = 1; }   /* GICD: distributor base and the GIC version */
            else if (type == 0xD && len >= 24 && !msi) msi = le64(t + e + 8);                                     /* GIC MSI frame: its physical base (the SPI range is read from the frame) */
            else if (type == 0xE && len >= 16 && !gicr) { gicr = le64(t + e + 4); gicr_len = le32(t + e + 12); }     /* GICR: the redistributor discovery range */
            e += len;
        }
        p->ncpu = ncpu; for (uint32_t i = 0; i < ncpu; ++i) p->cpu_mpidr[i] = cpus[i];
        uint32_t v = ver == 2 || ver == 3 ? ver : ver == 0 ? (gicr ? 3 : gicc ? 2 : 0) : 0;            /* 0 = unspecified: the structures present decide; 1 and 4 are not supported */
        if (have_d && gicd && ((v == 2 && gicc) || (v == 3 && gicr))) {                                  /* a usable pair: v2 needs the CPU interface, v3 the redistributors */
            if (msi && v == 2) { p->have |= PLAT_MSI; p->msi_base = msi; }                                  /* GICv2m only: a GICv3 takes MSIs through an ITS, which is not supported */
            p->have |= PLAT_GIC; p->gic_version = v; p->gicd_base = gicd; p->gicc_base = v == 2 ? gicc : 0; p->gicr_base = v == 3 ? gicr : 0; p->gicr_size = v == 3 ? gicr_len : 0;
        }
    }
    t = find_table(x, xlen, rd, ctx, "FACP", 132, &tlen);                                                /* the FADT: ARM boot architecture flags at 129 (bit 0: PSCI compliant, bit 1: PSCI is called with HVC, else SMC) */
    if (t && (t[129] & 1)) p->psci = (t[129] & 2) ? PLAT_PSCI_HVC : PLAT_PSCI_SMC;
    if (p->psci && p->ncpu) p->have |= PLAT_SMP; else { p->ncpu = 0; }
    t = find_table(x, xlen, rd, ctx, "SPCR", 52, &tlen);                                                /* the serial console: interface type at 36, a generic address structure at 40 */
    if (t && t[40] == 0 && le64(t + 44) != 0) {                                                         /* address space 0 = system memory */
        uint8_t kind = t[36];
        p->have |= PLAT_UART; p->uart_base = le64(t + 44); p->uart_kind = (kind == 0x03 || kind == 0x0E) ? PLAT_UART_PL011 : PLAT_UART_OTHER;
        if (tlen >= 58 && (t[52] & 8)) { uint32_t g = le32(t + 54); if (g >= 32 && g < 1020) p->uart_intid = g; }                 /* interrupt type bit 3 = a GIC interrupt (GSIV) */
    }
    t = find_table(x, xlen, rd, ctx, "GTDT", 60, &tlen);                                                /* the non-secure EL1 timer's GSIV is at offset 56 */
    if (t) { uint32_t g = le32(t + 56); if (g >= 16 && g < 1020) { p->have |= PLAT_TIMER; p->timer_intid = g; } }
    return (int)p->have;
}
