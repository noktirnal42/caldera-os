#ifndef CALDERA_ARM64_DESKTOP_SHOW_H
#define CALDERA_ARM64_DESKTOP_SHOW_H
#include "../../../bootloader/uefi.h"
/* Draw the desktop preview scene (kernel/gfx/desktop.c) on the firmware-provided framebuffer. Returns 1 if the framebuffer description was usable. */
int caldera_desktop_show(const CALDERA_HANDOFF *h);
#endif
