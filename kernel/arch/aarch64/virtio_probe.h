#ifndef CALDERA_ARM64_VIRTIO_PROBE_H
#define CALDERA_ARM64_VIRTIO_PROBE_H
#include "pmm.h"
typedef struct {
    UINT32 devices;          /* transports holding a supported device */
    UINT32 unsupported;      /* transports holding something we cannot drive (legacy layout) */
    UINT32 block_devices, block_ok, read_only_ok, fs_ok, fs_failed, exec_ok;
    UINT64 fs_files, fs_bytes, fs_written;
    UINT64 sectors_checked;
} caldera_virtio_report;
/* Walk the 32 QEMU virt virtio-mmio slots, list what is attached, and exercise every block device:
 * pattern reads (including a multi-request transfer), write and read back with neighbours untouched, flush,
 * range and error handling, and refusal of writes on a read-only disk. Test disks come from
 * tools/make-virtio-test-disks.py. Returns the number of block devices that failed (0 = all good). */
UINT32 caldera_virtio_probe_all(caldera_pmm *pmm, caldera_virtio_report *report);
typedef struct { UINT64 irqs, waits, requests, state; UINT32 slot; } caldera_virtio_irq_report; /* state: bit0 ran, 1 data ok, 2 broken, 3 scheduler finished, 4 watchdog, 5 irq registered */
/* Interrupt-driven block I/O: a task reads and writes a disk while sleeping until the device's interrupt (SPI 48 + slot)
 * wakes it, with the polling fallback disabled. Returns 1 if every transfer was correct and interrupts actually did the waking. */
int caldera_virtio_irq_test(caldera_pmm *pmm, caldera_virtio_irq_report *report);
int caldera_virtio_msi_test(caldera_pmm *pmm, caldera_virtio_irq_report *report);   /* the same over PCI: a virtio PCI test disk, with its MSI-X interrupt delivered through a GICv2m frame; 0 if there is no such disk or no frame */
#endif
