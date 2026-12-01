#ifndef CALDERA_FATFMT_H
#define CALDERA_FATFMT_H
#include "blockdev.h"
/* Creating a FAT32 volume (the installer's second step) on a block device, usually a window onto one partition: boot sector with its backup, FSInfo, two FATs and an empty root directory, using
 * the sizes Microsoft's specification gives (reserved area 32 sectors, cluster size by volume size, FAT size from the standard formula). A volume needs at least 65525 clusters to be FAT32; with one
 * sector per cluster that is about 33.6 MB, so smaller devices are refused (FATFMT_E_SMALL). The volume ID and label are the caller's (the label is up to 11 ASCII characters, upper case). */
#define CALDERA_FATFMT_SCRATCH (16u * CALDERA_SECTOR_BYTES)     /* bytes the caller must provide */
enum { FATFMT_OK = 0, FATFMT_E_ARG = -1, FATFMT_E_SMALL = -2, FATFMT_E_IO = -3, FATFMT_E_LARGE = -4 };
int caldera_fat32_format(const caldera_blockdev *dev, UINT32 hidden_sectors, const char *label, UINT32 volume_id, UINT8 *scratch);
#endif
