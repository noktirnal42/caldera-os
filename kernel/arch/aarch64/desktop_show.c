#include "desktop_show.h"
#include "../../gfx/gfx.h"
#include "clock.h"
#include "../../timeutil.h"

int caldera_desktop_show(const CALDERA_HANDOFF *h) {
    if (!h || !h->FrameBufferBase || (h->FrameBufferBase & 3) || !h->Width || !h->Height || h->PixelsPerScanLine < h->Width || h->PixelFormat > 1) return 0;
    UINT64 pixels = (UINT64)h->PixelsPerScanLine * h->Height;
    if (pixels > h->FrameBufferSize / 4 || h->FrameBufferBase > ~0ULL - pixels * 4) return 0;
    caldera_surface s = { (volatile uint32_t *)(UINTN)h->FrameBufferBase, h->Width, h->Height, h->PixelsPerScanLine, h->PixelFormat == 0 };
    static const char *lines[] = { "Desktop preview.", "A static composition after", "the design moodboard: there is", "no window system or input yet." };
    static char status[48];
    int64_t now = caldera_wall_now_us();
    if (now > 0) { char t[20]; caldera_format_bar(now / 1000000, t); unsigned i = 0; for (; t[i] && i < 24; ++i) status[i] = t[i]; const char *tail = " UTC  PREVIEW"; for (unsigned k = 0; tail[k]; ++k) status[i++] = tail[k]; status[i] = 0; }
    else { const char *s = "NO CLOCK  PREVIEW"; unsigned i = 0; for (; s[i]; ++i) status[i] = s[i]; status[i] = 0; }
    caldera_desktop_content c = { "Strata", lines, 4, status, 0, 0, 0, 0, 0 };
    caldera_desktop_draw(&s, &c);
    return 1;
}
