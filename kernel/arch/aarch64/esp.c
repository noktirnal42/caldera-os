#include "esp.h"
#include "pci.h"
#include "virtio_pci.h"
#include "virtio_blk.h"
#include "../../fat.h"
#include "../../gpt.h"
#include "../../crypto/sha256.h"

#define CFG_PATH "/EFI/CALDERA/BOOT.CFG"
static caldera_vpci vpci; static caldera_vblk vb; static caldera_blockdev disk, part; static caldera_blockview view; static caldera_fat fs;
static int ready, writable, last_stage; static unsigned seen_devices;
int caldera_esp_stage_reached(void) { return last_stage; }
unsigned caldera_esp_pci_devices(void) { return seen_devices; } static char running = 'A'; static int running_trial;

static int bd_read(void *ctx, UINT64 s, UINT32 n, void *b) { return caldera_vblk_read(ctx, s, n, b); }
static int bd_write(void *ctx, UINT64 s, UINT32 n, const void *b) { return caldera_vblk_write(ctx, s, n, b); }

void caldera_boot_set_slot(char slot, int trial) { running = slot == 'B' ? 'B' : 'A'; running_trial = trial; }
char caldera_boot_slot(void) { return running; }
int caldera_boot_is_trial(void) { return running_trial; }
int caldera_esp_available(void) { return ready && writable; }

int caldera_esp_init(caldera_pmm *pmm) {
    ready = 0;
    last_stage = 1;
    if (!caldera_pci_init(CALDERA_PCI_ECAM_HIGH, CALDERA_PCI_ECAM_HIGH_SIZE)) return 0;
    seen_devices = caldera_pci_count(); last_stage = 2;
    caldera_pci_dev d;
    if (!caldera_pci_find(0x1af4, 0x1042, 0, &d)) return 0;                                 /* virtio-blk, modern */
    last_stage = 3;
    if (!caldera_vpci_attach(&d, &vpci)) return 0;
    last_stage = 4;
    if (caldera_vblk_init(&vb, &CALDERA_VPCI_OPS, &vpci, pmm) != VBLK_OK) return 0;
    last_stage = 5;
    disk = (caldera_blockdev){ &vb, bd_read, vb.read_only ? 0 : bd_write, vb.capacity };
    caldera_gpt gpt;
    const caldera_blockdev *dev = &disk;
    if (caldera_gpt_read(&disk, &gpt) == GPT_OK && gpt.count >= 1) {                         /* a GPT disk: the first partition is the ESP */
        if (!caldera_blockdev_window(&part, &view, &disk, gpt.parts[0].first_lba, gpt.parts[0].last_lba - gpt.parts[0].first_lba + 1)) return 0;
        dev = &part;
    }                                                                                         /* else: a bare FAT volume (a superfloppy image) */
    if (caldera_fat_mount(&fs, dev) != FAT_OK) return 0;
    last_stage = 6;
    ready = 1; writable = !vb.read_only && !fs.read_only;
    return 1;
}
void caldera_esp_shutdown(void) { if (ready) { caldera_vblk_shutdown(&vb); ready = 0; } }

int caldera_esp_read_cfg(caldera_bootcfg *cfg) {
    static char text[BOOTCFG_MAX_BYTES + 1]; UINT32 got = 0;
    bootcfg_default(cfg);
    if (!ready || caldera_fat_read(&fs, CFG_PATH, 0, text, BOOTCFG_MAX_BYTES, &got) != FAT_OK || got == 0) return 0;
    if (bootcfg_parse(text, got, cfg) != BOOTCFG_OK) { bootcfg_default(cfg); return 0; }
    return 1;
}
static int write_cfg(const caldera_bootcfg *cfg) {
    static char text[BOOTCFG_MAX_BYTES + 1];
    UINT32 n = (UINT32)bootcfg_format(cfg, text, sizeof text); if (!n) return -1;
    int r = caldera_fat_write_file(&fs, CFG_PATH, text, n);
    return r == FAT_OK && caldera_vblk_flush(&vb) == VBLK_OK ? 0 : -2;
}

int caldera_esp_stage(const void *kernel, UINT32 len, unsigned tries, char *slot) {
    if (!caldera_esp_available()) return -1;
    if (!kernel || len < 64 || len > 0x80000 || tries < 1 || tries > BOOTCFG_MAX_TRIES) return -2;       /* the loader refuses kernels over 512 KiB too */
    caldera_bootcfg cfg; int had = caldera_esp_read_cfg(&cfg);
    if (!had) {                                                                                           /* first use: slot A is the legacy KERNEL.BIN; record it with its hash */
        static UINT8 chunk[4096]; caldera_sha256_ctx c; caldera_sha256_init(&c); UINT64 off = 0; UINT32 got = 0; caldera_fat_info info;
        if (caldera_fat_stat(&fs, "/EFI/CALDERA/KERNEL.BIN", &info) != FAT_OK) return -3;
        UINT32 lenA = info.size;
        /* slot A must exist as KERNELA.BIN for the loader's slot logic: the legacy file is copied below */
        for (; off < lenA; off += got) { if (caldera_fat_read(&fs, "/EFI/CALDERA/KERNEL.BIN", off, chunk, sizeof chunk, &got) != FAT_OK || !got) return -3; caldera_sha256_update(&c, chunk, got); }
        UINT8 h[32]; caldera_sha256_final(&c, h);
        cfg.has_hash[0] = 1; for (int i = 0; i < 32; ++i) cfg.hash[0][i] = h[i];
        /* copy KERNEL.BIN to KERNELA.BIN in 4 KiB pieces */
        caldera_fat_remove(&fs, "/EFI/CALDERA/KERNELA.BIN");
        if (caldera_fat_write_file(&fs, "/EFI/CALDERA/KERNELA.BIN", "", 0) != FAT_OK) return -3;
        for (off = 0; off < lenA; off += got) { UINT32 w = 0; if (caldera_fat_read(&fs, "/EFI/CALDERA/KERNEL.BIN", off, chunk, sizeof chunk, &got) != FAT_OK || !got) return -3; if (caldera_fat_write_at(&fs, "/EFI/CALDERA/KERNELA.BIN", off, chunk, got, &w) != FAT_OK || w != got) return -3; }
    }
    char target = cfg.active == 'A' ? 'B' : 'A';
    UINT8 digest[32]; caldera_sha256(kernel, len, digest);
    char path[] = "/EFI/CALDERA/KERNELX.BIN"; path[19] = target;
    if (caldera_fat_write_file(&fs, path, kernel, len) != FAT_OK) return -4;
    if (bootcfg_stage(&cfg, target, digest, tries) != 0) return -5;
    if (write_cfg(&cfg) != 0) return -6;
    if (slot) *slot = target;
    return 0;
}

int caldera_esp_confirm(char slot) {
    if (!caldera_esp_available()) return 0;
    caldera_bootcfg cfg; if (!caldera_esp_read_cfg(&cfg)) return 0;
    if (!bootcfg_confirm(&cfg, slot)) return 0;
    return write_cfg(&cfg) == 0;
}
