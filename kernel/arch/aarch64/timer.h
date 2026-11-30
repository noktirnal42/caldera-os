#ifndef CALDERA_ARM64_TIMER_H
#define CALDERA_ARM64_TIMER_H
#include "../../../bootloader/uefi.h"
UINT64 caldera_counter_frequency(void);
UINT64 caldera_counter_read(void);
int caldera_counter_test(void);

/* Periodic tick from the EL1 physical timer (PPI 30) via a QEMU-virt GICv2 at fixed addresses, one CPU.
 * start() programs the GIC and timer but leaves the CPU's IRQ mask alone; the caller unmasks.
 * The hook runs in IRQ context after the interrupt is acknowledged and completed, and may context
 * switch away. hz must be 10..1000. Returns 0 on bad arguments or if already running. */
typedef void (*caldera_tick_hook)(void);
int caldera_timer_start(UINT32 hz, caldera_tick_hook hook);
void caldera_timer_stop(void);
UINT64 caldera_timer_ticks(void);        /* interrupts handled since the last start */
UINT64 caldera_timer_unexpected(void);   /* interrupts other than the timer (spurious ones excluded) */

int caldera_timer_irq_test(void);
UINT64 caldera_timer_debug(unsigned index);
#endif
