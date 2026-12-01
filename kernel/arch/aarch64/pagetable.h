#ifndef CALDERA_ARM64_PAGETABLE_H
#define CALDERA_ARM64_PAGETABLE_H
#include "../../../bootloader/uefi.h"

/* AArch64 stage-1 translation tables for a 4 KiB granule, TTBR0 only. Pure data-structure code:
 * tables are reached through physical==virtual pointers, so host tests can run it on heap memory.
 * Mappings are identity-style (the caller picks va and pa) at 2 MiB (block) or 4 KiB granularity.
 * Existing entries always win: a later map over an already-mapped or reserved page is skipped, so
 * callers map the most specific regions first. Single CPU, no locking, tables are never freed. */

#define CALDERA_PT_PAGE 4096ULL
#define CALDERA_PT_BLOCK (2ULL * 1024 * 1024)

/* Descriptor attribute bits (OR into a descriptor; the low two type bits and address are added by the mapper). */
#define CALDERA_PT_AP_RO (1ULL << 7)   /* AP[2]: read-only (at every level that can access the page) */
#define CALDERA_PT_AP_EL0 (1ULL << 6)  /* AP[1]: EL0 may access the page; kernel kinds never set it */
#define CALDERA_PT_AF (1ULL << 10)
#define CALDERA_PT_PXN (1ULL << 53)
#define CALDERA_PT_UXN (1ULL << 54)
#define CALDERA_PT_SW_HOLE (1ULL << 55) /* software marker on an invalid entry: reserved, never map */

typedef struct { UINT8 normal, device, normal_nc; } caldera_mair_index;
typedef enum {
    CALDERA_PT_KERNEL_RX,   /* kernel text: read, execute */
    CALDERA_PT_KERNEL_RO,   /* read-only data, never executable */
    CALDERA_PT_KERNEL_RW,   /* data, stacks, heap: never executable */
    CALDERA_PT_DEVICE,      /* MMIO: Device-nGnRE, never executable */
    CALDERA_PT_NORMAL_NC,   /* framebuffer: Normal non-cacheable, never executable */
    CALDERA_PT_USER_RX,     /* user text: EL0 read/execute, the kernel never executes it (PXN) */
    CALDERA_PT_USER_RO,     /* user read-only data, never executable */
    CALDERA_PT_USER_RW      /* user data and stack, never executable */
} caldera_pt_kind;

typedef UINT64 (*caldera_pt_alloc_fn)(void *ctx); /* returns a zeroed, page-aligned page or 0 */

typedef struct {
    UINT64 root;
    UINT32 start_level;   /* 0 or 1 */
    UINT32 root_entries;
    UINT64 tables;        /* table pages allocated, including the root */
    caldera_pt_alloc_fn alloc;
    void *ctx;
} caldera_pt;

/* Decode TCR_EL1 for TTBR0 with a 4 KiB granule and T0SZ 16..33. Returns 0 if unsupported
 * (other granule, walks disabled, or an unsupported size). */
int caldera_tcr_decode(UINT64 tcr, UINT32 *start_level, UINT32 *root_entries);
/* Find MAIR_EL1 attribute indices: Normal WB (0xFF), Device-nGnRE (0x04, else nGnRnE 0x00),
 * Normal non-cacheable (0x44, else falls back to Normal WB). Returns 0 if Normal or Device is missing. */
int caldera_mair_decode(UINT64 mair, caldera_mair_index *out);
UINT64 caldera_pt_attrs(caldera_pt_kind kind, const caldera_mair_index *mair);

int caldera_pt_init(caldera_pt *pt, UINT32 start_level, UINT32 root_entries, caldera_pt_alloc_fn alloc, void *ctx);
/* Map [va, va+size) to [pa, pa+size). All three must be page-aligned; size > 0. Returns 0 on bad
 * arguments, out-of-range va, overflow or table exhaustion (earlier pages of a failed call may remain). */
int caldera_pt_map(caldera_pt *pt, UINT64 va, UINT64 pa, UINT64 size, UINT64 attrs);
/* Mark [va, va+size) as a guard hole: unmapped, and later maps will not fill it. */
int caldera_pt_reserve(caldera_pt *pt, UINT64 va, UINT64 size);
/* Make dst a private copy of src for [va, va + 2 MiB): the root and every table on the path to va are
 * copied (so later maps there never touch src), everything else stays shared with src. The 2 MiB
 * window must be empty in src. Allocation goes through src's allocator callback replaced by alloc/ctx so
 * the caller can track the pages. Returns 0 on failure (dst unusable; pages already allocated are the
 * caller's to free). */
int caldera_pt_fork(const caldera_pt *src, caldera_pt *dst, caldera_pt_alloc_fn alloc, void *ctx, UINT64 va);
/* Clear the 4 KiB page mappings in [va, va+size) (page-aligned). Blocks, holes and unmapped pages are left alone; tables are kept. Returns how many pages were unmapped.
 * The caller must invalidate the TLB on real hardware. */
UINT64 caldera_pt_unmap(caldera_pt *pt, UINT64 va, UINT64 size);
/* Software walk for tests/diagnostics. Returns 1 if va is mapped, filling pa and attribute bits. */
int caldera_pt_translate(const caldera_pt *pt, UINT64 va, UINT64 *pa, UINT64 *attrs);
#endif
