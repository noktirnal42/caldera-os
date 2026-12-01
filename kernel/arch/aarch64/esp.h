#ifndef CALDERA_ARM64_ESP_H
#define CALDERA_ARM64_ESP_H
#include "pmm.h"
#include "../../bootcfg.h"
/* The EFI System Partition as seen from the running kernel: a virtio-blk disk reached over PCI (kernel/arch/aarch64/virtio_pci.c), its FAT file
 * system, and the A/B boot slot configuration (kernel/bootcfg.h). This is what lets the system stage a new kernel into the inactive slot and confirm a
 * trial boot from inside, with no host tool. QEMU virt only (fixed ECAM address). */
int caldera_esp_init(caldera_pmm *pmm, UINT64 ecam_base, UINT64 ecam_size);   /* the window the loader found in the device tree; 0 falls back to QEMU virt's address */                       /* find the disk, mount the FAT; 1 if the ESP is usable (and writable) */
int caldera_esp_available(void);
int caldera_esp_stage_reached(void);                          /* how far init got: 1 PCI map, 2 enumerated, 3 found, 4 attached, 5 block device up, 6 mounted */
unsigned caldera_esp_pci_devices(void);
int caldera_esp_read_cfg(caldera_bootcfg *cfg);               /* 1 if BOOT.CFG existed and parsed (otherwise *cfg is the default) */
/* Write `kernel` (len bytes) to the inactive slot's file, then put that slot on trial with `tries` boots. *slot receives 'A' or 'B'. 0 or a negative error. */
int caldera_esp_stage(const void *kernel, UINT32 len, unsigned tries, char *slot);
/* Boot-loader self-update: verify + replace \EFI\BOOT\BOOTAA64.EFI, keeping \EFI\BOOT\BOOTAA64.BAK. `img` is a complete EFI application; `len` 512 B to 1 MiB. 0 or negative error. */
int caldera_esp_stage_loader(const void *img, UINT32 len);
int caldera_esp_confirm(char running_slot);                   /* 1 if the config changed (the trial became active) */
void caldera_esp_shutdown(void);
struct caldera_fat; struct caldera_fat *caldera_esp_fs(void);
#include "../../gpt.h"
int caldera_esp_prepare_slots(struct caldera_fat *f);                      /* make a volume's ESP start in the A/B slot layout (the installer uses it on the new ESP) */
const caldera_blockdev *caldera_esp_disk(const caldera_gpt **table);   /* the whole ESP disk and its partition table (shared, request-at-a-time safe), or 0 if the ESP is not on a GPT disk */          /* the mounted EFI System Partition (for the installer to copy from), or 0 */
/* What the loader told us. */
void caldera_boot_set_slot(char slot, int trial);
char caldera_boot_slot(void);
int caldera_boot_is_trial(void);
#endif
