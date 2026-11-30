#ifndef CALDERA_ARM64_FS_TEST_H
#define CALDERA_ARM64_FS_TEST_H
#include "virtio_blk.h"
typedef struct { UINT64 files_verified, bytes_verified, files_written, clusters_free_before, clusters_free_after; UINT32 partitions, stage, fat_error, exec_ok, exec_children; } caldera_fs_report; /* stage: where the test stopped (0 = finished) */
/* Mount the GPT disk's FAT32 partition through the block driver and exercise it on the fixture tree from
 * tests/fat_fixture.py: read and verify files (including a 300 KB one and long names), list a 60-entry
 * directory, then create, replace, grow, mkdir and remove, and check the filesystem's consistency. 1 on success. */
int caldera_fs_test(caldera_vblk *vb, caldera_pmm *pmm, caldera_fs_report *report);
int caldera_disk_is_gpt(caldera_vblk *vb, UINT8 *sector_buffer);   /* does sector 1 hold a GPT header? */
#endif
