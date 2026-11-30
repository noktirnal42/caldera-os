#include "framebuffer.h"

static UINT32 color(UINT32 rgb, UINT32 format) {
    if (format == 0) return ((rgb & 255) << 16) | (rgb & 0xff00) | ((rgb >> 16) & 255);
    return rgb;
}

int caldera_framebuffer_draw(const CALDERA_HANDOFF *h) {
    if (!h || !h->FrameBufferBase || (h->FrameBufferBase & 3) || !h->Width || !h->Height ||
        h->PixelsPerScanLine < h->Width || h->PixelFormat > 1) return 0;
    UINT64 pixels = (UINT64)h->PixelsPerScanLine * h->Height;
    if (pixels > h->FrameBufferSize / 4 || h->FrameBufferBase > ~0ULL - pixels * 4) return 0;
    volatile UINT32 *frame = (volatile UINT32 *)(UINTN)h->FrameBufferBase;
    UINT32 bg = color(0x101214, h->PixelFormat), ember = color(0xff6a2a, h->PixelFormat);
    UINT32 midx = h->Width / 2, midy = h->Height / 2;
    UINT32 half = h->Width / 6, thickness = h->Height / 150 + 1;
    for (UINT32 y = 0; y < h->Height; ++y) {
        for (UINT32 x = 0; x < h->Width; ++x) {
            int bar = y >= midy && y - midy < thickness && x >= midx - half && x < midx + half;
            frame[(UINT64)y * h->PixelsPerScanLine + x] = bar ? ember : bg;
        }
    }
    return 1;
}
