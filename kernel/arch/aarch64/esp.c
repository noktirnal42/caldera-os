#include "esp.h"
#include "pci.h"
#include "virtio_pci.h"
#include "virtio_blk.h"
#include "virtio_bus.h"
#include "../../fat.h"
#include "../../gpt.h"
#include "../../crypto/sha256.h"
#include "task.h"

#define CFG_PATH "/EFI/CALDERA/BOOT.CFG"
static caldera_vpci vpci; static caldera_vblk vb; static caldera_blockdev disk, part; static caldera_blockview view; static caldera_fat fs;
static caldera_gpt esp_gpt; static int have_gpt;
static int ready, writable, last_stage; static unsigned seen_devices;
int caldera_esp_stage_reached(void) { return last_stage; }
unsigned caldera_esp_pci_devices(void) { return seen_devices; } static char running = 'A'; static int running_trial;

/* The ESP's disk can also hold the system volume (an installed disk: ESP + system partition on one device), so two users share this one driver instance. The driver takes one request at a time and says
 * VBLK_E_BUSY to a second one; both callbacks wait their turn (yielding to the task that has the device) instead of failing. */
static int bd_read(void *ctx, UINT64 s, UINT32 n, void *b) { int r; for (UINT32 i = 0; i < 200000; ++i) { r = caldera_vblk_read(ctx, s, n, b); if (r != VBLK_E_BUSY) return r; caldera_task_yield(); } return r; }
static int bd_write(void *ctx, UINT64 s, UINT32 n, const void *b) { int r; for (UINT32 i = 0; i < 200000; ++i) { r = caldera_vblk_write(ctx, s, n, b); if (r != VBLK_E_BUSY) return r; caldera_task_yield(); } return r; }

void caldera_boot_set_slot(char slot, int trial) { running = slot == 'B' ? 'B' : 'A'; running_trial = trial; }
char caldera_boot_slot(void) { return running; }
int caldera_boot_is_trial(void) { return running_trial; }
int caldera_esp_available(void) { return ready && writable; }
caldera_fat *caldera_esp_fs(void) { return ready ? &fs : 0; }
const caldera_blockdev *caldera_esp_disk(const caldera_gpt **table) { if (!ready || !have_gpt) return 0; if (table) *table = &esp_gpt; return &disk; }

int caldera_esp_init(caldera_pmm *pmm, UINT64 ecam_base, UINT64 ecam_size) {
    ready = 0;
    last_stage = 1;
    if (!ecam_base || !ecam_size) { ecam_base = CALDERA_PCI_ECAM_HIGH; ecam_size = CALDERA_PCI_ECAM_HIGH_SIZE; }
    if (!caldera_pci_init(ecam_base, ecam_size)) return 0;
    seen_devices = caldera_pci_count(); last_stage = 2;
    caldera_pci_dev d;
    if (!caldera_pci_find(0x1af4, 0x1042, 0, &d)) return 0;                                 /* virtio-blk, modern */
    last_stage = 3;
    if (!caldera_vpci_attach(&d, &vpci)) return 0;
    last_stage = 4;
    if (caldera_vblk_init(&vb, &CALDERA_VPCI_OPS, &vpci, pmm) != VBLK_OK) return 0;
    last_stage = 5;
    disk = (caldera_blockdev){ &vb, bd_read, vb.read_only ? 0 : bd_write, vb.capacity };
    const caldera_blockdev *dev = &disk; have_gpt = 0;
    if (caldera_gpt_read(&disk, &esp_gpt) == GPT_OK && esp_gpt.count >= 1) {                  /* a GPT disk: the partition of the ESP type is the ESP (the first partition in older images) */
        have_gpt = 1; int ei = caldera_gpt_esp_index(&esp_gpt);
        if (!caldera_blockdev_window(&part, &view, &disk, esp_gpt.parts[ei].first_lba, esp_gpt.parts[ei].last_lba - esp_gpt.parts[ei].first_lba + 1)) return 0;
        dev = &part;
    }                                                                                         /* else: a bare FAT volume (a superfloppy image) */
    if (caldera_fat_mount(&fs, dev) != FAT_OK) return 0;
    last_stage = 6;
    caldera_vbus_claim_pci(d.bus, d.dev, d.fn);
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

/* Slot A from the legacy layout: copy KERNEL.BIN to KERNELA.BIN on volume `f` and record its SHA-256 in `cfg` (the loader refuses a slot whose file does not match). 0, or -1. */
static int slots_from_legacy(caldera_fat *f, caldera_bootcfg *cfg) {
    static UINT8 chunk[4096]; caldera_sha256_ctx c; caldera_sha256_init(&c); UINT64 off = 0; UINT32 got = 0; caldera_fat_info info;
    if (caldera_fat_stat(f, "/EFI/CALDERA/KERNEL.BIN", &info) != FAT_OK) return -1;
    UINT32 lenA = info.size;
    for (; off < lenA; off += got) { if (caldera_fat_read(f, "/EFI/CALDERA/KERNEL.BIN", off, chunk, sizeof chunk, &got) != FAT_OK || !got) return -1; caldera_sha256_update(&c, chunk, got); }
    UINT8 h[32]; caldera_sha256_final(&c, h);
    cfg->has_hash[0] = 1; for (int i = 0; i < 32; ++i) cfg->hash[0][i] = h[i];
    caldera_fat_remove(f, "/EFI/CALDERA/KERNELA.BIN");
    if (caldera_fat_write_file(f, "/EFI/CALDERA/KERNELA.BIN", "", 0) != FAT_OK) return -1;
    for (off = 0; off < lenA; off += got) { UINT32 w = 0; if (caldera_fat_read(f, "/EFI/CALDERA/KERNEL.BIN", off, chunk, sizeof chunk, &got) != FAT_OK || !got) return -1; if (caldera_fat_write_at(f, "/EFI/CALDERA/KERNELA.BIN", off, chunk, got, &w) != FAT_OK || w != got) return -1; }
    return 0;
}
/* A freshly installed ESP starts in the slot layout: KERNELA.BIN and a BOOT.CFG (active A, its hash) next to the legacy KERNEL.BIN, so the first kernel update is a normal staging with rollback. 0 (also when the
 * volume has no kernel: nothing to record), or -1. */
int caldera_esp_prepare_slots(struct caldera_fat *f) {
    caldera_fat_info info; if (caldera_fat_stat(f, "/EFI/CALDERA/KERNEL.BIN", &info) != FAT_OK) return 0;
    caldera_bootcfg cfg; bootcfg_default(&cfg);
    if (slots_from_legacy(f, &cfg) != 0) return -1;
    static char text[BOOTCFG_MAX_BYTES + 1]; UINT32 n = (UINT32)bootcfg_format(&cfg, text, sizeof text); if (!n) return -1;
    return caldera_fat_write_file(f, CFG_PATH, text, n) == FAT_OK ? 0 : -1;
}

int caldera_esp_stage(const void *kernel, UINT32 len, unsigned tries, char *slot) {
    if (!caldera_esp_available()) return -1;
    if (!kernel || len < 64 || len > 0x80000 || tries < 1 || tries > BOOTCFG_MAX_TRIES) return -2;       /* the loader refuses kernels over 512 KiB too */
    caldera_bootcfg cfg; int had = caldera_esp_read_cfg(&cfg);
    if (!had && slots_from_legacy(&fs, &cfg) != 0) return -3;                                              /* first use: slot A is the legacy KERNEL.BIN; record it with its hash */
    char target = cfg.active == 'A' ? 'B' : 'A';
    UINT8 digest[32]; caldera_sha256(kernel, len, digest);
    char path[] = "/EFI/CALDERA/KERNELX.BIN"; path[19] = target;
    if (caldera_fat_write_file(&fs, path, kernel, len) != FAT_OK) return -4;
    if (bootcfg_stage(&cfg, target, digest, tries) != 0) return -5;
    if (write_cfg(&cfg) != 0) return -6;
    if (slot) *slot = target;
    return 0;
}

/* Boot-loader self-update. Replace /EFI/BOOT/BOOTAA64.EFI with a verified image. There is no atomic rename in the FAT driver, so:
 *   1. write the new image to BOOTAA64.NEW and read it back, byte for byte;
 *   2. back up the current loader to BOOTAA64.BAK and read the backup back, byte for byte;
 *   3. write BOOTAA64.EFI and read it back; on any failure, restore it from BOOTAA64.BAK.
 * The half-written window in step 3 is reduced to a few writes; recovery is manual from BOOTAA64.BAK. The kernel cannot be re-checked by
 * the firmware afterwards; the caller has already authenticated the image (signed manifest + SHA-256). */
#define LOADER_PATH "/EFI/BOOT/BOOTAA64.EFI"
#define LOADER_NEW  "/EFI/BOOT/BOOTAA64.NEW"
#define LOADER_BAK  "/EFI/BOOT/BOOTAA64.BAK"
#define LOADER_MAX  0x100000u

static int file_hash(const char *path, UINT8 out[32], UINT32 *size_out) {
    static UINT8 chunk[4096]; UINT64 off = 0; UINT32 got = 0; caldera_fat_info info; caldera_sha256_ctx c;
    if (caldera_fat_stat(&fs, path, &info) != FAT_OK) return -1;
    caldera_sha256_init(&c);
    for (; off < info.size; off += got) { if (caldera_fat_read(&fs, path, off, chunk, sizeof chunk, &got) != FAT_OK || !got) return -1; caldera_sha256_update(&c, chunk, got); }
    caldera_sha256_final(&c, out); if (size_out) *size_out = info.size; return 0;
}
/* stream-copy src to dst, then compare their SHA-256 hashes */
static int copy_verify(const char *src, const char *dst) {
    static UINT8 in[4096]; caldera_fat_info info; UINT32 got = 0; UINT64 off = 0; UINT32 w = 0;
    if (caldera_fat_stat(&fs, src, &info) != FAT_OK) return -1;
    caldera_fat_remove(&fs, dst);
    if (caldera_fat_write_file(&fs, dst, "", 0) != FAT_OK) return -1;
    for (; off < info.size; off += got) {
        if (caldera_fat_read(&fs, src, off, in, sizeof in, &got) != FAT_OK || !got) return -1;
        if (caldera_fat_write_at(&fs, dst, off, in, got, &w) != FAT_OK || w != got) return -1;
    }
    UINT8 hs[32], hd[32]; UINT32 ns = 0, nd = 0;
    if (file_hash(src, hs, &ns) != 0 || file_hash(dst, hd, &nd) != 0) return -1;
    if (ns != nd) return -1;
    for (int i = 0; i < 32; ++i) if (hs[i] != hd[i]) return -1;
    return 0;
}

int caldera_esp_stage_loader(const void *img, UINT32 len) {
    if (!caldera_esp_available()) return -1;
    if (!img || len < 512 || len > LOADER_MAX) return -2;
    /* hash the incoming image, then write it out and read it back */
    UINT8 want[32]; caldera_sha256(img, len, want);
    caldera_fat_remove(&fs, LOADER_NEW);
    if (caldera_fat_write_file(&fs, LOADER_NEW, img, len) != FAT_OK) return -3;
    UINT8 got[32]; UINT32 n = 0;
    if (file_hash(LOADER_NEW, got, &n) != 0 || n != len) return -4;
    for (int i = 0; i < 32; ++i) if (got[i] != want[i]) return -4;
    /* back up the running loader; refuse to touch it until the backup verifies */
    if (copy_verify(LOADER_PATH, LOADER_BAK) != 0) { caldera_fat_remove(&fs, LOADER_NEW); return -5; }
    /* replace; verify; restore from backup on failure */
    caldera_fat_remove(&fs, LOADER_PATH);
    if (caldera_fat_write_file(&fs, LOADER_PATH, img, len) != FAT_OK || file_hash(LOADER_PATH, got, &n) != 0 || n != len) {
        caldera_fat_remove(&fs, LOADER_PATH);
        copy_verify(LOADER_BAK, LOADER_PATH);
        caldera_vblk_flush(&vb); return -6;
    }
    for (int i = 0; i < 32; ++i) if (got[i] != want[i]) { caldera_fat_remove(&fs, LOADER_PATH); copy_verify(LOADER_BAK, LOADER_PATH); caldera_vblk_flush(&vb); return -6; }
    caldera_fat_remove(&fs, LOADER_NEW);
    return caldera_vblk_flush(&vb) == VBLK_OK ? 0 : -7;
}

int caldera_esp_confirm(char slot) {
    if (!caldera_esp_available()) return 0;
    caldera_bootcfg cfg; if (!caldera_esp_read_cfg(&cfg)) return 0;
    if (!bootcfg_confirm(&cfg, slot)) return 0;
    return write_cfg(&cfg) == 0;
}
