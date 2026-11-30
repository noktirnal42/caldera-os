#ifndef CALDERA_ARM64_MMU_H
#define CALDERA_ARM64_MMU_H
#include "pmm.h"

typedef enum {
    CALDERA_MMU_OK = 0,
    CALDERA_MMU_ERR_ARGS,
    CALDERA_MMU_ERR_MMU_OFF,      /* firmware left the MMU disabled: enabling from scratch is unsupported */
    CALDERA_MMU_ERR_TCR,          /* inherited TCR_EL1 is not 4 KiB granule / supported T0SZ */
    CALDERA_MMU_ERR_MAIR,         /* inherited MAIR_EL1 lacks Normal-WB or Device attributes */
    CALDERA_MMU_ERR_ROOT,         /* page allocator could not supply the root table */
    CALDERA_MMU_ERR_MAP           /* a required mapping failed (out of table pages or bad range) */
} caldera_mmu_status;

typedef struct {
    UINT64 table_pages;
    UINT64 ram_ranges;            /* UEFI memory descriptors mapped as RAM */
    UINT64 ttbr0;
} caldera_mmu_report;

/* Build kernel-owned translation tables and switch TTBR0_EL1 to them. TCR_EL1 and MAIR_EL1 stay
 * as the firmware left them (checked first); on any error before the switch nothing changes and the
 * firmware tables remain active. Layout is the QEMU virt platform (see mmu.c). */
caldera_mmu_status caldera_mmu_install(caldera_pmm *pmm, const CALDERA_HANDOFF *handoff, caldera_mmu_report *report);
const char *caldera_mmu_status_name(caldera_mmu_status status);
/* The kernel's own tree (0 before install) and the MAIR indices its attributes use; process trees fork from it. */
const void *caldera_mmu_kernel_pt(void);
const void *caldera_mmu_mair(void);
/* Make `root` the active TTBR0 tree (0 = the kernel's). Flushes the TLB only when the root changes. */
void caldera_mmu_activate(UINT64 root);

/* Map a device range (identity, Device-nGnRE) into the kernel tree after install; processes created afterwards inherit it. 0 on failure (or before install). */
int caldera_mmu_map_device(UINT64 base, UINT64 size);

/* Linker-provided image layout, page aligned. */
extern char __caldera_text_start[], __caldera_text_end[], __caldera_rodata_end[], __caldera_image_end[];
/* Top of the boot stack set in entry.S; the page at __caldera_image_end is an unmapped guard below it. */
#define CALDERA_BOOT_STACK_TOP 0x42140000ULL
#endif
