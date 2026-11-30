#include "blockdev.h"

int caldera_blockdev_read(const caldera_blockdev *dev, UINT64 sector, UINT32 count, void *buffer) {
    if (!dev || !dev->read || !buffer || count == 0 || sector >= dev->sectors || count > dev->sectors - sector) return -1;
    return dev->read(dev->ctx, sector, count, buffer);
}

int caldera_blockdev_write(const caldera_blockdev *dev, UINT64 sector, UINT32 count, const void *buffer) {
    if (!dev || !dev->write || !buffer || count == 0 || sector >= dev->sectors || count > dev->sectors - sector) return -1;
    return dev->write(dev->ctx, sector, count, buffer);
}

static int view_read(void *ctx, UINT64 sector, UINT32 count, void *buffer) {
    caldera_blockview *v = ctx;
    return caldera_blockdev_read(v->parent, v->start + sector, count, buffer);
}
static int view_write(void *ctx, UINT64 sector, UINT32 count, const void *buffer) {
    caldera_blockview *v = ctx;
    return caldera_blockdev_write(v->parent, v->start + sector, count, buffer);
}

int caldera_blockdev_window(caldera_blockdev *out, caldera_blockview *storage, const caldera_blockdev *parent, UINT64 start, UINT64 sectors) {
    if (!out || !storage || !parent || sectors == 0 || start >= parent->sectors || sectors > parent->sectors - start) return 0;
    storage->parent = parent;
    storage->start = start;
    out->ctx = storage;
    out->read = view_read;
    out->write = parent->write ? view_write : 0;
    out->sectors = sectors;
    return 1;
}
