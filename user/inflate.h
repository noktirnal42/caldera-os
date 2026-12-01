#ifndef CALDERA_INFLATE_H
#define CALDERA_INFLATE_H
#include <stdint.h>
/* DEFLATE decompression (RFC 1951) inside the zlib wrapper (RFC 1950), streaming: input bytes are pulled one at a time from `get`, output is pushed in pieces to `put` as the 32 KiB window fills.
 * Memory is constant (the window and the code tables), so it works inside a program that cannot hold the whole file. Checks the zlib header and the Adler-32 of the output; every malformed
 * stream (bad block type, bad stored-block length complement, over-subscribed or incomplete code, distance before the start, symbols out of range, truncated input) is an error, never a crash. */
enum { INF_OK = 0, INF_E_INPUT = -1 /* input ended early */, INF_E_DATA = -2 /* malformed stream */, INF_E_HEADER = -3 /* bad zlib header */, INF_E_CHECK = -4 /* Adler-32 mismatch */, INF_E_OUTPUT = -5 /* put refused */ };
typedef struct {
    int (*get)(void *ctx);                                     /* next input byte (0..255), or -1 at the end of the input */
    void *gctx;
    int (*put)(void *ctx, const uint8_t *data, uint32_t n);    /* consume output; return nonzero to abort */
    void *pctx;
    uint8_t window[32768]; uint32_t wpos, wfill;               /* the last 32 KiB of output, as a ring */
    uint32_t bitbuf, bitcnt, adler_a, adler_b, out_since_flush;
    uint16_t lcount[16], lsym[288], dcount[16], dsym[32];
    uint8_t flushbuf[1024]; uint32_t flushn;
    uint64_t total_out;
} inflate_t;
int inflate_raw(inflate_t *s);                                 /* the same without the zlib header and checksum (a bare RFC 1951 stream) */
int inflate_zlib(inflate_t *s);                                /* INF_OK, or an INF_E_* error; s->get/put and contexts must be set; the rest is initialised here */
#endif
