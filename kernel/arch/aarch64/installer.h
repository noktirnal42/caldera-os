#ifndef CALDERA_ARM64_INSTALLER_H
#define CALDERA_ARM64_INSTALLER_H
#include "pmm.h"
#include "../../fat.h"
/* The kernel's installer (groundwork: no user interface yet). At desktop start, when a virtio disk is attached whose first sector begins with "CALDERA-INSTALL-TARGET" and whose sector 0 (after that
 * marker) and sector 1 are otherwise zero, the running system is installed onto it with the engine in kernel/install.c: a GPT with an EFI System Partition and a system partition, both FAT32, filled with
 * copies of the running system's ESP (when it could be mounted) and system volume, and checked. A disk without the marker is never touched, and neither is the disk the system runs from (`skip_ctx`).
 * Progress and the result go to the serial log ("installer: ..."). Returns 1 if an installation ran and succeeded, 0 if there was nothing to do or it failed. */
int caldera_installer_run(caldera_pmm *pmm, caldera_fat *system, const void *skip_ctx, void (*log)(const char *a, const char *b));
#endif
