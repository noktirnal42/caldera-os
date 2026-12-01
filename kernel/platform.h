#ifndef CALDERA_PLATFORM_H
#define CALDERA_PLATFORM_H
#include <stdint.h>
/* What the firmware says about the machine's core devices, instead of the addresses of QEMU's `virt` board compiled in: the interrupt controller (GICv2 distributor + CPU interface, or GICv3 distributor +
 * redistributors), the serial port, and the EL1 physical timer's interrupt. Filled in by caldera_acpi_platform (MADT, SPCR, GTDT) and caldera_fdt_platform (the device tree); the loader reads whichever the
 * firmware provides and hands the result to the kernel (CALDERA_HANDOFF). `have` says which fields were found; everything else is 0. Pure parsing: every length and offset is bounds-checked. */
enum { PLAT_GIC = 1u, PLAT_UART = 2u, PLAT_TIMER = 4u, PLAT_MSI = 8u, PLAT_SMP = 16u };
#define PLAT_MAX_CPUS 8
enum { PLAT_PSCI_NONE = 0, PLAT_PSCI_SMC = 1, PLAT_PSCI_HVC = 2 };
enum { PLAT_UART_NONE = 0, PLAT_UART_PL011 = 1, PLAT_UART_OTHER = 2 };
typedef struct {
    uint32_t have;                              /* PLAT_GIC | PLAT_UART | PLAT_TIMER */
    uint32_t gic_version;                       /* 2 or 3 (0 if the firmware does not say; then the presence of a redistributor range means 3) */
    uint64_t gicd_base, gicc_base;              /* distributor; CPU interface (GICv2 only) */
    uint64_t gicr_base, gicr_size;              /* redistributor frames (GICv3 only; the whole range the firmware describes) */
    uint32_t uart_kind; uint64_t uart_base;
    uint32_t uart_intid;                        /* the serial port's interrupt as a GIC number (an SPI: 32 + n; 33 on QEMU virt), 0 if the firmware does not say */
    uint64_t msi_base;                          /* a GICv2m MSI frame (PCI message-signalled interrupts on a GICv2): its register base; the SPI range is read from the frame itself */
    uint32_t psci;                              /* how to call the firmware's power interface (PSCI) to start processors: PLAT_PSCI_* */
    uint32_t ncpu; uint64_t cpu_mpidr[PLAT_MAX_CPUS];   /* the enabled processors' MPIDR affinity values (Aff3:Aff2:Aff1:Aff0), the boot processor included; PLAT_SMP needs PSCI and at least one */
    uint32_t timer_intid;                       /* the non-secure EL1 physical timer, as a GIC interrupt number (a PPI: 16 + 14 = 30 on QEMU virt) */
} caldera_platform;
#endif
