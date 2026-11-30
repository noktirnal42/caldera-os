#include <assert.h>
#include <stdio.h>
#include "../kernel/arch/aarch64/framebuffer.h"
int main(void) {
    UINT32 buffer[8 * 8];
    for (int i = 0; i < 64; i++) buffer[i] = 0xdeadbeef;
    CALDERA_HANDOFF h = {0};
    h.FrameBufferBase = (UINT64)(UINTN)buffer; h.FrameBufferSize = sizeof(buffer);
    h.Width = 6; h.Height = 8; h.PixelsPerScanLine = 8; h.PixelFormat = 1;
    assert(caldera_framebuffer_draw(&h));
    assert(buffer[0] == 0x101214 && buffer[4 * 8 + 3] == 0xff6a2a);
    assert(buffer[6] == 0xdeadbeef);
    h.PixelFormat = 0;
    assert(caldera_framebuffer_draw(&h));
    assert(buffer[4 * 8 + 3] == 0x2a6aff);
    h.FrameBufferSize = 4;
    assert(!caldera_framebuffer_draw(&h));
    h.FrameBufferSize = sizeof(buffer); h.PixelFormat = 2;
    assert(!caldera_framebuffer_draw(&h));
    puts("Framebuffer tests passed");
}
