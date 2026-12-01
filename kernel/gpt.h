#ifndef CALDERA_GPT_H
#define CALDERA_GPT_H
#include "blockdev.h"

#define CALDERA_GPT_MAX_PARTITIONS 16u
typedef struct {
    UINT8 type_guid[16], unique_guid[16];   /* mixed-endian as stored on disk */
    UINT64 first_lba, last_lba;
    UINT64 attributes;
    char name[37];                          /* ASCII rendering of the UTF-16 name */
} caldera_gpt_partition;
typedef struct { UINT32 count; int used_backup; caldera_gpt_partition parts[CALDERA_GPT_MAX_PARTITIONS]; } caldera_gpt;

enum { GPT_OK = 0, GPT_E_IO = -1, GPT_E_NOT_GPT = -2, GPT_E_CORRUPT = -3, GPT_E_ARG = -4 };
/* Read and validate the GPT (protective MBR, header and entry-array CRC32s, partition bounds and overlaps). If the
 * primary copy is damaged, the backup at the end of the disk is used and `used_backup` is set. */
int caldera_gpt_read(const caldera_blockdev *dev, caldera_gpt *out);
UINT32 caldera_crc32(const void *data, UINT64 length);
/* Which partition is which: the EFI System Partition is the first one of the ESP type GUID (else partition 0, for the older single-partition images), the system volume the first one of any other type
 * (else partition 0 too, when every partition is of the ESP type as in the test images). Both return an index into out->parts, or -1 for an empty table. */
int caldera_gpt_esp_index(const caldera_gpt *g);
int caldera_gpt_system_index(const caldera_gpt *g);
#endif
