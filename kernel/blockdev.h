#ifndef CALDERA_BLOCKDEV_H
#define CALDERA_BLOCKDEV_H
#include "../bootloader/uefi.h"

/* A random-access device of 512-byte sectors. Drivers (virtio-blk, an in-memory image in tests) fill in the
 * callbacks; filesystems and the partition code only ever see this. Callbacks return 0 on success. */
#define CALDERA_SECTOR_BYTES 512u
typedef struct caldera_blockdev {
    void *ctx;
    int (*read)(void *ctx, UINT64 sector, UINT32 count, void *buffer);
    int (*write)(void *ctx, UINT64 sector, UINT32 count, const void *buffer);  /* null if read-only */
    UINT64 sectors;
} caldera_blockdev;

/* A window onto part of another device: sector 0 of the view is `start` in the parent. Rejects windows outside the parent. */
typedef struct { const caldera_blockdev *parent; UINT64 start; } caldera_blockview;
int caldera_blockdev_window(caldera_blockdev *out, caldera_blockview *storage, const caldera_blockdev *parent, UINT64 start, UINT64 sectors);
int caldera_blockdev_read(const caldera_blockdev *dev, UINT64 sector, UINT32 count, void *buffer);   /* range-checked */
int caldera_blockdev_write(const caldera_blockdev *dev, UINT64 sector, UINT32 count, const void *buffer);
#endif
