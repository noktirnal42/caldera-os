#ifndef CALDERA_ARM64_INSTALLER_H
#define CALDERA_ARM64_INSTALLER_H
#include "pmm.h"
#include "../../fat.h"
#include "../../abi.h"
/* The kernel's installer. It writes only to a virtio disk that is not the one the system runs from and that is BLANK (sectors 0 and 1 all zero, or sector 0 holding only the marker "CALDERA-INSTALL-TARGET"),
 * writable, and at least 76 MiB: a disk with anything on it is never offered and never touched. Two ways in:
 *  - at desktop start, a disk carrying the marker is installed onto at once (the unattended mode the QEMU tests use): caldera_installer_run;
 *  - the installer program (user/install.c, needs CALDERA_CAP_INSTALL, syscall INSTALL) lists the blank disks, and starts an installation on the one the person chose; the copy then runs as a kernel task
 *    while the program polls its progress. Reads of the running system's volumes are done with interrupts masked, so they cannot interleave with a program's file system calls.
 * Progress and the result go to the serial log ("installer: ...") and to the status structure. */
void caldera_installer_attach(caldera_pmm *pmm, caldera_fat *system, const void *skip_ctx);        /* what the running system is, and the disk it must not touch */
int caldera_installer_run(caldera_pmm *pmm, caldera_fat *system, const void *skip_ctx, void (*log)(const char *a, const char *b));   /* marker mode; 1 if an installation ran and succeeded */
INT64 caldera_installer_syscall(UINT32 op, void *buf, UINT64 arg);                                    /* CALDERA_SYS_INSTALL's work */
#endif
