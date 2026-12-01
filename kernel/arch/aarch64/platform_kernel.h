#ifndef CALDERA_ARM64_PLATFORM_KERNEL_H
#define CALDERA_ARM64_PLATFORM_KERNEL_H
#include "../../../bootloader/uefi.h"
/* Where the core devices are. The defaults are QEMU's `virt` board (GICv2 at 0x08000000/0x08010000, PL011 at 0x09000000 with interrupt 33, EL1 physical timer interrupt 30); when the loader found
 * the firmware's ACPI tables or device tree it hands the real values over (CALDERA_HANDOFF, valid only with CALDERA_PLAT_MAGIC set by a loader that knows these fields) and they replace the defaults
 * one device at a time. The serial port is always a PL011 here: another kind of port keeps the default address and says so in the boot log. */
typedef struct {
    UINT32 gic_version;                    /* 2 or 3 */
    UINT64 gicd, gicc, gicr, gicr_size;    /* distributor; CPU interface (v2); redistributor range (v3) */
    UINT64 uart; UINT32 uart_intid;
    UINT32 timer_intid;
    UINT32 psci, ncpu; UINT64 cpu_mpidr[8];   /* PSCI conduit (1 SMC, 2 HVC; 0 none) and the processors the firmware lists */
    UINT64 msi_frame;                      /* a GICv2m frame (0: none): PCI devices can raise interrupts by writing to it */
    UINT32 from_firmware;                  /* bit 0 interrupt controller, bit 1 serial port, bit 2 timer: that part came from the firmware, not from the QEMU defaults */
    UINT32 source;                         /* 1 ACPI, 2 device tree, 3 both (as reported by the loader) */
} caldera_plat_cfg;
void caldera_plat_init(const CALDERA_HANDOFF *h);        /* safe to call with 0 or an old loader's handoff: the defaults stay */
const caldera_plat_cfg *caldera_plat(void);
#endif
