#ifndef CALDERA_PNGR_H
#define CALDERA_PNGR_H
#include <stdint.h>
#include "inflate.h"
/* A streaming PNG decoder: reads the file through a callback, checks every chunk's CRC, inflates the pixel data on the fly and hands each finished row to the caller as 0xRRGGBB words. Memory is constant
 * (two rows and the inflate window), so large images decode in a small program. Supported: grayscale, truecolour, palette, grayscale+alpha and truecolour+alpha at bit depths 1, 2, 4, 8 and 16 (16 is
 * reduced to its high byte), all five row filters, no interlacing (Adam7 is refused). Transparency (alpha channel, palette tRNS) is blended over the colour `background`; the tRNS colour keys of gray and
 * truecolour images are ignored. Everything else about the file (text, gamma, colour profiles, ...) is skipped. Malformed input gives an error, never a crash or an overrun. */
#define PNGR_MAX_W 4096u
enum { PNG_OK = 0, PNG_E_SIGNATURE = -1, PNG_E_CHUNK = -2 /* bad CRC, bad length or chunk order */, PNG_E_UNSUPPORTED = -3, PNG_E_TOO_LARGE = -4, PNG_E_DATA = -5 /* inflate or filter error, wrong amount of data */, PNG_E_TRUNCATED = -6, PNG_E_ABORT = -7 };
typedef struct {
    int (*read)(void *ctx, void *buf, uint32_t n);       /* bytes read (0 at the end of the file), or negative on an error */
    void *ctx;
    uint32_t background;                                 /* 0xRRGGBB shown where an image is transparent */
    int (*start)(void *user, uint32_t w, uint32_t h);    /* called once the header is read; nonzero aborts (PNG_E_ABORT) */
    int (*row)(void *user, uint32_t y, const uint32_t *rgb);   /* called for each row in order; nonzero aborts */
    void *user;
} png_src;
int png_decode(const png_src *src);
const char *png_error_text(int err);
#endif
