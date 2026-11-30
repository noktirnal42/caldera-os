#ifndef CALDERA_ARM64_IRQ_H
#define CALDERA_ARM64_IRQ_H
#include "../../../bootloader/uefi.h"

/* GICv2 interrupt layer for QEMU virt (distributor 0x08000000, CPU interface 0x08010000), one CPU.
 * Each interrupt id has a handler with two phases: `pre` runs before the interrupt is completed (acknowledge
 * the device so a level-triggered line drops; keep it short) and `post` runs after, and may switch tasks.
 * Both run with IRQs masked. Interrupts nobody registered for are counted, and an endless storm of them
 * shuts the controller down instead of starving the kernel. */
#define CALDERA_IRQ_MAX 256u
typedef void (*caldera_irq_fn)(void *ctx);

void caldera_irq_init(void);                                      /* idempotent: bring the controller to a known, quiet state */
int caldera_irq_register(UINT32 id, caldera_irq_fn pre, caldera_irq_fn post, void *ctx); /* 0 if taken or out of range */
void caldera_irq_unregister(UINT32 id);
/* Route and enable an interrupt: SPIs (id >= 32) go to CPU 0 at a default priority; `edge` selects edge or level
 * triggering for SPIs. Returns 0 for ids that cannot be configured. */
int caldera_irq_enable(UINT32 id, int edge);
void caldera_irq_disable(UINT32 id);
UINT64 caldera_irq_count(UINT32 id);                               /* handled interrupts for an id */
UINT64 caldera_irq_unexpected(void);
UINT64 caldera_irq_spurious(void);
void caldera_irq_dispatch(void);                                   /* called from the exception vector */
#endif
