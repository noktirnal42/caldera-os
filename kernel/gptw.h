#ifndef CALDERA_GPTW_H
#define CALDERA_GPTW_H
#include "gpt.h"
/* Writing a GUID partition table (the installer's first step): a protective MBR, the primary header and its 128-entry array at LBA 1 and 2, and the backup array and header at the end of the disk, with CRC-32s over
 * both. The disk is made of 512-byte sectors; the first usable sector is 34 and the last is total - 34 (the layout every tool uses, and the one caldera_gpt_read and the loader's firmware expect). */
#define CALDERA_GPTW_SCRATCH 16384u           /* bytes the caller must provide: the 128 x 128-byte entry array */
enum { GPTW_OK = 0, GPTW_E_ARG = -1, GPTW_E_RANGE = -2, GPTW_E_OVERLAP = -3, GPTW_E_IO = -4 };
/* Write the table for `count` (1..CALDERA_GPT_MAX_PARTITIONS) partitions given by type_guid, unique_guid (both non-zero, as stored on disk), first_lba, last_lba, attributes and an ASCII name of at most 36 printable
 * characters. Partitions must lie inside the usable range and must not overlap. The backup copy is written first and the protective MBR last, so a write that is cut short never looks like a finished table. */
int caldera_gpt_format(const caldera_blockdev *dev, const UINT8 disk_guid[16], const caldera_gpt_partition *parts, UINT32 count, UINT8 *scratch);
#endif
