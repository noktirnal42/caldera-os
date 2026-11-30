#ifndef CALDERA_ARM64_COMPOSITOR_TASK_H
#define CALDERA_ARM64_COMPOSITOR_TASK_H
#include "../../../bootloader/uefi.h"
#include "pmm.h"
/* The live desktop on AArch64: finds the virtio-input devices (keyboard, mouse, tablet) on the virtio-mmio bus, and runs the compositor as a kernel task
 * (about 100 frames a second at most): events -> input_core -> compositor -> back buffer -> framebuffer. Returns 0 immediately, without touching the
 * screen, if there is no input device or no usable framebuffer; otherwise it never returns. `log` writes a line to the serial console. */
int caldera_compositor_run(caldera_pmm *pmm, const CALDERA_HANDOFF *h, void (*log)(const char *));
#endif
