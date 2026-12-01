#ifndef CALDERA_ARM64_SMP_H
#define CALDERA_ARM64_SMP_H
#include "../../../bootloader/uefi.h"
/* Starting the other processors (groundwork). When the firmware lists more than one processor and a PSCI conduit, the boot processor asks the firmware to start each of the others (PSCI CPU_ON). Each one
 * switches on its MMU with the boot processor's page tables, announces itself, and PARKS (wfe with interrupts masked). The kernel's scheduler, locks and drivers still assume ONE processor: nothing is
 * scheduled on the parked ones. Returns how many processors are online (the boot processor included); *listed is how many the firmware lists. */
unsigned caldera_smp_start(unsigned *listed, void (*log)(const char *line));
#endif
