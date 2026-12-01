#include "fatfmt.h"
static void put16(UINT8 *p, UINT32 v) { p[0] = (UINT8)v; p[1] = (UINT8)(v >> 8); }
static void put32(UINT8 *p, UINT32 v) { for (int i = 0; i < 4; ++i) p[i] = (UINT8)(v >> (8 * i)); }
static void zero(UINT8 *p, UINT32 n) { for (UINT32 i = 0; i < n; ++i) p[i] = 0; }
static int wr(const caldera_blockdev *d, UINT64 s, UINT32 n, const UINT8 *b) { return caldera_blockdev_write(d, s, n, b) == 0 ? 0 : -1; }
static int zero_run(const caldera_blockdev *d, UINT64 start, UINT64 count, UINT8 *scratch) {      /* the scratch buffer is all zero on entry and on exit */
    while (count) { UINT32 n = count > 16 ? 16 : (UINT32)count; if (wr(d, start, n, scratch)) return -1; start += n; count -= n; }
    return 0;
}
int caldera_fat32_format(const caldera_blockdev *dev, UINT32 hidden, const char *label, UINT32 volume_id, UINT8 *scratch) {
    if (!dev || !dev->write || !label || !scratch) return FATFMT_E_ARG;
    UINT32 ll = 0; while (label[ll]) ++ll;
    if (ll > 11) return FATFMT_E_ARG;
    for (UINT32 i = 0; i < ll; ++i) { UINT8 c = (UINT8)label[i]; if (c < 0x20 || c > 0x7E || (c >= 'a' && c <= 'z') || c == '"' || c == '*' || c == '+' || c == ',' || c == '.' || c == '/' || c == ':' || c == ';' || c == '<' || c == '=' || c == '>' || c == '?' || c == '[' || c == '\\' || c == ']' || c == '|') return FATFMT_E_ARG; }
    UINT64 total64 = dev->sectors;
    if (total64 > 0xFFFFFFFFull) return FATFMT_E_LARGE;
    UINT32 total = (UINT32)total64;
    UINT32 spc = total <= 133000u ? 1 : total <= 532480u ? 2 : total <= 16777216u ? 8 : total <= 33554432u ? 16 : total <= 67108864u ? 32 : 64;           /* Microsoft's table for 512-byte sectors, except that volumes of 133001 to 532480 sectors get 2 sectors per cluster instead of 1: a long file name needs up to 21 directory slots, which must fit in one cluster (the kernel's driver does not span clusters), and 16 slots of a 1-sector cluster are not enough for names over 195 characters */
    const UINT32 reserved = 32, nfats = 2;
    if (total <= reserved + 2 * 8) return FATFMT_E_SMALL;
    UINT32 t1 = total - reserved, t2 = (256 * spc + nfats) / 2, fatsz = (t1 + (t2 - 1)) / t2;
    UINT64 data = (UINT64)reserved + (UINT64)nfats * fatsz;
    if (data >= total) return FATFMT_E_SMALL;
    UINT64 clusters = (total - data) / spc;
    if (clusters < 65525) return FATFMT_E_SMALL;
    if (clusters > 0x0FFFFFF5) return FATFMT_E_LARGE;
    zero(scratch, CALDERA_FATFMT_SCRATCH);
    UINT8 *b = scratch;
    b[0] = 0xEB; b[1] = 0x58; b[2] = 0x90;
    static const char oem[8] = { 'C', 'A', 'L', 'D', 'E', 'R', 'A', ' ' }; for (int i = 0; i < 8; ++i) b[3 + i] = (UINT8)oem[i];
    put16(b + 11, 512); b[13] = (UINT8)spc; put16(b + 14, reserved); b[16] = (UINT8)nfats; put16(b + 17, 0); put16(b + 19, 0); b[21] = 0xF8; put16(b + 22, 0);
    put16(b + 24, 63); put16(b + 26, 255); put32(b + 28, hidden); put32(b + 32, total); put32(b + 36, fatsz); put16(b + 40, 0); put16(b + 42, 0);
    put32(b + 44, 2); put16(b + 48, 1); put16(b + 50, 6);
    b[64] = 0x80; b[66] = 0x29; put32(b + 67, volume_id);
    for (int i = 0; i < 11; ++i) b[71 + i] = (UINT8)(i < (int)ll ? label[i] : ' ');
    { static const char fs[8] = { 'F', 'A', 'T', '3', '2', ' ', ' ', ' ' }; for (int i = 0; i < 8; ++i) b[82 + i] = (UINT8)fs[i]; }
    b[510] = 0x55; b[511] = 0xAA;
    UINT8 *fsi = scratch + 512;                                                         /* FSInfo: free clusters = all but the root directory's, next free = 3 */
    put32(fsi, 0x41615252u); put32(fsi + 484, 0x61417272u); put32(fsi + 488, (UINT32)(clusters - 1)); put32(fsi + 492, 3); put32(fsi + 508, 0xAA550000u);
    UINT8 *s2 = scratch + 1024; s2[510] = 0x55; s2[511] = 0xAA;                         /* the boot sector's continuation carries the signature too */
    if (wr(dev, 0, 3, scratch) || wr(dev, 6, 3, scratch)) return FATFMT_E_IO;           /* boot, FSInfo, continuation; and their backups at sector 6 */
    zero(scratch, CALDERA_FATFMT_SCRATCH);
    if (zero_run(dev, 3, 3, scratch) || zero_run(dev, 9, reserved - 9, scratch)) return FATFMT_E_IO;       /* the rest of the reserved area */
    for (UINT32 f = 0; f < nfats; ++f) {
        UINT64 start = reserved + (UINT64)f * fatsz;
        put32(scratch, 0x0FFFFFF8u); put32(scratch + 4, 0xFFFFFFFFu); put32(scratch + 8, 0x0FFFFFFFu);      /* media entry, end-of-chain marker, and the root directory's single cluster */
        if (wr(dev, start, 1, scratch)) return FATFMT_E_IO;
        zero(scratch, 12);
        if (zero_run(dev, start + 1, fatsz - 1, scratch)) return FATFMT_E_IO;
    }
    for (int i = 0; i < 11; ++i) scratch[i] = (UINT8)(i < (int)ll ? label[i] : ' ');       /* the root directory (cluster 2): the volume label entry, nothing else */
    scratch[11] = 0x08; put16(scratch + 16, 0x0021); put16(scratch + 18, 0x0021); put16(scratch + 24, 0x0021);      /* dates are 1980-01-01, the earliest a FAT can say: a zero date reads as invalid to some tools */
    if (wr(dev, data, 1, scratch)) return FATFMT_E_IO;
    zero(scratch, 32);
    if (zero_run(dev, data + 1, spc - 1, scratch)) return FATFMT_E_IO;
    return FATFMT_OK;
}
