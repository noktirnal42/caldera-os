#include "desktop_show.h"
#include "../../gfx/gfx.h"

int caldera_desktop_show(const CALDERA_HANDOFF *h) {
    if (!h || !h->FrameBufferBase || (h->FrameBufferBase & 3) || !h->Width || !h->Height || h->PixelsPerScanLine < h->Width || h->PixelFormat > 1) return 0;
    UINT64 pixels = (UINT64)h->PixelsPerScanLine * h->Height;
    if (pixels > h->FrameBufferSize / 4 || h->FrameBufferBase > ~0ULL - pixels * 4) return 0;
    caldera_surface s = { (volatile uint32_t *)(UINTN)h->FrameBufferBase, h->Width, h->Height, h->PixelsPerScanLine, h->PixelFormat == 0 };
    static const char *lines[] = { "Desktop preview.", "A static composition after", "the design moodboard: there is", "no window system or input yet." };
    caldera_desktop_content c = { "Strata", lines, 4, "PREVIEW  ARM64" };
    caldera_desktop_draw(&s, &c);
    return 1;
}
