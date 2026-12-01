#ifndef CALDERA_GFX_H
#define CALDERA_GFX_H
#include <stddef.h>
#include <stdint.h>
/* Caldera 2D drawing on a linear 32-bit framebuffer: rectangles, lines, circles and rings, alpha blending, and text in the built-in 5x7 font
 * (tools/make-font.py). Freestanding and clipped: nothing is ever written outside the surface, whatever coordinates are passed (the host test
 * guards the buffer with canaries and fuzzes the drawing calls). Colours are 0xRRGGBB at the API; the surface knows its pixel order. */
typedef struct {
    volatile uint32_t *px;
    uint32_t width, height, stride;       /* stride in pixels, >= width */
    int bgr;                              /* 1: the framebuffer stores 0x00BBGGRR words (UEFI PixelFormat 1 is BGR on little-endian, see caldera_gfx_from_handoff in the kernel) */
} caldera_surface;

/* Colour tokens from CALDERA_DESIGN_SYSTEM.md */
#define CAL_OBSIDIAN 0x101214u
#define CAL_BASALT 0x25292Bu
#define CAL_ASH 0x72777Au
#define CAL_FUMAROLE 0xE9ECE8u
#define CAL_EMBER 0xFF6A2Au
#define CAL_MAGMA 0xFFB14Au
#define CAL_MINERAL 0xA9D7C5u

uint32_t caldera_gfx_pixel(const caldera_surface *s, uint32_t rgb);                       /* convert 0xRRGGBB to the surface's word */
void caldera_gfx_fill(const caldera_surface *s, int x, int y, int w, int h, uint32_t rgb);
void caldera_gfx_blend(const caldera_surface *s, int x, int y, int w, int h, uint32_t rgb, unsigned alpha);   /* alpha 0..255 */
void caldera_gfx_rect(const caldera_surface *s, int x, int y, int w, int h, int thickness, uint32_t rgb);   /* outline, inside the box */
void caldera_gfx_hline(const caldera_surface *s, int x, int y, int w, uint32_t rgb);
void caldera_gfx_vline(const caldera_surface *s, int x, int y, int h, uint32_t rgb);
/* A ring between radii r_inner and r_outer centred on (cx, cy); the arc from angle `gap_from` to `gap_to` (degrees, 0 = east, counter-clockwise) is left out. */
void caldera_gfx_ring(const caldera_surface *s, int cx, int cy, int r_inner, int r_outer, int gap_from, int gap_to, uint32_t rgb);
void caldera_gfx_disc(const caldera_surface *s, int cx, int cy, int r, uint32_t rgb);
/* Text: each glyph cell is 6x9 font pixels (5 wide plus 1 spacing) times `scale`; `tracking` adds extra pixels between letters. Returns the x after the last glyph.
 * Characters outside 32..126 draw as '?'. '\n' is not special. */
int caldera_gfx_text(const caldera_surface *s, int x, int y, const char *text, unsigned scale, int tracking, uint32_t rgb);
int caldera_gfx_text_width(const char *text, unsigned scale, int tracking);

/* Procedural geothermal wallpaper (kernel/gfx/wallpaper.c), clipped to the surface; the same seed always gives the same picture. */
void caldera_gfx_wallpaper(const caldera_surface *s, int x, int y, int w, int h, uint32_t seed);

/* The desktop scene (kernel/gfx/desktop.c). `lines` are shown inside the FIELD window, `status` at the top right, `typed` (live desktop) is the text typed into FIELD. */
#include "wm.h"
/* client_draw (optional): called for every window; returns 1 if it drew that window's body (a user program's picture) so the sample content is skipped. */
typedef int (*caldera_client_draw)(void *ctx, int wm_id, const caldera_surface *s, int bx, int by, int bw, int bh);
typedef struct { const char *title; const char *const *lines; unsigned line_count; const char *status; const char *typed; caldera_client_draw client_draw; void *client_ctx; int has_bar, has_dock; } caldera_desktop_content;
void caldera_desktop_draw(const caldera_surface *s, const caldera_desktop_content *c);        /* the static preview: wallpaper, scripted drag, windows, chrome */
/* Pieces for the live compositor: draw the wallpaper once into a cache, then per frame the windows (from a wm_t) and the chrome (top bar and dock) over it. */
void caldera_desktop_layout(wm_t *wm, int w, int h);                                          /* wm_init plus the three windows in their home places */
void caldera_desktop_default_rect(int w, int h, const char *title, int *x, int *y, int *ww, int *hh);
void caldera_desktop_wallpaper(const caldera_surface *s);
void caldera_desktop_windows(const caldera_surface *s, const wm_t *wm, const caldera_desktop_content *c);
void caldera_desktop_chrome(const caldera_surface *s, const caldera_desktop_content *c);
int caldera_desktop_dock_hit(int w, int h, int x, int y);                                     /* dock tile index 0..6 under the point, or -1 */
#endif
