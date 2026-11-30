#include "pci.h"
#include "mmu.h"

static UINT64 ecam, ecam_len;
static caldera_pci_dev found[32]; static unsigned nfound;

static volatile UINT32 *cfg(UINT8 bus, UINT8 dev, UINT8 fn, UINT32 off) {
    return (volatile UINT32 *)(UINTN)(ecam + ((UINT64)bus << 20) + ((UINT64)dev << 15) + ((UINT64)fn << 12) + (off & ~3u));
}
UINT32 caldera_pci_cfg_read(const caldera_pci_dev *d, UINT32 off) { return *cfg(d->bus, d->dev, d->fn, off); }
void caldera_pci_cfg_write(const caldera_pci_dev *d, UINT32 off, UINT32 v) { *cfg(d->bus, d->dev, d->fn, off) = v; }

int caldera_pci_init(UINT64 base, UINT64 len) {
    if (!caldera_mmu_map_device(base, len)) return 0;
    ecam = base; ecam_len = len; nfound = 0;
    UINT32 buses = (UINT32)(len >> 20); if (buses > 8) buses = 8;                          /* enough for a handful of devices on the root bus */
    for (UINT32 bus = 0; bus < buses; ++bus)
        for (UINT32 dev = 0; dev < 32; ++dev)
            for (UINT32 fn = 0; fn < 8; ++fn) {
                UINT32 id = *cfg((UINT8)bus, (UINT8)dev, (UINT8)fn, 0);
                if ((id & 0xFFFF) == 0xFFFF || id == 0) { if (fn == 0) break; continue; }
                if (nfound < sizeof found / sizeof found[0]) {
                    UINT32 cls = *cfg((UINT8)bus, (UINT8)dev, (UINT8)fn, 8);
                    found[nfound++] = (caldera_pci_dev){ (UINT8)bus, (UINT8)dev, (UINT8)fn, (UINT16)id, (UINT16)(id >> 16), (UINT8)(cls >> 24), (UINT8)(cls >> 16) };
                }
                if (fn == 0 && !((*cfg((UINT8)bus, (UINT8)dev, 0, 0xC) >> 16) & 0x80)) break;   /* single-function device */
            }
    return 1;
}
unsigned caldera_pci_count(void) { return nfound; }
int caldera_pci_get(unsigned i, caldera_pci_dev *out) { if (i >= nfound) return 0; *out = found[i]; return 1; }
int caldera_pci_find(UINT16 vendor, UINT16 device, unsigned index, caldera_pci_dev *out) {
    for (unsigned i = 0; i < nfound; ++i) if (found[i].vendor == vendor && found[i].device == device && index-- == 0) { *out = found[i]; return 1; }
    return 0;
}
UINT64 caldera_pci_bar(const caldera_pci_dev *d, unsigned n, UINT64 *size) {
    if (n > 5) return 0;
    UINT32 off = 0x10 + 4 * n, lo = caldera_pci_cfg_read(d, off);
    if (lo & 1) return 0;                                                                   /* I/O space */
    UINT64 addr = lo & ~0xFULL; int is64 = ((lo >> 1) & 3) == 2;
    if (is64 && n < 5) addr |= (UINT64)caldera_pci_cfg_read(d, off + 4) << 32;
    /* size: write all ones, read back, restore (memory decoding is briefly affected only for this BAR) */
    UINT32 cmd = caldera_pci_cfg_read(d, 4); caldera_pci_cfg_write(d, 4, cmd & ~2u);
    caldera_pci_cfg_write(d, off, 0xFFFFFFFFu); UINT32 szlo = caldera_pci_cfg_read(d, off); caldera_pci_cfg_write(d, off, lo);
    UINT64 mask = szlo & ~0xFULL;
    if (is64 && n < 5) { UINT32 hi = caldera_pci_cfg_read(d, off + 4); caldera_pci_cfg_write(d, off + 4, 0xFFFFFFFFu); UINT32 szhi = caldera_pci_cfg_read(d, off + 4); caldera_pci_cfg_write(d, off + 4, hi); mask |= (UINT64)szhi << 32; }
    else mask |= 0xFFFFFFFF00000000ULL;
    caldera_pci_cfg_write(d, 4, cmd);
    UINT64 sz = ~mask + 1; if (!addr || !sz) return 0;
    if (size) *size = sz;
    if (!caldera_mmu_map_device(addr, sz)) return 0;
    return addr;
}
UINT32 caldera_pci_cap_next(const caldera_pci_dev *d, UINT32 from, UINT8 id) {
    UINT32 off = from ? ((caldera_pci_cfg_read(d, from) >> 8) & 0xFF) : (caldera_pci_cfg_read(d, 0x34) & 0xFF);
    for (int guard = 0; off >= 0x40 && guard < 48; ++guard) {
        UINT32 hdr = caldera_pci_cfg_read(d, off);
        if ((hdr & 0xFF) == id) return off;
        off = (hdr >> 8) & 0xFF;
    }
    return 0;
}
void caldera_pci_enable(const caldera_pci_dev *d) { caldera_pci_cfg_write(d, 4, caldera_pci_cfg_read(d, 4) | 0x6u); }
