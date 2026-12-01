#include "../../../bootloader/uefi.h"
#include "memory.h"
#include "pmm.h"
#include "mmu.h"
#include "heap.h"
#include "lock_stress.h"
#include "process_kernel.h"
#include "user_test.h"
#include "virtio_probe.h"
#include "net_bringup.h"
#include "rng_kernel.h"
#include "esp.h"
#include "clock.h"
#include "framebuffer.h"
#include "desktop_show.h"
#include "compositor_task.h"
#include "timer.h"
#include "irq.h"
#include "task.h"
#include "exception.h"
#include "platform_kernel.h"
#include "smp.h"

/* QEMU virt PL011; a platform driver is needed for other machines. */
static void serial(const char *s) {
    volatile UINT32 *uart = (volatile UINT32 *)(UINTN)caldera_plat()->uart;
    while (*s) {
        while (uart[6] & (1U << 5)) { }
        uart[0] = (UINT8)*s++;
    }
}

void caldera_console_write(const char *text, UINT64 length) {
    for (UINT64 i = 0; i < length; ++i) {
        volatile UINT32 *uart = (volatile UINT32 *)(UINTN)caldera_plat()->uart;
        while (uart[6] & (1U << 5)) { }
        uart[0] = (UINT8)text[i];
    }
}

static void smp_log(const char *l) { serial("CALDERA ARM64: "); serial(l); serial("\r\n"); }
static void hex64(UINT64 n) {
    static const char digits[] = "0123456789ABCDEF";
    char out[19] = "0x0000000000000000";
    for (int i = 17; i >= 2; --i) { out[i] = digits[n & 15]; n >>= 4; }
    serial(out);
}

extern char caldera_vectors[];
static CALDERA_HANDOFF boot_info;
_Static_assert(__builtin_offsetof(CALDERA_HANDOFF, ReserveMagic) == 152 && __builtin_offsetof(CALDERA_HANDOFF, ReserveEnd) == 160, "entry.S reads these handoff offsets");

static volatile UINT32 fault_expected;
static volatile UINT64 fault_esr, fault_far;

static void report_frame(const caldera_exception_frame *f) {
    serial("CALDERA ARM64: exception kind="); hex64(f->kind);
    serial(" ESR="); hex64(f->esr);
    serial(" ELR="); hex64(f->elr);
    serial(" FAR="); hex64(f->far);
    serial(" SPSR="); hex64(f->spsr); serial("\r\n");
    for (unsigned i = 0; i < 31; ++i) {
        char name[6] = {' ', 'x', (char)('0' + i / 10), (char)('0' + i % 10), '=', 0};
        serial(name); hex64(f->x[i]);
        serial((i & 1) ? "\r\n" : "");
    }
    serial("\r\n");
}

void caldera_exception_handler(caldera_exception_frame *f) {
    if (f->kind < 16 && (f->kind & 3) == 1) { caldera_irq_dispatch(); return; }   /* IRQ from EL1 or EL0 */
    if (f->kind == 8 && caldera_user_sync_exception(f)) return;                    /* syscall, or a fault that only kills the process */
    caldera_exception_action act = caldera_exception_decide(f, (int)fault_expected);
    if (act != CALDERA_EXC_HALT) {
        UINT64 ec = (f->esr >> 26) & 0x3F;
        if (ec == CALDERA_EC_DATA_ABORT_SAME_EL || ec == CALDERA_EC_INSN_ABORT_SAME_EL) {
            fault_esr = f->esr; fault_far = f->far; fault_expected = CALDERA_EXPECT_NONE;
        }
        if (act == CALDERA_EXC_RETURN_LR) f->elr = f->x[30]; else f->elr += 4;
        return;
    }
    report_frame(f);
    serial("CALDERA ARM64: unrecoverable exception, halting\r\n");
    for (;;) __asm__ volatile("wfi");
}

/* Touch an unmapped address; the handler records ESR/FAR and skips this one load. */
static caldera_pmm pmm;

/* Fault helpers: announce the fault, perform exactly one access, and report the recorded ESR
 * (0 if the access did not fault). */
static UINT64 store_fault_esr(UINT64 addr) {
    UINT64 zero = 0;
    fault_esr = fault_far = 0;
    fault_expected = CALDERA_EXPECT_DATA_ABORT;
    __asm__ volatile("str %1, [%0]" :: "r"(addr), "r"(zero) : "memory");
    UINT64 esr = fault_expected == CALDERA_EXPECT_NONE ? fault_esr : 0;
    fault_expected = CALDERA_EXPECT_NONE;
    return fault_far == addr ? esr : 0;
}

static void __attribute__((noinline)) call_address(UINT64 addr) { ((void (*)(void))(UINTN)addr)(); }

static UINT64 execute_fault_esr(UINT64 addr) {
    fault_esr = fault_far = 0;
    fault_expected = CALDERA_EXPECT_INSN_ABORT;
    call_address(addr);
    UINT64 esr = fault_expected == CALDERA_EXPECT_NONE ? fault_esr : 0;
    fault_expected = CALDERA_EXPECT_NONE;
    return fault_far == addr ? esr : 0;
}

static int esr_is(UINT64 esr, UINT64 ec, caldera_fault_class cls) {
    return esr && ((esr >> 26) & 0x3F) == ec && caldera_fault_classify(esr) == cls;
}

static caldera_heap heap;

/* Exercises the heap on the live kernel mappings: mixed sizes and alignments, content integrity,
 * coalescing back to one block, refused double free, growth past the first chunk, and page return accounting. */
static int heap_boot_test(void) {
    UINT64 pmm_before = caldera_pmm_free_count(&pmm);
    if (!caldera_heap_init(&heap, &pmm, 2, 64)) return 0;
    UINT8 *p[24];
    UINT64 len[24];
    for (unsigned i = 0; i < 24; ++i) {
        len[i] = 8 + i * 37;
        UINT64 align = (i % 5 == 4) ? 256 : 16;
        p[i] = caldera_heap_alloc_aligned(&heap, len[i], align);
        if (!p[i] || ((UINT64)(UINTN)p[i] & (align - 1))) return 0;
        for (UINT64 k = 0; k < len[i]; ++k) p[i][k] = (UINT8)(i * 11 + k);
    }
    UINT8 *big = caldera_heap_alloc(&heap, 20000);            /* larger than the initial chunk: forces growth */
    if (!big || heap.pages < 7) return 0;
    for (UINT64 k = 0; k < 20000; k += 997) big[k] = 0x5A;
    if (!caldera_heap_verify(&heap)) return 0;
    for (unsigned i = 0; i < 24; ++i)
        for (UINT64 k = 0; k < len[i]; ++k) if (p[i][k] != (UINT8)(i * 11 + k)) return 0;
    for (unsigned i = 0; i < 24; i += 2) if (!caldera_heap_free(&heap, p[i])) return 0;
    if (caldera_heap_free(&heap, p[0]) || !caldera_heap_verify(&heap)) return 0;   /* double free refused */
    for (unsigned i = 1; i < 24; i += 2) if (!caldera_heap_free(&heap, p[i])) return 0;
    if (!caldera_heap_free(&heap, big) || !caldera_heap_verify(&heap) || heap.used_blocks) return 0;
    UINT64 *z = caldera_heap_calloc(&heap, 16, 8);
    if (!z) return 0;
    for (unsigned i = 0; i < 16; ++i) if (z[i]) return 0;
    if (!caldera_heap_free(&heap, z)) return 0;
    serial("CALDERA ARM64: heap holds "); hex64(heap.pages); serial(" pages, largest free block ");
    hex64(caldera_heap_largest_free(&heap)); serial(" bytes\r\n");
    return pmm_before - caldera_pmm_free_count(&pmm) == heap.pages;      /* every page the heap owns came from the PMM */
}

/* Runs after the switch to kernel-owned tables: every mapping rule is checked by provoking it. */
static int mmu_protection_test(void) {
    int ok = 1;
    UINT64 text = (UINT64)(UINTN)__caldera_text_start, rodata = (UINT64)(UINTN)__caldera_text_end,
           guard = (UINT64)(UINTN)__caldera_image_end;
    if (!esr_is(store_fault_esr(text), CALDERA_EC_DATA_ABORT_SAME_EL, CALDERA_FAULT_PERMISSION)) { serial("  text is writable\r\n"); ok = 0; }
    if (!esr_is(store_fault_esr(rodata), CALDERA_EC_DATA_ABORT_SAME_EL, CALDERA_FAULT_PERMISSION)) { serial("  rodata is writable\r\n"); ok = 0; }
    if (!esr_is(store_fault_esr(guard), CALDERA_EC_DATA_ABORT_SAME_EL, CALDERA_FAULT_TRANSLATION)) { serial("  stack guard is mapped\r\n"); ok = 0; }
    if (!esr_is(store_fault_esr(0x0000700000000000ULL), CALDERA_EC_DATA_ABORT_SAME_EL, CALDERA_FAULT_TRANSLATION)) { serial("  wild address did not fault\r\n"); ok = 0; }
    UINT64 page = caldera_pmm_alloc(&pmm);
    if (!page) return 0;
    *(volatile UINT32 *)(UINTN)page = 0xD65F03C0; /* ret: harmless if it ever executed */
    if (!esr_is(execute_fault_esr(page), CALDERA_EC_INSN_ABORT_SAME_EL, CALDERA_FAULT_PERMISSION)) { serial("  RAM page is executable\r\n"); ok = 0; }
    UINT64 stack_probe = guard - 8; /* last bytes of .bss: mapped RW */
    if (store_fault_esr(stack_probe)) { serial("  data/bss is not writable\r\n"); ok = 0; }
    if (*(volatile UINT32 *)(UINTN)text == 0) { serial("  text unreadable or empty\r\n"); ok = 0; }
    caldera_pmm_free(&pmm, page);
    return ok;
}

/* Hands the rest of the early arena to the page allocator and exercises alloc/free/contiguous. */
static int pmm_boot_test(const early_pages *arena) {
    if (!caldera_pmm_init(&pmm, arena->next, arena->end)) return 0;
    UINT64 total = pmm.free_pages;
    serial("CALDERA ARM64: pmm managing "); hex64(pmm.pages); serial(" pages, "); hex64(total); serial(" free\r\n");
    UINT64 a = caldera_pmm_alloc(&pmm), b = caldera_pmm_alloc(&pmm), c = caldera_pmm_alloc(&pmm);
    if (!a || b != a + 4096 || c != b + 4096) return 0;
    *(volatile UINT64 *)(UINTN)b = ~0ULL;
    if (!caldera_pmm_free(&pmm, b) || caldera_pmm_free(&pmm, b)) return 0;      /* double free refused */
    UINT64 b2 = caldera_pmm_alloc(&pmm);
    if (b2 != b || *(volatile UINT64 *)(UINTN)b2 != 0) return 0;                /* reused and zeroed */
    UINT64 run = caldera_pmm_alloc_contiguous(&pmm, 16);
    if (!run || run != c + 4096) return 0;
    for (UINTN i = 0; i < 16 * 512; ++i) if (((volatile UINT64 *)(UINTN)run)[i]) return 0;
    if (caldera_pmm_free_range(&pmm, run, 17)) return 0;                        /* spans a free page */
    if (!caldera_pmm_free_range(&pmm, run, 16)) return 0;
    if (caldera_pmm_free(&pmm, pmm.base)) return 0;                             /* metadata page */
    if (!caldera_pmm_free(&pmm, a) || !caldera_pmm_free(&pmm, b2) || !caldera_pmm_free(&pmm, c)) return 0;
    return caldera_pmm_free_count(&pmm) == total;
}

static int data_abort_recovery_test(void) {
    const UINT64 bad = 0x0000700000000000ULL;
    UINT64 v;
    fault_esr = fault_far = 0;
    fault_expected = CALDERA_EXPECT_DATA_ABORT;
    __asm__ volatile("ldr %0, [%1]" : "=r"(v) : "r"(bad) : "memory");
    return fault_expected == 0 && ((fault_esr >> 26) & 0x3F) == CALDERA_EC_DATA_ABORT_SAME_EL && fault_far == bad;
}

static void lock_fault_report(const char *what) {
    serial("CALDERA ARM64: LOCK FAULT: "); serial(what); serial("\r\n");
    for (;;) __asm__ volatile("wfi");
}

void kernel_main(CALDERA_HANDOFF *handoff) {
    if (handoff) { boot_info = *handoff; handoff = &boot_info; }
    UINT64 el;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    serial("CALDERA ARM64: kernel entered after ExitBootServices\r\n");
    caldera_plat_init(handoff);
    {   const caldera_plat_cfg *pc = caldera_plat();
        serial("CALDERA ARM64: platform: GICv"); serial(pc->gic_version == 3 ? "3" : "2"); serial(" distributor "); hex64(pc->gicd);
        if (pc->gic_version == 3) { serial(" redistributors "); hex64(pc->gicr); } else { serial(" cpu interface "); hex64(pc->gicc); }
        serial(", PL011 "); hex64(pc->uart); serial(" (interrupt "); hex64(pc->uart_intid); serial("), timer interrupt "); hex64(pc->timer_intid);
        serial(pc->from_firmware ? ", from the firmware's tables" : ", QEMU virt defaults (the firmware's tables gave nothing)");
        serial(pc->from_firmware && pc->from_firmware != 7 ? " (partly: the rest are the QEMU virt defaults)" : ""); serial(pc->source == 1 ? " [ACPI]" : pc->source == 2 ? " [device tree]" : pc->source == 3 ? " [ACPI + device tree]" : "");
        serial("\r\n"); }
    if (el != 4) {
        serial("CALDERA ARM64: unsupported exception level\r\n");
        for (;;) __asm__ volatile("wfi");
    }
    __asm__ volatile("msr vbar_el1, %0; isb" :: "r"(caldera_vectors) : "memory");
    serial("CALDERA ARM64: EL1 exception vectors installed\r\n");
    caldera_lock_set_fault_handler(lock_fault_report);
    if (handoff && handoff->MemoryMap && handoff->MemoryDescriptorSize)
        serial("CALDERA ARM64: UEFI memory map received\r\n");
    if (handoff && handoff->FrameBufferBase)
        serial("CALDERA ARM64: framebuffer metadata received\r\n");
    if (caldera_framebuffer_draw(handoff)) serial("CALDERA ARM64: framebuffer drawn\r\n");
    else serial("CALDERA ARM64: unsupported framebuffer\r\n");
    early_pages arena;
    if (early_pages_init(&arena, handoff)) {
        UINT64 a = early_page_alloc(&arena), b = early_page_alloc(&arena);
        if (a && b && a != b) {
            volatile UINT64 *p = (volatile UINT64 *)a;
            *p = 0x43414c44455241ULL;
            if (*p == 0x43414c44455241ULL && *(volatile UINT64 *)b == 0) {
                serial("CALDERA ARM64: early pages verified at "); hex64(a);
                serial(" and "); hex64(b); serial("\r\n");
            }
        }
        if (pmm_boot_test(&arena)) {
            serial("CALDERA ARM64: physical page allocator test passed\r\n");
            caldera_mmu_report mmu;
            caldera_mmu_status st = caldera_mmu_install(&pmm, handoff, &mmu);
            if (st != CALDERA_MMU_OK) {
                serial("CALDERA ARM64: MMU install failed: "); serial(caldera_mmu_status_name(st)); serial(" (firmware tables still active)\r\n");
            } else {
                serial("CALDERA ARM64: kernel page tables active, TTBR0="); hex64(mmu.ttbr0);
                serial(" table pages="); hex64(mmu.table_pages); serial(" RAM ranges="); hex64(mmu.ram_ranges); serial("\r\n");
                if (mmu_protection_test()) serial("CALDERA ARM64: MMU protection test passed (W^X, guard page, unmapped)\r\n");
                else serial("CALDERA ARM64: MMU protection test failed\r\n");
                caldera_wall_boot();
                { serial(caldera_wall_rtc_present() ? "CALDERA ARM64: real-time clock found (PL031)" : "CALDERA ARM64: no real-time clock"); serial(caldera_wall_source() ? ": wall clock set from it\r\n" : ": the wall clock is NOT set (run ntp -s)\r\n"); }
                if (caldera_framebuffer_draw(handoff)) serial("CALDERA ARM64: framebuffer drawn through kernel mapping\r\n");
                if (caldera_desktop_show(handoff)) serial("CALDERA ARM64: desktop preview drawn\r\n");
                else serial("CALDERA ARM64: framebuffer unusable after MMU switch\r\n");
                if (heap_boot_test()) serial("CALDERA ARM64: kernel heap test passed\r\n");
                else serial("CALDERA ARM64: kernel heap test failed\r\n");
            }
        } else serial("CALDERA ARM64: physical page allocator test failed\r\n");
    } else serial("CALDERA ARM64: no usable early page arena\r\n");
    serial("CALDERA ARM64: counter frequency = "); hex64(caldera_counter_frequency()); serial(" Hz\r\n");
    if (caldera_counter_test()) serial("CALDERA ARM64: 10ms counter test passed\r\n");
    else serial("CALDERA ARM64: counter test failed\r\n");
    if (caldera_exception_selftest()) serial("CALDERA ARM64: exception frame register-preservation test passed\r\n");
    else serial("CALDERA ARM64: exception frame test failed\r\n");
    if (data_abort_recovery_test()) serial("CALDERA ARM64: data abort recovery test passed\r\n");
    else serial("CALDERA ARM64: data abort recovery test failed\r\n");
    if (caldera_task_switch_test()) serial("CALDERA ARM64: cooperative scheduler test passed\r\n");
    else serial("CALDERA ARM64: cooperative scheduler test failed\r\n");
    if (caldera_task_ipc_test()) serial("CALDERA ARM64: task message channel test passed\r\n");
    else serial("CALDERA ARM64: task message channel test failed\r\n");
    if (caldera_preempt_test()) serial("CALDERA ARM64: preemptive scheduler test passed (timer-driven task switches, registers intact)\r\n");
    else serial("CALDERA ARM64: preemptive scheduler test failed\r\n");
    if (caldera_sleep_test()) serial("CALDERA ARM64: task sleep and idle test passed\r\n");
    else serial("CALDERA ARM64: task sleep and idle test failed\r\n");
    if (caldera_lock_yield_test()) serial("CALDERA ARM64: yield/sleep while holding a lock is refused and reported\r\n");
    else serial("CALDERA ARM64: lock yield check failed\r\n");
    if (pmm.bitmap && caldera_mmu_kernel_pt()) {
#ifdef CALDERA_BUILD_TAG
        serial("CALDERA ARM64: build " CALDERA_BUILD_TAG "\r\n");
#endif
        {   /* the other processors, when the firmware lists any and gives a way to start them: they come up and park (nothing is scheduled on them yet) */
            unsigned listed = 0, online = caldera_smp_start(&listed, smp_log);
            if (listed > 1) { serial("CALDERA ARM64: SMP: "); hex64(online); serial(" of "); hex64(listed); serial(" processors online; the scheduler still runs on the boot processor only\r\n"); }
            else serial("CALDERA ARM64: SMP: one processor\r\n");
        }
        caldera_boot_set_slot(handoff && handoff->BootSlot ? (char)handoff->BootSlot : 'A', handoff && handoff->BootTrial);
        serial("CALDERA ARM64: boot slot "); { char s[2] = { caldera_boot_slot(), 0 }; serial(s); } serial(caldera_boot_is_trial() ? " (TRIAL: not confirmed yet)\r\n" : " (active)\r\n");
        serial("CALDERA ARM64: PCI configuration window from the firmware's ACPI or device tree: "); if (handoff && handoff->EcamBase) { hex64(handoff->EcamBase); serial(" size "); hex64(handoff->EcamSize); serial("\r\n"); } else serial("none found (using QEMU virt's address)\r\n");
        serial(caldera_esp_init(&pmm, handoff ? handoff->EcamBase : 0, handoff ? handoff->EcamSize : 0) ? (caldera_esp_available() ? "CALDERA ARM64: EFI System Partition mounted over PCI (writable): kernel staging is possible\r\n" : "CALDERA ARM64: EFI System Partition mounted read-only: no kernel staging\r\n")
                                                                            : "CALDERA ARM64: no EFI System Partition reachable over PCI: no kernel staging\r\n");
        { char d[4] = { (char)('0' + caldera_esp_stage_reached()), ' ', (char)('0' + caldera_esp_pci_devices() % 10), 0 }; serial("CALDERA ARM64: esp init stage/devices "); serial(d); serial("\r\n"); }
    }
    if (pmm.bitmap && caldera_mmu_kernel_pt()) {
        caldera_rng_report rr;
        if (caldera_rng_kernel_init(&pmm, &rr)) {
            serial("CALDERA ARM64: random source ready: virtio-rng hardware seed, bytes="); hex64(rr.hardware_bytes);
            serial(" (plus timer jitter as extra weak input; the bytes are only as trustworthy as the host)\r\n");
        } else {
            serial("CALDERA ARM64: random source NOT SEEDED: no usable virtio-rng device"); serial(rr.device_found ? " (one was found but failed)" : "");
            serial("; timer jitter is mixed in but never counts, getrandom refuses unless CALDERA_GRND_WEAK is passed, and no key may be generated\r\n");
        }
    }
    if (pmm.bitmap && caldera_mmu_kernel_pt()) {
        caldera_virtio_report vr;
        UINT32 bad = caldera_virtio_probe_all(&pmm, &vr);
        serial("CALDERA ARM64: virtio devices="); hex64(vr.devices); serial(" block rw ok="); hex64(vr.block_ok);
        serial(" ro ok="); hex64(vr.read_only_ok); serial(" sectors checked="); hex64(vr.sectors_checked);
        serial(" failures="); hex64(bad); serial("\r\n");
        if (bad == 0 && vr.block_ok >= 1 && vr.read_only_ok >= 1) serial("CALDERA ARM64: virtio-blk test passed (read-write and read-only disks)\r\n");
        if (vr.fs_ok || vr.fs_failed) {
            serial("CALDERA ARM64: filesystem: files verified="); hex64(vr.fs_files); serial(" bytes read="); hex64(vr.fs_bytes);
            serial(" files written="); hex64(vr.fs_written); serial("\r\n");
            if (vr.fs_failed == 0) serial("CALDERA ARM64: FAT32 filesystem test passed (GPT, virtio-blk, long names, write, mkdir, remove, fsck)\r\n");
            if (vr.fs_failed == 0 && vr.exec_ok) serial("CALDERA ARM64: program loading test passed (ELF executables run from disk: init spawned, waited for and reaped other programs)\r\n");
        }
        else if (vr.devices == 0) serial("CALDERA ARM64: no virtio devices attached (run tools/run-qemu-arm64.sh with the test disks)\r\n");
        else serial("CALDERA ARM64: virtio-blk test failed\r\n");
    }
    if (pmm.bitmap && caldera_mmu_kernel_pt()) {
        caldera_net_report nr;
        int nok = caldera_net_bringup_test(&pmm, &nr);
        if (!nr.found) serial("CALDERA ARM64: network test skipped (no virtio-net device)\r\n");
        else {
            serial("CALDERA ARM64: network: dhcp="); hex64(nr.dhcp_bound); serial(" ip="); hex64(nr.ip); serial(" gateway="); hex64(nr.gateway);
            serial(" ping-ms="); hex64(nr.ping_ms); serial(" dns="); hex64((UINT64)nr.dns_result); serial(" answer="); hex64(nr.dns_answer); serial("\r\n");
            serial("CALDERA ARM64: network: udp="); hex64((UINT64)(INT64)nr.udp_result); serial(" datagrams="); hex64(nr.udp_datagrams);
            serial(" tcp="); hex64((UINT64)(INT64)nr.tcp_result); serial(" bytes="); hex64(nr.tcp_bytes);
            serial(" http="); hex64((UINT64)(INT64)nr.http_result); serial(" body bytes="); hex64(nr.http_bytes);
            serial(" frames rx/tx="); hex64(nr.frames_rx); serial("/"); hex64(nr.frames_tx); serial(" bad checksums="); hex64(nr.bad_checksums); serial("\r\n");
            serial("CALDERA ARM64: network: ipv6 slaac="); hex64(nr.v6_addr); serial(" global="); for (int i = 0; i < 16; i += 2) { hex64(((UINT64)nr.v6_global[i] << 8) | nr.v6_global[i + 1]); serial(i < 14 ? ":" : ""); } serial(" ping6="); hex64(nr.v6_ping_ok); serial(" ping6-ms="); hex64(nr.v6_ping_ms); serial("\r\n");
            if (nok) serial("CALDERA ARM64: network test passed (virtio-net, DHCP, ARP, ICMP, DNS, UDP, TCP, HTTP)\r\n");
            else serial("CALDERA ARM64: network test failed\r\n");
        }
    }
    if (pmm.bitmap && caldera_mmu_kernel_pt()) {
        caldera_virtio_irq_report ir = {0};
        if (caldera_virtio_irq_test(&pmm, &ir)) {
            serial("CALDERA ARM64: virtio interrupts: slot "); hex64(ir.slot); serial(" irqs="); hex64(ir.irqs);
            serial(" sleeps="); hex64(ir.waits); serial(" requests="); hex64(ir.requests); serial("\r\n");
            serial("CALDERA ARM64: interrupt-driven block I/O test passed (tasks sleep until the device interrupt)\r\n");
        } else if (ir.requests || ir.irqs) {
            serial("CALDERA ARM64: interrupt-driven block I/O test failed: state="); hex64(ir.state); serial(" irqs="); hex64(ir.irqs);
            serial(" sleeps="); hex64(ir.waits); serial(" requests="); hex64(ir.requests); serial(" unexpected="); hex64(caldera_irq_unexpected()); serial("\r\n");
        } else serial("CALDERA ARM64: interrupt-driven block I/O test skipped (no read-write virtio disk)\r\n");
        {   /* the same over PCI with message-signalled interrupts (needs a virtio PCI test disk and a GICv2m frame: the PCI-only QEMU machine on a GICv2) */
            caldera_virtio_irq_report mr = {0};
            if (caldera_virtio_msi_test(&pmm, &mr)) {
                serial("CALDERA ARM64: MSI: virtio PCI interrupts arrived as messages through the GICv2m frame: irqs="); hex64(mr.irqs); serial(" sleeps="); hex64(mr.waits); serial(" requests="); hex64(mr.requests); serial("\r\n");
                serial("CALDERA ARM64: message-signalled interrupt check passed (PCI block I/O sleeps until its MSI-X interrupt)\r\n");
            } else if (mr.requests || mr.irqs) { serial("CALDERA ARM64: message-signalled interrupt check FAILED: state="); hex64(mr.state); serial(" irqs="); hex64(mr.irqs); serial(" sleeps="); hex64(mr.waits); serial("\r\n"); }
            else serial("CALDERA ARM64: message-signalled interrupt check skipped (no PCI test disk or no GICv2m frame)\r\n");
        }
    }
    if (pmm.bitmap && caldera_mmu_kernel_pt()) {
        caldera_user_report ur;
        int uok = caldera_user_test(&pmm, &ur);
        serial("CALDERA ARM64: user scenarios "); hex64(ur.scenarios_ok); serial("/"); hex64(ur.scenarios_run);
        serial(" faults contained="); hex64(ur.faults_contained); serial(" preemptions="); hex64(ur.preemptions); serial(" ok-mask="); hex64(ur.mask); serial("\r\n");
        if (uok) serial("CALDERA ARM64: user mode test passed (EL0 processes, capability IPC, isolation, contained faults, preemption)\r\n");
        else serial("CALDERA ARM64: user mode test failed\r\n");
    }
    if (pmm.bitmap) {
        caldera_stress_report r;
        int ok = caldera_lock_stress_test(&pmm, &r);
        serial("CALDERA ARM64: stress ops="); hex64(r.ops); serial(" preemptions="); hex64(r.preemptions);
        serial(" ticks="); hex64(r.ticks); serial(" sent="); hex64(r.sent); serial(" received="); hex64(r.received);
        serial(" errors="); hex64(r.errors); serial("\r\n");
        if (ok) serial("CALDERA ARM64: locking stress test passed (heap, page allocator, channel under 1 kHz preemption)\r\n");
        else serial("CALDERA ARM64: locking stress test failed\r\n");
    }
#ifdef CALDERA_TEST_TIMER_IRQ
    if (caldera_timer_irq_test()) serial("CALDERA ARM64: 10 timer interrupts received\r\n");
    else {
        serial("CALDERA ARM64: timer interrupt test failed\r\n");
        for (unsigned i = 0; i < 8; ++i) { serial("CALDERA ARM64: timer debug "); hex64(i); serial(" = "); hex64(caldera_timer_debug(i)); serial("\r\n"); }
    }
#endif
#ifdef CALDERA_TEST_EXCEPTION
    __asm__ volatile("brk #0x43"); /* not the self-test immediate: must halt with a full frame dump */
#endif
    if (pmm.bitmap && caldera_mmu_kernel_pt() && handoff) caldera_compositor_run(&pmm, handoff, serial);      /* the live desktop; returns only if there is no input device */
    for (;;) __asm__ volatile("wfi");
}
