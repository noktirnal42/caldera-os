#include "mmu.h"
#include "memory.h"
#include "pagetable.h"
#include "../../lock.h"

/* QEMU virt MMIO windows this kernel touches; a platform description should replace these. */
#define VIRT_GIC_BASE 0x08000000ULL
#define VIRT_GIC_SIZE 0x00020000ULL   /* GICD at +0, GICC at +0x10000 */
#define VIRT_VIRTIO_BASE 0x0a000000ULL /* 32 virtio-mmio transports of 0x200 bytes */
#define VIRT_VIRTIO_SIZE 0x00004000ULL
#define VIRT_UART_BASE 0x09000000ULL
#define VIRT_UART_SIZE 0x00001000ULL

static caldera_pt kernel_pt;
static caldera_mair_index kernel_mair;
static UINT64 active_root;

static UINT64 pmm_page(void *ctx) { return caldera_pmm_alloc((caldera_pmm *)ctx); }

const char *caldera_mmu_status_name(caldera_mmu_status s) {
    switch (s) {
    case CALDERA_MMU_OK: return "ok";
    case CALDERA_MMU_ERR_ARGS: return "bad arguments";
    case CALDERA_MMU_ERR_MMU_OFF: return "firmware left MMU off";
    case CALDERA_MMU_ERR_TCR: return "unsupported TCR_EL1";
    case CALDERA_MMU_ERR_MAIR: return "unsupported MAIR_EL1";
    case CALDERA_MMU_ERR_ROOT: return "no root table page";
    case CALDERA_MMU_ERR_MAP: return "mapping failed";
    }
    return "unknown";
}

static int is_ram_type(UINT32 type) { return type >= 1 && type <= 7; } /* loader, boot/runtime services, conventional */

caldera_mmu_status caldera_mmu_install(caldera_pmm *pmm, const CALDERA_HANDOFF *h, caldera_mmu_report *report) {
    if (!pmm || !h || !h->MemoryMap || !h->MemoryDescriptorSize || !report) return CALDERA_MMU_ERR_ARGS;
    UINT64 sctlr, tcr, mair;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    __asm__ volatile("mrs %0, tcr_el1" : "=r"(tcr));
    __asm__ volatile("mrs %0, mair_el1" : "=r"(mair));
    if (!(sctlr & 1)) return CALDERA_MMU_ERR_MMU_OFF;
    UINT32 start_level, entries;
    if (!caldera_tcr_decode(tcr, &start_level, &entries)) return CALDERA_MMU_ERR_TCR;
    caldera_mair_index mi;
    if (!caldera_mair_decode(mair, &mi)) return CALDERA_MMU_ERR_MAIR;
    if (!caldera_pt_init(&kernel_pt, start_level, entries, pmm_page, pmm)) return CALDERA_MMU_ERR_ROOT;
    kernel_mair = mi;
    caldera_pt *pt = &kernel_pt;
    const UINT64 RX = caldera_pt_attrs(CALDERA_PT_KERNEL_RX, &mi), RO = caldera_pt_attrs(CALDERA_PT_KERNEL_RO, &mi),
                 RW = caldera_pt_attrs(CALDERA_PT_KERNEL_RW, &mi), DEV = caldera_pt_attrs(CALDERA_PT_DEVICE, &mi),
                 NC = caldera_pt_attrs(CALDERA_PT_NORMAL_NC, &mi);
    const UINT64 text = (UINT64)(UINTN)__caldera_text_start, text_end = (UINT64)(UINTN)__caldera_text_end,
                 ro_end = (UINT64)(UINTN)__caldera_rodata_end, image_end = (UINT64)(UINTN)__caldera_image_end;
    if (image_end + CALDERA_PT_PAGE >= CALDERA_BOOT_STACK_TOP || (text & 4095) || text_end <= text) return CALDERA_MMU_ERR_ARGS;

    /* Most specific first: existing entries win. Kernel image by section, guard page, boot stack. */
    int ok = caldera_pt_map(pt, text, text, text_end - text, RX) &&
             (ro_end == text_end || caldera_pt_map(pt, text_end, text_end, ro_end - text_end, RO)) &&
             caldera_pt_map(pt, ro_end, ro_end, image_end - ro_end, RW) &&
             caldera_pt_reserve(pt, image_end, CALDERA_PT_PAGE) &&
             caldera_pt_map(pt, image_end + CALDERA_PT_PAGE, image_end + CALDERA_PT_PAGE,
                            CALDERA_BOOT_STACK_TOP - image_end - CALDERA_PT_PAGE, RW) &&
             caldera_pt_map(pt, VIRT_GIC_BASE, VIRT_GIC_BASE, VIRT_GIC_SIZE, DEV) &&
             caldera_pt_map(pt, VIRT_UART_BASE, VIRT_UART_BASE, VIRT_UART_SIZE, DEV) &&
             caldera_pt_map(pt, VIRT_VIRTIO_BASE, VIRT_VIRTIO_BASE, VIRT_VIRTIO_SIZE, DEV);
    if (!ok) return CALDERA_MMU_ERR_MAP;

    if (h->FrameBufferBase && h->FrameBufferSize) {
        UINT64 fb = h->FrameBufferBase & ~(CALDERA_PT_PAGE - 1);
        UINT64 fb_end = (h->FrameBufferBase + h->FrameBufferSize + CALDERA_PT_PAGE - 1) & ~(CALDERA_PT_PAGE - 1);
        if (fb_end <= fb || !caldera_pt_map(pt, fb, fb, fb_end - fb, NC)) return CALDERA_MMU_ERR_MAP;
    }

    /* All other RAM known to UEFI: read/write, never executable. */
    report->ram_ranges = 0;
    UINT64 stride = h->MemoryDescriptorSize;
    if (stride < sizeof(memory_descriptor) || (stride & 7) || (h->MemoryMap & 7) || h->MemoryMapSize % stride) return CALDERA_MMU_ERR_ARGS;
    for (UINT64 off = 0; off < h->MemoryMapSize; off += stride) {
        const memory_descriptor *d = (const memory_descriptor *)(UINTN)(h->MemoryMap + off);
        if (!is_ram_type(d->type) || !d->pages || (d->physical_start & 4095) ||
            d->pages > (~0ULL - d->physical_start) / 4096) continue;
        if (!caldera_pt_map(pt, d->physical_start, d->physical_start, d->pages * 4096, RW)) return CALDERA_MMU_ERR_MAP;
        ++report->ram_ranges;
    }

    report->table_pages = pt->tables;
    report->ttbr0 = pt->root;
    /* Publish the tables, then swap. Firmware and kernel maps agree on the code we are running, so
     * execution continues across the switch; stale TLB entries are dropped right after. */
    __asm__ volatile("dsb ishst\n\tmsr ttbr0_el1, %0\n\tisb\n\ttlbi vmalle1\n\tdsb ish\n\tisb" :: "r"(pt->root) : "memory");
    active_root = pt->root;
    return CALDERA_MMU_OK;
}

int caldera_mmu_map_device(UINT64 base, UINT64 size) {
    if (!active_root || !size || base + size < base) return 0;
    UINT64 a = base & ~(CALDERA_PT_PAGE - 1), b = (base + size + CALDERA_PT_PAGE - 1) & ~(CALDERA_PT_PAGE - 1);
    if (!caldera_pt_map(&kernel_pt, a, a, b - a, caldera_pt_attrs(CALDERA_PT_DEVICE, &kernel_mair))) return 0;
    __asm__ volatile("dsb ishst\n\ttlbi vmalle1\n\tdsb ish\n\tisb" ::: "memory");
    return 1;
}

const void *caldera_mmu_kernel_pt(void) { return kernel_pt.root && active_root ? &kernel_pt : 0; }
const void *caldera_mmu_mair(void) { return active_root ? &kernel_mair : 0; }

void caldera_mmu_activate(UINT64 root) {
    if (!active_root) return;                      /* still on firmware's tables */
    if (!root) root = kernel_pt.root;
    if (root == active_root) return;
    caldera_irq_flags flags = caldera_irq_save();  /* never interrupted halfway through the swap */
    __asm__ volatile("dsb ishst\n\tmsr ttbr0_el1, %0\n\tisb\n\ttlbi vmalle1\n\tdsb ish\n\tisb" :: "r"(root) : "memory");
    active_root = root;
    caldera_irq_restore(flags);
}
