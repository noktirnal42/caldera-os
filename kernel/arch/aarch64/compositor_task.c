#include "compositor_task.h"
#include "virtio_input.h"
#include "task.h"
#include "clock.h"
#include "../../input_core.h"
#include "../../gfx/compositor.h"
#include "../../timeutil.h"

#define VIRT_VIRTIO_BASE 0x0a000000ULL
#define VIRT_VIRTIO_STRIDE 0x200ULL

typedef struct { volatile UINT8 *base; } mmio_t;
static UINT32 mmio_read(void *ctx, UINT32 off) { return *(volatile UINT32 *)(((mmio_t *)ctx)->base + off); }
static void mmio_write(void *ctx, UINT32 off, UINT32 v) { *(volatile UINT32 *)(((mmio_t *)ctx)->base + off) = v; }
static const caldera_virtio_ops VOPS = { mmio_read, mmio_write };

static mmio_t mmios[INPUT_MAX_DEVICES];
static caldera_vinput devs[INPUT_MAX_DEVICES];
static unsigned ndevs;
static input_t input;
static caldera_comp comp;
static caldera_surface fb, bg, back;
static void (*logf)(const char *);
static UINT64 stat_frames, stat_events;

static void put_num(char *buf, unsigned *i, UINT64 n) { char t[20]; int l = 0; do { t[l++] = (char)('0' + n % 10); n /= 10; } while (n); while (l) buf[(*i)++] = t[--l]; }
static void log_line(const char *a, const char *b) {
    char buf[200]; unsigned i = 0;
    for (const char *p = "CALDERA ARM64: compositor: "; *p; ++p) buf[i++] = *p;
    for (; a && *a && i < 170; ++a) buf[i++] = *a;
    for (; b && *b && i < 196; ++b) buf[i++] = *b;
    buf[i++] = '\r'; buf[i++] = '\n'; buf[i] = 0;
    logf(buf);
}

static void copy_words(volatile uint32_t *dst, const volatile uint32_t *src, UINT64 n) { for (UINT64 i = 0; i < n; ++i) dst[i] = src[i]; }
static void copy_rect(const caldera_surface *dst, const caldera_surface *src, int x, int y, int w, int h) {
    for (int r = 0; r < h; ++r) copy_words(dst->px + (UINT64)(y + r) * dst->stride + x, src->px + (UINT64)(y + r) * src->stride + x, (UINT64)w);
}

static void update_status(void) {
    int64_t now = caldera_wall_now_us();
    char text[48]; unsigned i = 0;
    if (now > 0) {                                                                                    /* local time in the system's zone, with its abbreviation (UTC until a zone is set) */
        int32_t off, dst; char abbr[8]; caldera_zone_at(now / 1000000, &off, &dst, abbr);
        char t[20]; caldera_format_bar(now / 1000000 + off, t); for (; t[i] && i < 24; ++i) text[i] = t[i];
        text[i++] = ' '; for (unsigned k = 0; abbr[k] && k < 7; ++k) text[i++] = abbr[k];
        const char *tail = "  LIVE"; for (unsigned k = 0; tail[k]; ++k) text[i++] = tail[k];
    } else { const char *s = "NO CLOCK  LIVE"; for (; s[i]; ++i) text[i] = s[i]; }
    text[i] = 0;
    unsigned same = 1; for (unsigned k = 0; k < sizeof comp.status; ++k) { if (comp.status[k] != text[k]) { same = 0; break; } if (!text[k]) break; }
    if (!same) { caldera_comp_set_status(&comp, text); if (logf) log_line("top bar: ", text); }
}

static void draw_scene(void) {
    copy_words(back.px, bg.px, (UINT64)bg.stride * bg.height);
    caldera_comp_render(&comp, &back);
    copy_words(fb.px, back.px, (UINT64)back.stride * back.height);
    caldera_comp_draw_cursor(&comp, &fb);
    ++stat_frames;
}

static void compositor_task(void *unused) {
    (void)unused;
    int cx, cy, cw, ch; caldera_comp_cursor_rect(&comp, &cx, &cy, &cw, &ch);
    UINT64 last_status_check = 0;
    for (;;) {
        unsigned flags = 0; int drew_note = 0;
        for (unsigned d = 0; d < ndevs; ++d) {
            UINT16 t, c; int v;
            for (unsigned n = 0; n < 256 && caldera_vinput_poll(&devs[d], &t, &c, &v) == 1; ++n) { input_feed(&input, d, t, c, v); ++stat_events; }
        }
        input_tick(&input, (uint32_t)((uint64_t)caldera_sched_ticks() * 1000u / (caldera_sched_hz() ? caldera_sched_hz() : 1000u)));   /* software key repeat */
        input_event e;
        while (input_pop(&input, &e)) {
            unsigned f = caldera_comp_handle(&comp, &e); flags |= f;
            if (f & COMP_NOTE) { log_line(comp.note, ""); drew_note = 1; }
            if (f & COMP_LINE) { log_line("line: ", comp.last_line); }
        }
        (void)drew_note;
        UINT64 ticks = caldera_sched_ticks();
        if (ticks - last_status_check >= 50) { last_status_check = ticks; char before[48]; for (unsigned k = 0; k < sizeof before; ++k) before[k] = comp.status[k]; update_status(); for (unsigned k = 0; k < sizeof before; ++k) if (before[k] != comp.status[k]) { flags |= COMP_SCENE; break; } }
        if (flags & COMP_SCENE) { draw_scene(); caldera_comp_cursor_rect(&comp, &cx, &cy, &cw, &ch); }
        else if (flags & COMP_CURSOR) {
            copy_rect(&fb, &back, cx, cy, cw, ch);                                                  /* put back what the old cursor covered */
            caldera_comp_draw_cursor(&comp, &fb);
            caldera_comp_cursor_rect(&comp, &cx, &cy, &cw, &ch);
        }
        if (!caldera_task_sleep(1)) caldera_task_yield();
    }
}

int caldera_compositor_run(caldera_pmm *pmm, const CALDERA_HANDOFF *h, void (*log)(const char *)) {
    if (!pmm || !h || !log) return 0;
    logf = log;
    if (!h->FrameBufferBase || (h->FrameBufferBase & 3) || h->Width < 480 || h->Height < 320 || h->PixelsPerScanLine < h->Width || h->PixelFormat > 1) return 0;
    UINT64 words = (UINT64)h->PixelsPerScanLine * h->Height;
    if (words > h->FrameBufferSize / 4) return 0;
    for (UINT32 slot = 0; slot < 32 && ndevs < INPUT_MAX_DEVICES; ++slot) {
        mmios[ndevs].base = (volatile UINT8 *)(UINTN)(VIRT_VIRTIO_BASE + slot * VIRT_VIRTIO_STRIDE);
        UINT32 id = 0;
        if (caldera_virtio_probe(&VOPS, &mmios[ndevs], &id, 0) != 1 || id != VIRTIO_ID_INPUT) continue;
        if (caldera_vinput_init(&devs[ndevs], &VOPS, &mmios[ndevs], pmm) != VINPUT_OK) { log_line("an input device failed to start", ""); continue; }
        log_line("input device: ", devs[ndevs].name);
        ++ndevs;
    }
    if (!ndevs) return 0;
    UINT64 pages = (words * 4 + 4095) / 4096;
    UINT64 bgmem = caldera_pmm_alloc_contiguous(pmm, pages), backmem = caldera_pmm_alloc_contiguous(pmm, pages);
    if (!bgmem || !backmem) { log_line("no memory for the back buffers", ""); return 0; }
    int bgr = h->PixelFormat == 0;
    fb = (caldera_surface){ (volatile uint32_t *)(UINTN)h->FrameBufferBase, h->Width, h->Height, h->PixelsPerScanLine, bgr };
    bg = (caldera_surface){ (volatile uint32_t *)(UINTN)bgmem, h->Width, h->Height, h->PixelsPerScanLine, bgr };
    back = (caldera_surface){ (volatile uint32_t *)(UINTN)backmem, h->Width, h->Height, h->PixelsPerScanLine, bgr };
    input_init(&input, (int)h->Width, (int)h->Height);
    for (unsigned d = 0; d < ndevs; ++d) if (devs[d].has_abs) { input_set_abs_range(&input, d, 0, devs[d].abs_min[0], devs[d].abs_max[0]); input_set_abs_range(&input, d, 1, devs[d].abs_min[1], devs[d].abs_max[1]); }
    caldera_comp_init(&comp, (int)h->Width, (int)h->Height);
    update_status();
    caldera_desktop_wallpaper(&bg);
    draw_scene();
    { char buf[96]; unsigned i = 0; const char *p = "running at "; for (; *p; ++p) buf[i++] = *p; put_num(buf, &i, h->Width); buf[i++] = 'x'; put_num(buf, &i, h->Height); const char *q = ", input devices: "; for (; *q; ++q) buf[i++] = *q; put_num(buf, &i, ndevs); buf[i] = 0; log_line(buf, ""); }
    if (!caldera_tasks_init() || caldera_task_create(compositor_task, 0) < 0 || !caldera_sched_start(100, 1)) { log_line("could not start the frame task", ""); return 0; }
    for (;;) caldera_tasks_run(0xFFFFFFFFu);
}
