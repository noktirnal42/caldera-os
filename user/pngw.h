#ifndef CALDERA_PNGW_H
#define CALDERA_PNGW_H
#include <stdint.h>
/* A streaming PNG writer: 8-bit RGB, no interlace, rows pushed one at a time as 0xRRGGBB words. The pixel data is stored in uncompressed ("stored") deflate blocks, so the files are large (3 bytes per
 * pixel plus 1 per row) but the code is tiny, needs no memory proportional to the image, and every PNG reader accepts it. Chunk CRCs and the zlib Adler-32 are computed as the data goes by. Pure code:
 * the caller supplies the sink (a file write). */
#define PNGW_BLOCK 60000u
typedef struct {
    int (*write)(void *ctx, const void *data, uint32_t n);     /* 0 on success, nonzero on failure */
    void *ctx;
    uint32_t w, h, rows_done, fill, crc, adler_a, adler_b, crc_table[256];
    int started_idat, failed;
    uint8_t blk[PNGW_BLOCK + 8];
} pngw_t;
int pngw_begin(pngw_t *p, int (*write)(void *, const void *, uint32_t), void *ctx, uint32_t w, uint32_t h);   /* 0 ok; signature and IHDR written */
int pngw_row(pngw_t *p, const uint32_t *rgb);                  /* exactly w pixels; 0 ok */
int pngw_end(pngw_t *p);                                       /* all h rows must have been given; flushes, writes IEND; 0 ok */
#endif
