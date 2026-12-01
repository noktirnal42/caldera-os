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

/* ---- the interrupt controller, serial port and timer ---- */
enum { K_GIC2 = 1, K_GIC3 = 2, K_PL011 = 4, K_TIMER = 8, K_V2M = 16, K_PSCI = 32, K_CPU = 64 };
static int compat_kinds(const uint8_t *v, size_t len) {
    int k = 0;
    static const char *const gic2[] = { "arm,cortex-a15-gic", "arm,cortex-a9-gic", "arm,cortex-a7-gic", "arm,gic-400", "arm,arm11mp-gic" };
    for (unsigned i = 0; i < sizeof gic2 / sizeof gic2[0]; ++i) if (list_has(v, len, gic2[i])) k |= K_GIC2;
    if (list_has(v, len, "arm,gic-v3")) k |= K_GIC3;
    if (list_has(v, len, "arm,pl011")) k |= K_PL011;
    if (list_has(v, len, "arm,gic-v2m-frame")) k |= K_V2M;
    if (list_has(v, len, "arm,psci") || list_has(v, len, "arm,psci-0.2") || list_has(v, len, "arm,psci-1.0")) k |= K_PSCI;
    if (list_has(v, len, "arm,armv8-timer") || list_has(v, len, "arm,armv7-timer")) k |= K_TIMER;
    return k;
}
int caldera_fdt_platform(const uint8_t *d, size_t max, caldera_platform *p) {
    uint8_t *z = (uint8_t *)p; for (unsigned i = 0; i < sizeof *p; ++i) z[i] = 0;
    if (!d || max < 40 || be32(d) != 0xd00dfeedu) return 0;
    uint32_t total = be32(d + 4), off_struct = be32(d + 8), off_str = be32(d + 12), size_str = be32(d + 32), size_struct = be32(d + 36);
    if (total > max || total < 40 || off_struct > total || size_struct > total - off_struct || off_str > total || size_str > total - off_str || (off_struct & 3)) return 0;
    const uint8_t *s = d + off_struct, *strs = d + off_str;
    size_t pos = 0, end = size_struct;
    unsigned depth = 0; uint32_t acells[MAXDEPTH + 1], scells[MAXDEPTH + 1]; int kind[MAXDEPTH + 1];
    unsigned nreg[MAXDEPTH + 1]; uint64_t reg_a[MAXDEPTH + 1][2], reg_s[MAXDEPTH + 1][2]; const uint8_t *irq[MAXDEPTH + 1]; size_t irq_len[MAXDEPTH + 1]; unsigned method[MAXDEPTH + 1];
    acells[0] = 2; scells[0] = 1; kind[0] = 0; nreg[0] = 0; irq[0] = 0; irq_len[0] = 0;
    while (pos + 4 <= end) {
        uint32_t tok = be32(s + pos); pos += 4;
        if (tok == T_BEGIN) {
            size_t n = 0; while (pos + n < end && s[pos + n]) ++n;
            if (pos + n >= end) break;
            pos = (pos + n + 1 + 3) & ~(size_t)3;
            if (depth + 1 > MAXDEPTH) break;
            ++depth; acells[depth] = acells[depth - 1]; scells[depth] = scells[depth - 1]; kind[depth] = 0; nreg[depth] = 0; irq[depth] = 0; irq_len[depth] = 0; method[depth] = 0;
        } else if (tok == T_END) {
            if (depth == 0) break;
            int k = kind[depth];
            if ((k & K_PSCI) && method[depth] && !p->psci) p->psci = method[depth];
            if ((k & K_CPU) && nreg[depth] >= 1 && p->ncpu < PLAT_MAX_CPUS) p->cpu_mpidr[p->ncpu++] = reg_a[depth][0];
            if ((k & K_GIC2) && !(p->have & PLAT_GIC) && nreg[depth] >= 2) { p->have |= PLAT_GIC; p->gic_version = 2; p->gicd_base = reg_a[depth][0]; p->gicc_base = reg_a[depth][1]; }
            else if ((k & K_GIC3) && !(p->have & PLAT_GIC) && nreg[depth] >= 2) { p->have |= PLAT_GIC; p->gic_version = 3; p->gicd_base = reg_a[depth][0]; p->gicr_base = reg_a[depth][1]; p->gicr_size = reg_s[depth][1]; }
            if ((k & K_V2M) && !(p->have & PLAT_MSI) && nreg[depth] >= 1) { p->have |= PLAT_MSI; p->msi_base = reg_a[depth][0]; }
            if ((k & K_PL011) && !(p->have & PLAT_UART) && nreg[depth] >= 1) {
                p->have |= PLAT_UART; p->uart_kind = PLAT_UART_PL011; p->uart_base = reg_a[depth][0];
                if (irq[depth] && irq_len[depth] >= 12 && be32(irq[depth]) == 0 && be32(irq[depth] + 4) < 988) p->uart_intid = 32 + be32(irq[depth] + 4);   /* type 0 = SPI: interrupt number 32 + n */
            }
            if ((k & K_TIMER) && !(p->have & PLAT_TIMER) && irq[depth] && irq_len[depth] >= 24) {      /* four (type, number, flags) entries: secure phys, non-secure phys, virtual, hypervisor */
                uint32_t type = be32(irq[depth] + 12), num = be32(irq[depth] + 16);
                if (type == 1 && num < 16) { p->have |= PLAT_TIMER; p->timer_intid = 16 + num; }       /* type 1 = PPI: interrupt number 16 + n */
            }
            --depth;
        } else if (tok == T_PROP) {
            if (pos + 8 > end) break;
            uint32_t len = be32(s + pos), nameoff = be32(s + pos + 4); pos += 8;
            if (len > end - pos || nameoff >= size_str) break;
            const uint8_t *val = s + pos; pos = (pos + len + 3) & ~(size_t)3;
            const uint8_t *name = strs + nameoff; size_t nmax = size_str - nameoff;
            if (str_eq(name, nmax, "#address-cells") && len == 4) acells[depth] = be32(val);
            else if (str_eq(name, nmax, "#size-cells") && len == 4) scells[depth] = be32(val);
            else if (str_eq(name, nmax, "compatible")) kind[depth] |= compat_kinds(val, len);
            else if (str_eq(name, nmax, "interrupts")) { irq[depth] = val; irq_len[depth] = len; }
            else if (str_eq(name, nmax, "method")) { if (str_eq(val, len, "hvc")) method[depth] = PLAT_PSCI_HVC; else if (str_eq(val, len, "smc")) method[depth] = PLAT_PSCI_SMC; }
            else if (str_eq(name, nmax, "device_type")) { if (str_eq(val, len, "cpu")) kind[depth] |= K_CPU; }
            else if (str_eq(name, nmax, "reg") && depth) {
                unsigned pa = acells[depth - 1], ps = scells[depth - 1];                              /* the cells that apply to a node's reg are its PARENT's */
                if (pa >= 1 && pa <= 2 && ps == 0) { reg_a[depth][0] = cells(val, pa); if (len >= 4u * pa) nreg[depth] = 1; }          /* cpu nodes: an address and no size */
                else if (pa >= 1 && pa <= 2 && ps >= 1 && ps <= 2) {
                    unsigned stride = 4u * (pa + ps), n = 0;
                    while (n < 2 && len >= (n + 1) * stride) { reg_a[depth][n] = cells(val + n * stride, pa); reg_s[depth][n] = cells(val + n * stride + 4 * pa, ps); ++n; }
                    nreg[depth] = n;
                }
            }
        } else if (tok == T_NOP) { }
        else break;                                                                                   /* FDT_END or garbage */
    }
    if (p->psci && p->ncpu) p->have |= PLAT_SMP; else p->ncpu = 0;
    return (int)p->have;
}
