#include "virtio_probe.h"
#include "virtio_blk.h"
#include "virtio_bus.h"
#include "irq.h"
#include "fs_test.h"
#include "task.h"
#include "virtio_pci.h"
#include "platform_kernel.h"

extern void caldera_console_write(const char *text, UINT64 length);
#define VIRT_VIRTIO_BASE 0x0a000000ULL
#define VIRT_VIRTIO_STRIDE 0x200ULL
#define VIRT_VIRTIO_SLOTS 32u

static void say(const char *s) { UINT64 n = 0; while (s[n]) ++n; caldera_console_write(s, n); }
static void say_dec(UINT64 v) { char b[21]; int i = 20; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); say(b + i); }

typedef struct { volatile UINT8 *base; } mmio_t;
static UINT32 mmio_read(void *ctx, UINT32 off) { return *(volatile UINT32 *)(((mmio_t *)ctx)->base + off); }
static void mmio_write(void *ctx, UINT32 off, UINT32 v) { *(volatile UINT32 *)(((mmio_t *)ctx)->base + off) = v; }
static const caldera_virtio_ops MMIO_OPS = { mmio_read, mmio_write };

static const char *kind(UINT32 id) {
    switch (id) {
    case VIRTIO_ID_NET: return "net"; case VIRTIO_ID_BLOCK: return "block"; case VIRTIO_ID_CONSOLE: return "console"; case VIRTIO_ID_RNG: return "rng";
    case VIRTIO_ID_GPU: return "gpu"; case VIRTIO_ID_INPUT: return "input"; case VIRTIO_ID_SOUND: return "sound";
    default: return "other";
    }
}

/* Must match tools/make-virtio-test-disks.py. */
static UINT8 pattern(UINT64 sector, UINT32 j) { return (UINT8)(((sector * 131 + j * 7 + (j >> 5)) ^ 0x5A) & 0xFF); }
static int matches(const UINT8 *p, UINT64 sector, UINT32 count, int skip_marker) {
    for (UINT32 k = 0; k < count; ++k)
        for (UINT32 j = (k == 0 && sector == 0 && skip_marker) ? 16 : 0; j < 512; ++j)
            if (p[(UINT64)k * 512 + j] != pattern(sector + k, j)) return 0;
    return 1;
}
static void fill(UINT8 *p, UINT32 count, UINT8 seed) { for (UINT32 i = 0; i < count * 512; ++i) p[i] = (UINT8)(seed + i * 29 + (i >> 9)); }
static int same(const UINT8 *a, const UINT8 *b, UINT64 n) { for (UINT64 i = 0; i < n; ++i) if (a[i] != b[i]) return 0; return 1; }

/* Put sectors back to their pristine pattern so every test sees the disk as the image creator made it. */
static int restore(caldera_vblk *vb, UINT8 *scratch, UINT64 sector, UINT32 count) {
    for (UINT32 k = 0; k < count; ++k) for (UINT32 j = 0; j < 512; ++j) scratch[k * 512 + j] = pattern(sector + k, j);
    return caldera_vblk_write(vb, sector, count, scratch) == VBLK_OK;
}

static int test_read_write_body(caldera_vblk *vb, UINT8 *buf, UINT8 *buf2, UINT64 *sectors) {
    UINT64 cap = vb->capacity;
    if (cap < 1024) return 0;
    int ok = 1;
    /* pattern reads at the start, the end and the middle */
    static const UINT64 probes[] = { 0, 1, 777 };
    for (UINT32 i = 0; i < 3; ++i) { ok = ok && caldera_vblk_read(vb, probes[i], 1, buf) == VBLK_OK && matches(buf, probes[i], 1, 0); ++*sectors; }
    ok = ok && caldera_vblk_read(vb, cap - 1, 1, buf) == VBLK_OK && matches(buf, cap - 1, 1, 0);
    /* 300 sectors need three requests (128 + 128 + 44) */
    UINT64 reqs = vb->requests;
    ok = ok && caldera_vblk_read(vb, 100, 300, buf) == VBLK_OK && matches(buf, 100, 300, 0) && vb->requests - reqs == 3;
    *sectors += 300;
    /* write four sectors, read them back, and check the neighbours did not change */
    fill(buf2, 4, 0x33);
    ok = ok && caldera_vblk_write(vb, 500, 4, buf2) == VBLK_OK && caldera_vblk_flush(vb) == VBLK_OK;
    ok = ok && caldera_vblk_read(vb, 500, 4, buf) == VBLK_OK && same(buf, buf2, 4 * 512);
    ok = ok && caldera_vblk_read(vb, 499, 1, buf) == VBLK_OK && matches(buf, 499, 1, 0);
    ok = ok && caldera_vblk_read(vb, 504, 1, buf) == VBLK_OK && matches(buf, 504, 1, 0);
    /* the last sector is writable and readable too */
    fill(buf2, 1, 0x77);
    ok = ok && caldera_vblk_write(vb, cap - 1, 1, buf2) == VBLK_OK && caldera_vblk_read(vb, cap - 1, 1, buf) == VBLK_OK && same(buf, buf2, 512);
    /* limits: refused by the driver, and by the device when the driver's check is bypassed */
    ok = ok && caldera_vblk_read(vb, cap, 1, buf) == VBLK_E_RANGE && caldera_vblk_read(vb, cap - 1, 2, buf) == VBLK_E_RANGE;
    ok = ok && caldera_vblk_raw(vb, 0, cap + 10, buf, 512) == VBLK_E_IO;
    ok = ok && caldera_vblk_read(vb, 0, 1, buf) == VBLK_OK && matches(buf, 0, 1, 0);   /* still healthy after the device error */
    return ok && !vb->broken && vb->queue.free_count == vb->queue.size;
}

static int test_read_write(caldera_vblk *vb, UINT8 *buf, UINT8 *buf2, UINT64 *sectors) {
    int ok = test_read_write_body(vb, buf, buf2, sectors);
    int restored = restore(vb, buf2, 500, 4) && restore(vb, buf2, vb->capacity - 1, 1) && caldera_vblk_flush(vb) == VBLK_OK;
    return ok && restored;
}

static int test_read_only(caldera_vblk *vb, UINT8 *buf, UINT8 *buf2) {
    static const char marker[] = "CALDERA-RO-DISK";
    int ok = vb->read_only && caldera_vblk_read(vb, 0, 1, buf) == VBLK_OK;
    for (UINT32 i = 0; ok && i < sizeof marker; ++i) ok = buf[i] == (UINT8)marker[i];
    ok = ok && matches(buf, 0, 1, 1) && caldera_vblk_read(vb, 1, 1, buf) == VBLK_OK && matches(buf, 1, 1, 0);
    UINT64 reqs = vb->requests;
    fill(buf2, 1, 0x11);
    ok = ok && caldera_vblk_write(vb, 1, 1, buf2) == VBLK_E_RO && vb->requests == reqs;   /* refused before reaching the device */
    ok = ok && caldera_vblk_read(vb, 1, 1, buf) == VBLK_OK && matches(buf, 1, 1, 0);       /* and nothing changed */
    return ok;
}

/* Only the two disks tools/make-virtio-test-disks.py makes are test disks (sector 0 holds the pattern, or the read-only marker); any other block device (the ESP's disk on PCI when it could not be mounted, a disk
 * the installer may write to, a real disk) is left alone: no test ever writes to it. */
static int is_test_disk(caldera_vblk *vb, UINT8 *buf) {
    return caldera_vblk_read(vb, 0, 1, buf) == VBLK_OK && (vb->read_only ? (buf[0] == 'C' && buf[1] == 'A' && buf[2] == 'L' && matches(buf, 0, 1, 1)) : matches(buf, 0, 1, 0));
}

UINT32 caldera_virtio_probe_all(caldera_pmm *pmm, caldera_virtio_report *report) {
    caldera_virtio_report r = {0};
    UINT32 failures = 0;
    UINT64 free0 = caldera_pmm_free_count(pmm);
    UINT64 pages = 80;                                      /* two 300-sector buffers */
    UINT8 *buf = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(pmm, pages);
    if (!buf) { if (report) *report = r; return 1; }
    UINT8 *buf2 = buf + 40 * 4096;
    caldera_vbus_dev bd;
    for (unsigned di = 0; caldera_vbus_get(di, &bd); ++di) {                                                         /* every virtio device, on MMIO slots and on PCI */
        UINT32 id = bd.type;
        say(bd.pci ? "CALDERA ARM64: virtio-pci device " : "CALDERA ARM64: virtio-mmio slot "); say_dec(bd.slot);
        if (id == CALDERA_VBUS_UNSUPPORTED) { say(": unsupported transport (legacy layout)\r\n"); ++r.unsupported; continue; }
        say(": "); say(kind(id)); say(" device\r\n");
        ++r.devices;
        if (id != VIRTIO_ID_BLOCK) continue;
        ++r.block_devices;
        caldera_vblk vb;
        int rc = caldera_vblk_init(&vb, bd.ops, bd.ctx, pmm);
        if (rc != VBLK_OK) { say("CALDERA ARM64:   block init failed\r\n"); ++failures; continue; }
        say("CALDERA ARM64:   capacity "); say_dec(vb.capacity); say(" sectors, ");
        say(vb.read_only ? "read-only" : "read-write"); say(vb.can_flush ? ", flush\r\n" : "\r\n");
        if (caldera_disk_is_gpt(&vb, buf)) {          /* a partitioned disk: mount its filesystem instead of the raw pattern checks */
            caldera_fs_report fr;
            if (caldera_fs_test(&vb, pmm, &fr)) { ++r.fs_ok; ++r.exec_ok; r.fs_files += fr.files_verified; r.fs_bytes += fr.bytes_verified; r.fs_written += fr.files_written; }
            else { say("CALDERA ARM64:   filesystem test failed at stage "); say_dec(fr.stage); say(", error "); say_dec(fr.fat_error); say(", free clusters "); say_dec(fr.clusters_free_before); say(" -> "); say_dec(fr.clusters_free_after); say("\r\n"); ++r.fs_failed; ++failures; }
            caldera_vblk_shutdown(&vb);
            continue;
        }
        if (!is_test_disk(&vb, buf)) { say("CALDERA ARM64:   not one of the test disks: left alone\r\n"); caldera_vblk_shutdown(&vb); continue; }
        int ok = vb.read_only ? test_read_only(&vb, buf, buf2) : test_read_write(&vb, buf, buf2, &r.sectors_checked);
        if (ok) { if (vb.read_only) ++r.read_only_ok; else ++r.block_ok; }
        else { say("CALDERA ARM64:   block test failed\r\n"); ++failures; }
        caldera_vblk_shutdown(&vb);
    }
    caldera_pmm_free_range(pmm, (UINT64)(UINTN)buf, pages);
    if (caldera_pmm_free_count(pmm) != free0) ++failures;    /* the drivers must give every page back */
    if (report) *report = r;
    return failures;
}

/* ---- interrupt-driven I/O ---- */
#define VIRT_VIRTIO_SPI_BASE 48u /* QEMU virt wires transport n to GIC interrupt 48 + n (SPI 16 + n) */

typedef struct {
    caldera_pmm *pmm;
    caldera_vblk vb;
    mmio_t mmio;
    UINT32 slot; int msi;
    volatile UINT64 irqs;
    int ok, ran;
} irq_job;
static irq_job job;

static void blk_irq(void *ctx) {                       /* pre phase: acknowledge the device, wake whoever waits */
    irq_job *j = ctx;
    if (j->msi || (caldera_virtio_ack_interrupt(&j->vb.dev) & 1)) { ++j->irqs; caldera_task_wake(j); }       /* a message-signalled interrupt carries no ISR status: it is the interrupt */
}

static int blk_wait(void *ctx, UINT64 attempt) {       /* called with IRQs masked: sleep until the interrupt (or 300 ms) */
    irq_job *j = ctx;
    int r = caldera_task_block_timeout(j, 300);
    if (r < 0) return attempt <= 50000000ull;           /* not in a task: poll instead */
    return r == 1;
}

static void irq_task(void *unused) {
    (void)unused;
    UINT8 *buf = (UINT8 *)(UINTN)caldera_pmm_alloc_contiguous(job.pmm, 40);
    UINT8 *buf2 = buf ? buf + 20 * 4096 : 0;
    if (!buf) return;
    job.ran = 1;
    caldera_vblk *vb = &job.vb;
    vb->wait = blk_wait; vb->wait_ctx = &job;
    vb->spin_limit = 1;                                  /* polling can no longer rescue a missing interrupt */
    UINT64 sectors = 0;
    int ok = test_read_write(vb, buf, buf2, &sectors);
    for (UINT32 i = 0; ok && i < 40; ++i)                /* many short transfers, each completed by an interrupt */
        ok = caldera_vblk_read(vb, i * 13, 1 + i % 5, buf) == VBLK_OK && matches(buf, i * 13, 1 + i % 5, 0);
    job.ok = ok && !vb->broken;
    caldera_pmm_free_range(job.pmm, (UINT64)(UINTN)buf, 40);
}

static UINT32 msi_spi;
static int irq_test(caldera_pmm *pmm, caldera_virtio_irq_report *report, int want_pci) {
    UINT64 free0 = caldera_pmm_free_count(pmm);
    UINT8 *z = (UINT8 *)&job;
    for (UINT64 i = 0; i < sizeof job; ++i) z[i] = 0;
    job.pmm = pmm;
    int found = 0;
    caldera_vbus_dev bd2;
    for (unsigned nth = 0; !found && caldera_vbus_find(VIRTIO_ID_BLOCK, nth, &bd2); ++nth) {   /* the first read-write block device (the interrupt wiring below is the MMIO machine's: transport n is GIC interrupt 48 + n) */
        if (!!bd2.pci != want_pci) continue;
        job.mmio.base = (volatile UINT8 *)(UINTN)(VIRT_VIRTIO_BASE + bd2.slot * VIRT_VIRTIO_STRIDE); job.slot = bd2.slot;
        if (want_pci) {                                                                              /* over PCI the interrupt is a message: MSI-X vector 0 writes this SPI's number to the GICv2m doorbell */
            const caldera_plat_cfg *pc = caldera_plat(); if (!pc->msi_frame) return 0;
            UINT32 typer = *(volatile UINT32 *)(UINTN)(pc->msi_frame + 0x008); UINT32 base = (typer >> 16) & 0x3FF, cnt = typer & 0x3FF; if (!cnt) return 0;
            msi_spi = base; job.msi = 1;
            if (!caldera_vpci_enable_msix((caldera_vpci *)bd2.ctx, pc->msi_frame + 0x40, base)) return 0;
            free0 = caldera_pmm_free_count(pmm);                                                     /* mapping the MSI-X table's BAR grew the kernel's page tables: that is not a leak */
            if (caldera_vblk_init(&job.vb, bd2.ops, bd2.ctx, pmm) != VBLK_OK) continue;
        } else if (caldera_vblk_init(&job.vb, &MMIO_OPS, &job.mmio, pmm) != VBLK_OK) continue;
        if (job.vb.read_only || caldera_disk_is_gpt(&job.vb, (UINT8 *)(UINTN)job.vb.dma + 512) || !is_test_disk(&job.vb, (UINT8 *)(UINTN)job.vb.dma + 512)) { caldera_vblk_shutdown(&job.vb); continue; }
        found = 1;
    }
    if (!found) return 0;
    UINT32 spi = want_pci ? msi_spi : VIRT_VIRTIO_SPI_BASE + job.slot;
    UINT64 unexpected0 = caldera_irq_unexpected();
    int ok = caldera_irq_register(spi, blk_irq, 0, &job) && caldera_irq_enable(spi, 1);
    UINT64 state = ok ? 32 : 0;
    ok = ok && caldera_tasks_init() && caldera_task_create(irq_task, 0) >= 0 && caldera_sched_start(1000, 1);
    if (ok) {
        caldera_sched_set_watchdog(3000);
        int fin = caldera_tasks_run(1000000);
        int dog = caldera_sched_watchdog_fired();
        state |= (fin == 1 ? 8 : 0) | (dog ? 16 : 0);
        ok = fin == 1 && !dog;
        caldera_sched_stop();
    }
    caldera_irq_disable(spi);
    caldera_irq_unregister(spi);
    state |= (job.ran ? 1 : 0) | (job.ok ? 2 : 0) | (job.vb.broken ? 4 : 0);
    if (report) { report->state = state; report->irqs = job.irqs; report->waits = job.vb.waits; report->requests = job.vb.requests; report->slot = job.slot; }
    ok = ok && job.ran && job.ok && job.irqs > 0 && job.vb.waits > 0 && caldera_irq_count(spi) >= job.irqs &&
         caldera_irq_unexpected() == unexpected0;
    caldera_vblk_shutdown(&job.vb);
    caldera_tasks_init();
    return ok && caldera_pmm_free_count(pmm) == free0;
}

int caldera_virtio_irq_test(caldera_pmm *pmm, caldera_virtio_irq_report *report) { return irq_test(pmm, report, 0); }
int caldera_virtio_msi_test(caldera_pmm *pmm, caldera_virtio_irq_report *report) { return irq_test(pmm, report, 1); }
