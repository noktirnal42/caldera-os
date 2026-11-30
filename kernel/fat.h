#ifndef CALDERA_FAT_H
#define CALDERA_FAT_H
#include "blockdev.h"

/* FAT32 with long file names. 512-byte sectors, one or two FAT copies, ASCII file names for creation (long names
 * are decoded to UTF-8 when read). No heap: all state is in the mount structure. Not safe for concurrent use: callers
 * serialise (one mount, one user at a time), and there is no journal, so a crash mid-write can leak clusters
 * (caldera_fat_check finds them). Written to be portable: it only needs a caldera_blockdev. */
enum { FAT_OK = 0, FAT_E_IO = -1, FAT_E_FORMAT = -2, FAT_E_NOTFOUND = -3, FAT_E_EXISTS = -4, FAT_E_NOTDIR = -5, FAT_E_ISDIR = -6,
       FAT_E_NAME = -7, FAT_E_FULL = -8, FAT_E_NOTEMPTY = -9, FAT_E_ARG = -10, FAT_E_CORRUPT = -11, FAT_E_UNSUPPORTED = -12, FAT_E_READONLY = -13 };

#define CALDERA_FAT_NAME_MAX 255u
#define CALDERA_FAT_ATTR_DIR 0x10u
typedef struct {
    char name[CALDERA_FAT_NAME_MAX + 1];   /* long name if present, else the short name as 8.3 */
    UINT32 size;
    UINT8 attr;
    UINT32 first_cluster;
} caldera_fat_info;

typedef struct caldera_fat {
    const caldera_blockdev *dev;
    UINT32 sectors_per_cluster, reserved_sectors, fat_count, fat_sectors, root_cluster, cluster_count, fsinfo_sector;
    UINT64 fat_start, data_start;
    UINT32 next_free_hint;
    int dirty_fsinfo, read_only;
    UINT8 fat_cache[512];                  /* one cached FAT sector, kept write-through */
    UINT64 fat_cache_sector;
    UINT16 date, time;                     /* stamped on files this driver writes (FAT encoding) */
} caldera_fat;

typedef struct { UINT64 files, directories, used_clusters, free_clusters; } caldera_fat_report;
typedef int (*caldera_fat_list_fn)(void *ctx, const caldera_fat_info *info);   /* return nonzero to stop */

int caldera_fat_mount(caldera_fat *fs, const caldera_blockdev *dev);
/* Paths are absolute with '/' separators; names match case-insensitively. */
int caldera_fat_stat(caldera_fat *fs, const char *path, caldera_fat_info *info);
int caldera_fat_list(caldera_fat *fs, const char *dir, caldera_fat_list_fn fn, void *ctx);
/* Read up to `length` bytes from `offset`; *done is the count actually read (0 at or past the end). */
int caldera_fat_read(caldera_fat *fs, const char *path, UINT64 offset, void *buffer, UINT32 length, UINT32 *done);
/* Create the file, or replace its contents. The new data is written before the old chain is released. */
int caldera_fat_write_file(caldera_fat *fs, const char *path, const void *data, UINT32 length);
/* Write `length` bytes at `offset` of an existing file: overwrite in place, extend it, or write past the end (the gap reads as
 * zeros). New clusters are zeroed and linked; if space runs out nothing is changed. *written is the byte count (0 on error).
 * Offsets and sizes are limited to 4 GiB - 1. */
int caldera_fat_write_at(caldera_fat *fs, const char *path, UINT64 offset, const void *data, UINT32 length, UINT32 *written);
int caldera_fat_mkdir(caldera_fat *fs, const char *path);
int caldera_fat_remove(caldera_fat *fs, const char *path);   /* a file or an empty directory */
/* Walk the whole tree and the FAT: cluster chains match sizes, no cluster is used twice or leaked, the FAT copies agree. */
int caldera_fat_check(caldera_fat *fs, UINT8 *scratch, UINT64 scratch_bytes, caldera_fat_report *report);
#endif
