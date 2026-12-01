#ifndef CALDERA_INSTALL_H
#define CALDERA_INSTALL_H
#include "fat.h"
#include "fatfmt.h"
#include "gptw.h"
/* The installer's engine (pure: block devices and FAT volumes in, a finished disk out): partition a blank disk (GPT with an EFI System Partition and a Caldera system partition), format both as FAT32, copy the
 * running system's two volumes onto them (the ESP: loader, kernel slots and BOOT.CFG; the system volume: every program, configuration and data file), and check both volumes. Nothing here touches hardware or the
 * network; the kernel's installer (kernel/arch/aarch64/installer.c) feeds it a virtio disk, the host test an in-memory one. A tree copy keeps names (long names included), sizes, bytes and modification times.
 * Limits: paths of at most 511 characters and folders nested at most 5 levels below the root (a copy started at "/" lists up to 6 levels). Directories of any size work (they are read in batches of 16 entries, which are all processed before the next batch; the source is never changed meanwhile). */
#define CALDERA_INSTALL_ESP_SECTORS (40u * 2048u)              /* the ESP is 40 MiB (the smallest size that is FAT32 with one sector per cluster, plus room) */
#define CALDERA_INSTALL_MIN_SECTORS (2048u + 40u * 2048u + 36u * 2048u + 2048u)   /* alignment + ESP + a 36 MiB system volume + the backup table's area */
#define CALDERA_INSTALL_BATCH 16u
#define CALDERA_INSTALL_PATH 512u
#define CALDERA_INSTALL_DEPTH 6u
enum { INST_OK = 0, INST_E_ARG = -1, INST_E_SMALL = -2, INST_E_GPT = -3, INST_E_FORMAT = -4, INST_E_MOUNT = -5, INST_E_COPY = -6, INST_E_NAME = -7, INST_E_CHECK = -8, INST_E_DEEP = -10 };
typedef struct { char name[CALDERA_FAT_NAME_MAX + 1]; UINT32 size; UINT16 wdate, wtime; UINT8 is_dir; } caldera_install_ent;
typedef struct { caldera_install_ent e[CALDERA_INSTALL_BATCH]; UINT32 n, skip; } caldera_install_level;
typedef struct {
    UINT8 gpt[CALDERA_GPTW_SCRATCH]; UINT8 fmt[CALDERA_FATFMT_SCRATCH]; UINT8 copy[32768];
    caldera_install_level lv[CALDERA_INSTALL_DEPTH];
    caldera_fat dst[2]; caldera_blockdev part[2]; caldera_blockview view[2];
    int (*finish_esp)(caldera_fat *esp);                              /* optional: called on the new ESP after it was copied (0 = fine); the kernel starts it in the A/B slot layout here */
    int (*finish_sys)(caldera_fat *sys);                              /* optional: called on the new system volume after it was copied (0 = fine) */
    int (*skip)(const char *path);                                     /* optional: return 1 to leave a path (a file or a whole folder) out of the copy */
    void (*enter)(void *); void (*leave)(void *); void *hook_ctx;     /* optional: called around every read of a SOURCE volume, which other users of the volume may be using (the kernel masks interrupts) */
} caldera_install_work;                                           /* the caller provides this much memory (about 90 KB) */
typedef struct {
    UINT64 esp_first, esp_last, sys_first, sys_last;              /* the partitions, in sectors */
    UINT32 files[2], dirs[2]; UINT64 bytes[2];                    /* copied to the ESP [0] and the system volume [1] */
    char failed[CALDERA_INSTALL_PATH];                                             /* the path being copied when something failed */
    volatile int stage;                                           /* updated live; 1 layout, 2 GPT, 3 format, 4 mount, 5 copy ESP, 6 copy system, 7 check */
    int detail;                                                   /* the underlying driver's error code */
} caldera_install_report;
/* Where the two partitions go on a disk of `total` sectors: 1 MiB aligned, the ESP first. INST_OK or INST_E_SMALL. */
int caldera_install_layout(UINT64 total, UINT64 *esp_first, UINT64 *esp_last, UINT64 *sys_first, UINT64 *sys_last);
/* Copy a whole tree from `src` to `dst` (both mounted), the directory `path` ("/" for everything). */
int caldera_install_copy_tree(caldera_fat *src, caldera_fat *dst, const char *path, caldera_install_work *w, unsigned depth, UINT32 *files, UINT32 *dirs, UINT64 *bytes, caldera_install_report *r);
/* Partition, format, copy and check. `src_esp` may be null (the ESP is then left with only its folders). The GUIDs and volume IDs are the caller's (the kernel takes them from its random source).
 * `check` must hold at least total/8 + 1 bytes (the scratch space of the volume check). On failure the report says which step and path. */
int caldera_install_system(const caldera_blockdev *target, const UINT8 disk_guid[16], const UINT8 esp_guid[16], const UINT8 sys_guid[16], UINT32 esp_volume_id, UINT32 sys_volume_id,
                           caldera_fat *src_esp, caldera_fat *src_sys, caldera_install_work *w, UINT8 *check, UINT64 check_bytes, caldera_install_report *r);
#endif
