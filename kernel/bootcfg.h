#ifndef CALDERA_BOOTCFG_H
#define CALDERA_BOOTCFG_H
#include <stddef.h>
#include <stdint.h>
/* A/B boot slots on the EFI System Partition (docs/UPDATES.md, "Kernel and boot-loader updates"). Pure, freestanding policy shared by the UEFI loader,
 * the updater and host tests.
 *
 * \EFI\CALDERA\KERNELA.BIN and KERNELB.BIN are two complete kernels; \EFI\CALDERA\BOOT.CFG says which one boots:
 *   caldera-boot 1
 *   active A              the slot that is known to work
 *   trial B               optional: a freshly staged slot being tried
 *   tries 3               optional: boots of the trial slot still allowed
 *   failed B              optional: the last trial that was rolled back (information)
 *   hash A <64 hex>       optional: SHA-256 the loader requires of that slot's file (a corrupt or swapped file is never booted)
 * Boot rule: with a trial slot and tries left, boot it and spend one try BEFORE jumping (so a kernel that hangs or crashes uses itself up);
 * with no tries left the trial is abandoned and the active slot boots; a slot that fails to load or verify is abandoned the same way.
 * The new system calls confirm() when it has proven itself healthy, which makes the trial slot the active one. A missing or unreadable
 * BOOT.CFG means "active A". */
#define BOOTCFG_MAX_BYTES 512u
#define BOOTCFG_MAX_TRIES 9u
typedef struct {
    char active, trial, failed;                 /* 'A' or 'B'; trial/failed 0 when absent */
    unsigned tries;
    int has_hash[2]; uint8_t hash[2][32];
} caldera_bootcfg;
enum { BOOTCFG_OK = 0, BOOTCFG_E_SYNTAX = -1, BOOTCFG_E_HEADER = -2, BOOTCFG_E_VALUE = -3, BOOTCFG_E_TOO_BIG = -4, BOOTCFG_E_MISSING = -5 };
void bootcfg_default(caldera_bootcfg *c);                                   /* active A, nothing else */
int bootcfg_parse(const char *text, size_t length, caldera_bootcfg *c);
size_t bootcfg_format(const caldera_bootcfg *c, char *out, size_t capacity);    /* length, or 0 if it does not fit */
typedef struct { char slot; int trial; int must_write; } bootcfg_choice;
/* Decide which slot to boot and update *c accordingly (spend a try, or abandon an exhausted trial). must_write: persist *c before booting. */
bootcfg_choice bootcfg_choose(caldera_bootcfg *c);
/* The chosen slot could not be loaded or did not match its hash. Returns the next slot to try (0 for none) and updates *c (must be persisted). */
char bootcfg_slot_failed(caldera_bootcfg *c, char slot);
/* The running system is healthy: if it booted the trial slot, make it the active one. Returns 1 if the config changed. */
int bootcfg_confirm(caldera_bootcfg *c, char slot);
/* Prepare a trial of `slot` (which must not be the active one) with the given kernel hash and number of tries. 0 on success. */
int bootcfg_stage(caldera_bootcfg *c, char slot, const uint8_t hash[32], unsigned tries);
const char *bootcfg_error(int code);
#endif
