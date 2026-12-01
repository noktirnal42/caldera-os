#include "xhci.h"
#include "pci.h"
#include "timer.h"
#include "../../usb_hid.h"

typedef struct { UINT32 p0, p1, status, control; } trb_t;
typedef struct { trb_t *base; UINT32 size, enq, cycle; UINT64 phys; } ring_t;
typedef struct { int ok; UINT8 slot, port, speed; ring_t ep0; UINT8 *out_ctx; UINT64 out_phys; ring_t intr; UINT8 *buf; UINT64 buf_phys; UINT32 mps, dci, kind, abs; hid_state hs; int gone; } udev_t;                   /* gone: the device was unplugged; its slot in dev[] (and its input device number) can be reused */

static volatile UINT8 *capr, *opr, *rtr, *dbr; static UINT32 csz, max_slots, max_ports;
static caldera_pmm *pm; static void (*logf)(const char *);
static UINT8 *arena; static UINT64 arena_phys, arena_used, arena_size;
static UINT64 *dcbaa; static ring_t cmd; static trb_t *evr; static UINT64 evr_phys; static UINT32 ev_deq, ev_cycle;
static udev_t dev[CALDERA_USB_MAX_HID]; static unsigned ndev; static UINT32 port_event; static int ctrl_up; static UINT8 msc_port;
/* a USB mass storage device (bulk-only transport, SCSI transparent command set): one at most */
static struct { int ok; UINT8 slot; UINT32 in_dci, out_dci, mps, tag, sector_size; ring_t in_ring, out_ring; UINT8 *buf; UINT64 buf_phys, sectors; } msc;
#define MSC_BUF 65536u
/* Finished reports from ALL devices in the order they completed: a mouse button release must not be overtaken by a later tablet move. */
static struct { UINT8 dev, slot, code; } fifo[128]; static UINT32 fifo_head, fifo_count;
static int cmd_done, cmd_code, cmd_slot, xfer_done, xfer_code;

static UINT32 rd32(volatile UINT8 *b, UINT32 o) { return *(volatile UINT32 *)(b + o); }
static void wr32(volatile UINT8 *b, UINT32 o, UINT32 v) { *(volatile UINT32 *)(b + o) = v; }
static void wr64(volatile UINT8 *b, UINT32 o, UINT64 v) { wr32(b, o, (UINT32)v); wr32(b, o + 4, (UINT32)(v >> 32)); }
static void say(const char *a, const char *b) { if (!logf) return; char buf[160]; unsigned i = 0; for (; a && *a && i < 100; ++a) buf[i++] = *a; for (; b && *b && i < 150; ++b) buf[i++] = *b; buf[i] = 0; logf(buf); }
static UINT64 now_us(void) { return caldera_counter_read() / (caldera_counter_frequency() / 1000000u); }
static void delay_us(UINT64 us) { UINT64 t = now_us(); while (now_us() - t < us) {} }
static void *carve(UINT64 bytes, UINT64 align, UINT64 *phys) {
    arena_used = (arena_used + align - 1) & ~(align - 1);
    if (arena_used + bytes > arena_size) return 0;
    void *p = arena + arena_used; if (phys) *phys = arena_phys + arena_used; arena_used += bytes; return p;
}
static int ring_new(ring_t *r, UINT32 n) { r->base = carve((UINT64)n * 16, 64, &r->phys); r->size = n; r->enq = 0; r->cycle = 1; return r->base != 0; }
static void ring_push(ring_t *r, UINT32 p0, UINT32 p1, UINT32 status, UINT32 control) {
    trb_t *t = &r->base[r->enq]; t->p0 = p0; t->p1 = p1; t->status = status; __asm__ volatile("dmb sy" ::: "memory"); t->control = (control & ~1u) | r->cycle;
    if (++r->enq == r->size - 1) {                                                           /* the last slot holds a link back to the start */
        trb_t *l = &r->base[r->enq]; l->p0 = (UINT32)r->phys; l->p1 = (UINT32)(r->phys >> 32); l->status = 0; __asm__ volatile("dmb sy" ::: "memory"); l->control = (6u << 10) | 2u | r->cycle;
        r->cycle ^= 1; r->enq = 0;
    }
}
static void ring_db(UINT32 slot, UINT32 target) { __asm__ volatile("dmb sy" ::: "memory"); wr32(dbr, slot * 4, target); }

static void dispatch(const trb_t *e) {
    UINT32 type = (e->control >> 10) & 63;
    if (type == 33) { cmd_code = (int)(e->status >> 24); cmd_slot = (int)((e->control >> 24) & 255); cmd_done = 1; }
    else if (type == 34) { UINT32 pn = (e->p0 >> 24) & 255; if (pn && pn < 32) port_event |= 1u << pn; }
    else if (type == 32) {
        UINT32 slot = (e->control >> 24) & 255, dci = (e->control >> 16) & 31; int code = (int)(e->status >> 24);
        if (dci == 1 || (msc.ok && slot == msc.slot && (dci == msc.in_dci || dci == msc.out_dci))) { xfer_code = code; xfer_done = 1; }
        else for (unsigned i = 0; i < ndev; ++i) if (dev[i].ok && dev[i].slot == slot && dev[i].dci == dci) { udev_t *d = &dev[i]; UINT64 trb = ((UINT64)e->p1 << 32) | e->p0; UINT32 idx = (UINT32)((trb - d->intr.phys) / 16);
            if (idx < 15 && fifo_count < 128) { UINT32 at = (fifo_head + fifo_count++) % 128; fifo[at].dev = (UINT8)i; fifo[at].slot = (UINT8)idx; fifo[at].code = (UINT8)code; } }
    }
}
static int drain_events(void) {
    int n = 0;
    for (;;) {
        trb_t *e = &evr[ev_deq]; if ((e->control & 1) != ev_cycle) break;
        dispatch(e); ++n;
        if (++ev_deq == 64) { ev_deq = 0; ev_cycle ^= 1; }
    }
    if (n) wr64(rtr, 0x20 + 0x18, (evr_phys + (UINT64)ev_deq * 16) | 8);                    /* ERDP, clearing the busy flag */
    return n;
}
static int wait_flag(volatile int *f, UINT64 ms) { UINT64 t = now_us(); while (!*f && now_us() - t < ms * 1000) { if (!drain_events()) delay_us(50); } return *f; }

static int command(UINT32 p0, UINT32 p1, UINT32 control, int *slot) {
    cmd_done = 0; ring_push(&cmd, p0, p1, 0, control); ring_db(0, 0);
    if (!wait_flag(&cmd_done, 1000)) return -1;
    if (slot) *slot = cmd_slot;
    return cmd_code;
}
static int control_xfer(udev_t *d, UINT8 rt, UINT8 req, UINT16 val, UINT16 idx, void *buf, UINT64 buf_phys, UINT16 len, int in) {
    UINT32 trt = len ? (in ? 3u : 2u) : 0u;
    ring_push(&d->ep0, (UINT32)(rt | req << 8 | val << 16), (UINT32)(idx | len << 16), 8, (2u << 10) | (1u << 6) | (trt << 16));
    if (len) ring_push(&d->ep0, (UINT32)buf_phys, (UINT32)(buf_phys >> 32), len, (3u << 10) | ((in ? 1u : 0u) << 16));
    ring_push(&d->ep0, 0, 0, 0, (4u << 10) | (1u << 5) | ((len && in) ? 0u : 1u) << 16);
    xfer_done = 0; ring_db(d->slot, 1);
    if (!wait_flag(&xfer_done, 1000)) return -1;
    (void)buf; return xfer_code == 1 || xfer_code == 13 ? 0 : -2;
}

static int bulk_xfer(int in, UINT64 phys, UINT32 len) {
    ring_t *r = in ? &msc.in_ring : &msc.out_ring; UINT32 dci = in ? msc.in_dci : msc.out_dci;
    ring_push(r, (UINT32)phys, (UINT32)(phys >> 32), len, (1u << 10) | (1u << 5)); xfer_done = 0; ring_db(msc.slot, dci);
    if (!wait_flag(&xfer_done, 3000)) return -1;
    return xfer_code == 1 || xfer_code == 13 ? 0 : -2;
}
static void put_be32(UINT8 *p, UINT32 v) { p[0] = (UINT8)(v >> 24); p[1] = (UINT8)(v >> 16); p[2] = (UINT8)(v >> 8); p[3] = (UINT8)v; }
/* One bulk-only transport command: the 31-byte command block wrapper, an optional data stage, the 13-byte status wrapper. 0 on success. */
static int msc_command(const UINT8 *cdb, UINT32 cdb_len, int in, UINT32 data_len) {
    UINT8 *cbw = msc.buf, *data = msc.buf + 64, *csw = msc.buf + 64 + MSC_BUF - 64;
    for (int i = 0; i < 31; ++i) cbw[i] = 0;
    cbw[0] = 'U'; cbw[1] = 'S'; cbw[2] = 'B'; cbw[3] = 'C'; UINT32 tag = ++msc.tag; cbw[4] = (UINT8)tag; cbw[5] = (UINT8)(tag >> 8); cbw[6] = (UINT8)(tag >> 16); cbw[7] = (UINT8)(tag >> 24);
    cbw[8] = (UINT8)data_len; cbw[9] = (UINT8)(data_len >> 8); cbw[10] = (UINT8)(data_len >> 16); cbw[11] = (UINT8)(data_len >> 24); cbw[12] = in ? 0x80 : 0; cbw[14] = (UINT8)cdb_len;
    for (UINT32 i = 0; i < cdb_len; ++i) cbw[15 + i] = cdb[i];
    if (bulk_xfer(0, msc.buf_phys, 31)) return -1;
    if (data_len && bulk_xfer(in, msc.buf_phys + 64, data_len)) return -2;
    for (int i = 0; i < 13; ++i) csw[i] = 0;
    if (bulk_xfer(1, msc.buf_phys + 64 + MSC_BUF - 64, 13)) return -3;
    if (csw[0] != 'U' || csw[1] != 'S' || csw[2] != 'B' || csw[3] != 'S' || csw[4] != (UINT8)tag || csw[5] != (UINT8)(tag >> 8) || csw[12] != 0) return -4;
    (void)data; return 0;
}
static int setup_msc(udev_t *d, int slot, UINT32 route, UINT32 hub_slot, UINT32 hub_port, UINT32 hub_speed, UINT32 port, UINT32 speed, UINT8 cfgval, UINT32 ein, UINT32 eout, UINT32 min_, UINT32 mout, UINT64 in_phys, UINT8 *in_ctx) {
    if (control_xfer(d, 0x00, 9, cfgval, 0, 0, 0, 0, 0)) return 0;                                      /* SET_CONFIGURATION */
    msc_port = (UINT8)port; msc.slot = (UINT8)slot; msc.in_dci = ein * 2 + 1; msc.out_dci = eout * 2; msc.mps = min_;
    UINT64 ph; msc.buf = carve(MSC_BUF + 64, 4096, &ph); msc.buf_phys = ph; if (!msc.buf || !ring_new(&msc.in_ring, 16) || !ring_new(&msc.out_ring, 16)) return 0;
    for (UINT32 i = 0; i < 33 * csz / 4; ++i) ((UINT32 *)in_ctx)[i] = 0;
    UINT32 maxdci = msc.in_dci > msc.out_dci ? msc.in_dci : msc.out_dci;
    UINT32 *ic = (UINT32 *)in_ctx; ic[1] = 1u | (1u << msc.in_dci) | (1u << msc.out_dci);
    UINT32 *sc = (UINT32 *)(in_ctx + csz); sc[0] = route | (speed << 20) | (maxdci << 27); sc[1] = port << 16; if (hub_slot && hub_speed == 3 && speed < 3) sc[2] = hub_slot | (hub_port << 8);
    UINT32 *eo = (UINT32 *)(in_ctx + (1 + msc.out_dci) * csz); eo[1] = (3u << 1) | (2u << 3) | (mout << 16); eo[2] = (UINT32)msc.out_ring.phys | 1; eo[3] = (UINT32)(msc.out_ring.phys >> 32); eo[4] = 1024;
    UINT32 *ei = (UINT32 *)(in_ctx + (1 + msc.in_dci) * csz); ei[1] = (3u << 1) | (6u << 3) | (min_ << 16); ei[2] = (UINT32)msc.in_ring.phys | 1; ei[3] = (UINT32)(msc.in_ring.phys >> 32); ei[4] = 1024;
    if (command((UINT32)in_phys, (UINT32)(in_phys >> 32), (12u << 10) | ((UINT32)slot << 24), 0) != 1) { say("USB: configure endpoints failed (mass storage)", ""); return 0; }
    msc.ok = 1;
    UINT8 tur[6] = { 0, 0, 0, 0, 0, 0 }; int ready = 0; for (int i = 0; i < 10 && !ready; ++i) { ready = msc_command(tur, 6, 0, 0) == 0; if (!ready) delay_us(50000); }
    UINT8 rc[10] = { 0x25 }; if (!ready || msc_command(rc, 10, 1, 8)) { msc.ok = 0; say("USB: mass storage device did not answer READ CAPACITY", ""); return 0; }
    const UINT8 *c = msc.buf + 64; msc.sectors = (UINT64)(((UINT32)c[0] << 24 | (UINT32)c[1] << 16 | (UINT32)c[2] << 8 | c[3]) + 1ull); msc.sector_size = (UINT32)c[4] << 24 | (UINT32)c[5] << 16 | (UINT32)c[6] << 8 | c[7];
    if (msc.sector_size != 512) { msc.ok = 0; say("USB: mass storage sector size is not 512: ignored", ""); return 0; }
    say("USB: mass storage device ready", "");
    return 1;
}
static int setup_device_at(UINT32 route, UINT32 depth, UINT32 port, UINT32 hub_slot, UINT32 hub_port, UINT32 hub_speed, UINT32 speed);
static int hub_class_request(udev_t *d, UINT8 rt, UINT8 req, UINT16 val, UINT16 idx, UINT8 *buf, UINT64 bp, UINT16 len, int in) { return control_xfer(d, rt, req, val, idx, buf, bp, len, in); }
/* A USB 2 hub: switch it to its configuration, tell the controller it is a hub, power its ports, and set up whatever is attached to each (polled once: no hot-plug behind a hub). */
static int setup_hub(udev_t *d, int slot, UINT32 route, UINT32 depth, UINT32 root_port, UINT32 speed, UINT64 in_phys, UINT8 *in_ctx, UINT8 *buf, UINT64 bp) {
    if (control_xfer(d, 0x80, 6, 0x0200, 0, buf, bp, 9, 1)) return 0;
    UINT8 cfgval = buf[5];
    if (control_xfer(d, 0x00, 9, cfgval, 0, 0, 0, 0, 0)) return 0;
    if (hub_class_request(d, 0xA0, 6, 0x2900, 0, buf, bp, 8, 1)) { say("USB: could not read the hub descriptor", ""); return 0; }
    UINT32 nports = buf[2], power_ms = (UINT32)buf[5] * 2; if (nports < 1 || nports > 15) return 0;
    for (UINT32 i = 0; i < 33 * csz / 4; ++i) ((UINT32 *)in_ctx)[i] = 0;
    ((UINT32 *)in_ctx)[1] = 1;                                                                           /* update the slot context: this device is a hub */
    UINT32 *sc = (UINT32 *)(in_ctx + csz); sc[0] = route | (speed << 20) | (1u << 26) | (1u << 27); sc[1] = (root_port << 16) | (nports << 24);
    if (command((UINT32)in_phys, (UINT32)(in_phys >> 32), (12u << 10) | ((UINT32)slot << 24), 0) != 1) { say("USB: configure hub failed", ""); return 0; }
    say("USB: hub with ports: ", nports == 4 ? "4" : nports == 2 ? "2" : nports == 7 ? "7" : nports == 3 ? "3" : nports == 1 ? "1" : "n");
    for (UINT32 p = 1; p <= nports; ++p) hub_class_request(d, 0x23, 3, 8, (UINT16)p, 0, 0, 0, 0);       /* SET_FEATURE PORT_POWER */
    delay_us((power_ms + 100) * 1000);
    for (UINT32 p = 1; p <= nports; ++p) {
        if (hub_class_request(d, 0xA3, 0, 0, (UINT16)p, buf, bp, 4, 1)) continue;
        UINT32 st = buf[0] | (buf[1] << 8); if (!(st & 1)) continue;                                      /* nothing connected here */
        hub_class_request(d, 0x23, 3, 4, (UINT16)p, 0, 0, 0, 0);                                           /* SET_FEATURE PORT_RESET */
        UINT32 chg = 0; for (int t = 0; t < 100 && !(chg & 16); ++t) { delay_us(10000); if (!hub_class_request(d, 0xA3, 0, 0, (UINT16)p, buf, bp, 4, 1)) { st = buf[0] | (buf[1] << 8); chg = buf[2] | (buf[3] << 8); } }
        hub_class_request(d, 0x23, 1, 20, (UINT16)p, 0, 0, 0, 0);                                          /* CLEAR_FEATURE C_PORT_RESET */
        if (!(st & 2)) continue;                                                                           /* not enabled */
        UINT32 sp = (st & 0x200) ? 2 : (st & 0x400) ? 3 : 1;                                               /* low, high, else full speed (xHCI speed codes) */
        setup_device_at(route | (p << (4 * depth)), depth + 1, root_port, (UINT32)slot, p, speed, sp);
    }
    return 1;
}
static int setup_device_at(UINT32 route, UINT32 depth, UINT32 port, UINT32 hub_slot, UINT32 hub_port, UINT32 hub_speed, UINT32 speed);
static int setup_device(UINT32 port, UINT32 speed) { return setup_device_at(0, 0, port, 0, 0, 0, speed); }
/* A device at the end of `route` (the port numbers of the hubs on the way, one nibble per tier, root first), `port` being the root port it hangs from. Behind a high-speed hub a low or
 * full speed device also needs the hub's transaction translator (slot context dword 2). */
static int setup_device_at(UINT32 route, UINT32 depth, UINT32 port, UINT32 hub_slot, UINT32 hub_port, UINT32 hub_speed, UINT32 speed) {
    unsigned idx = ndev; for (unsigned i = 0; i < ndev; ++i) if (dev[i].gone) { idx = i; break; }
    if (idx >= CALDERA_USB_MAX_HID && msc.ok) return 0;
    static udev_t spare; udev_t *d = idx < CALDERA_USB_MAX_HID ? &dev[idx] : &spare; UINT64 ph; int slot = 0;
    for (UINT64 z = 0; z < sizeof *d; ++z) ((volatile UINT8 *)d)[z] = 0;
    if (command(0, 0, 9u << 10, &slot) != 1 || slot <= 0 || (UINT32)slot > max_slots) { say("USB: no device slot available", ""); return 0; }
    d->slot = (UINT8)slot; d->port = (UINT8)port; d->speed = (UINT8)speed;
    d->out_ctx = carve(32 * (UINT64)csz, 64, &d->out_phys); UINT8 *in_ctx = carve(33 * (UINT64)csz, 64, &ph); UINT64 in_phys = ph;
    if (!d->out_ctx || !in_ctx || !ring_new(&d->ep0, 16)) return 0;
    dcbaa[slot] = d->out_phys;
    UINT32 *ic = (UINT32 *)in_ctx; ic[1] = 3;                                                      /* add flags: slot and endpoint 0 */
    UINT32 *sc = (UINT32 *)(in_ctx + csz); sc[0] = route | (speed << 20) | (1u << 27); sc[1] = port << 16; if (hub_slot && hub_speed == 3 && speed < 3) sc[2] = hub_slot | (hub_port << 8);
    UINT32 mps = speed == 2 ? 8 : speed == 4 ? 512 : 64;
    UINT32 *ec = (UINT32 *)(in_ctx + 2 * csz); ec[1] = (3u << 1) | (4u << 3) | (mps << 16); ec[2] = (UINT32)d->ep0.phys | 1; ec[3] = (UINT32)(d->ep0.phys >> 32); ec[4] = 8;
    int rc = command((UINT32)in_phys, (UINT32)(in_phys >> 32), (11u << 10) | ((UINT32)slot << 24), 0);
    if (rc != 1) { say("USB: address device failed", ""); return 0; }
    UINT8 *buf = carve(512, 64, &ph); UINT64 bp = ph; if (!buf) return 0;
    if (control_xfer(d, 0x80, 6, 0x0100, 0, buf, bp, 18, 1)) { say("USB: could not read the device descriptor", ""); return 0; }
    if (buf[4] == 9 && depth < 4) { static udev_t hubs[4]; hubs[depth] = *d; return setup_hub(&hubs[depth], slot, route, depth, port, speed, in_phys, in_ctx, buf, bp); }     /* a hub: its state moves out of the shared slot so the devices behind it cannot overwrite it */
    if (control_xfer(d, 0x80, 6, 0x0200, 0, buf, bp, 9, 1)) return 0;
    UINT32 total = buf[2] | (buf[3] << 8); if (total > 500) total = 500;
    if (control_xfer(d, 0x80, 6, 0x0200, 0, buf, bp, (UINT16)total, 1)) return 0;
    UINT8 cfgval = buf[5];
    { int mi = -1, ein = 0, eout = 0, min_ = 0, mout = 0;                                              /* a mass storage interface (class 8, SCSI, bulk-only) with a bulk IN and a bulk OUT endpoint? */
      for (UINT32 o = 9; o + 2 <= total && buf[o];) {
          UINT8 len = buf[o], type = buf[o + 1];
          if (type == 4) { if (mi >= 0 && ein && eout) break; mi = (buf[o + 5] == 8 && buf[o + 6] == 6 && buf[o + 7] == 0x50) ? buf[o + 2] : -1; ein = eout = 0; }
          else if (type == 5 && mi >= 0 && (buf[o + 3] & 3) == 2) { if (buf[o + 2] & 0x80) { ein = buf[o + 2] & 15; min_ = buf[o + 4] | (buf[o + 5] << 8); } else { eout = buf[o + 2] & 15; mout = buf[o + 4] | (buf[o + 5] << 8); } }
          o += len;
      }
      if (mi >= 0 && ein && eout && !msc.ok) return setup_msc(d, slot, route, hub_slot, hub_port, hub_speed, port, speed, cfgval, (UINT32)ein, (UINT32)eout, (UINT32)min_, (UINT32)mout, in_phys, in_ctx); }
    int iface = -1, sub = 0, proto = 0, ep = 0, epmps = 8, epint = 10; UINT32 rlen = 0;
    for (UINT32 o = 9; o + 2 <= total && buf[o];) {
        UINT8 len = buf[o], type = buf[o + 1];
        if (type == 4) { if (iface >= 0 && ep) break; iface = buf[o + 2]; if (buf[o + 5] == 3) { sub = buf[o + 6]; proto = buf[o + 7]; } else iface = -1; }
        else if (type == 0x21 && iface >= 0 && len >= 9) rlen = buf[o + 7] | (buf[o + 8] << 8);
        else if (type == 5 && iface >= 0 && !ep && (buf[o + 2] & 0x80) && (buf[o + 3] & 3) == 3) { ep = buf[o + 2] & 15; epmps = buf[o + 4] | (buf[o + 5] << 8); epint = buf[o + 6]; }
        o += len;
    }
    if (iface < 0 || !ep || idx >= CALDERA_USB_MAX_HID) return 0;                                                                /* not a HID device with an interrupt IN endpoint */
    d->abs = 0;
    if (rlen && rlen <= 500 && !control_xfer(d, 0x81, 6, 0x2200, (UINT16)iface, buf, bp, (UINT16)rlen, 1)) for (UINT32 i = 0; i + 2 < rlen; ++i) if (buf[i] == 0x26 && buf[i + 1] == 0xFF && buf[i + 2] == 0x7F) d->abs = 1;
    d->kind = (sub == 1 && proto == 1) ? 1 : (sub == 1 && proto == 2) ? 2 : d->abs ? 3 : proto == 2 ? 2 : 0;
    if (!d->kind) { say("USB: a HID device this driver cannot interpret was ignored", ""); return 0; }
    if (control_xfer(d, 0x00, 9, cfgval, 0, 0, 0, 0, 0)) return 0;                                  /* SET_CONFIGURATION */
    if (sub == 1) { control_xfer(d, 0x21, 0x0B, 0, (UINT16)iface, 0, 0, 0, 0); }                      /* SET_PROTOCOL: boot */
    control_xfer(d, 0x21, 0x0A, 0, (UINT16)iface, 0, 0, 0, 0);                                      /* SET_IDLE: only report changes */
    d->dci = (UINT32)ep * 2 + 1; d->mps = (UINT32)epmps;
    if (!ring_new(&d->intr, 16)) return 0; d->buf = carve(15 * 16, 64, &d->buf_phys); if (!d->buf) return 0;
    for (UINT32 i = 0; i < 32 * csz / 4; ++i) ((UINT32 *)in_ctx)[i] = 0; ((UINT32 *)in_ctx)[33 * csz / 4 - 1] = 0;
    ic = (UINT32 *)in_ctx; ic[1] = 1u | (1u << d->dci);
    sc = (UINT32 *)(in_ctx + csz); sc[0] = route | (speed << 20) | (d->dci << 27); sc[1] = port << 16; if (hub_slot && hub_speed == 3 && speed < 3) sc[2] = hub_slot | (hub_port << 8);
    UINT32 interval; if (speed == 3 || speed == 4) interval = epint > 0 ? (UINT32)epint - 1 : 0; else { UINT32 v = (UINT32)epint * 8, e = 0; while ((2u << e) <= v) ++e; interval = e; }
    ec = (UINT32 *)(in_ctx + (1 + d->dci) * csz); ec[0] = interval << 16; ec[1] = (3u << 1) | (7u << 3) | ((UINT32)epmps << 16); ec[2] = (UINT32)d->intr.phys | 1; ec[3] = (UINT32)(d->intr.phys >> 32); ec[4] = 8 | (8u << 16);
    if (command((UINT32)in_phys, (UINT32)(in_phys >> 32), (12u << 10) | ((UINT32)slot << 24), 0) != 1) { say("USB: configure endpoint failed", ""); return 0; }
    for (UINT32 i = 0; i < 15 * 16; ++i) d->buf[i] = 0;
    d->hs.mod = 0; d->hs.buttons = 0; for (int i = 0; i < 6; ++i) d->hs.keys[i] = 0;
    for (UINT32 s = 0; s < 15; ++s) { UINT64 b = d->buf_phys + 16ull * d->intr.enq; ring_push(&d->intr, (UINT32)b, (UINT32)(b >> 32), (UINT32)(epmps < 8 ? 8 : epmps), (1u << 10) | (1u << 5)); }       /* 15 report buffers in flight: slot n always uses buffer n */
    ring_db(d->slot, d->dci);
    d->ok = 1; d->gone = 0; if (idx == ndev) ++ndev;
    say("USB: HID device ready: ", d->kind == 1 ? "keyboard" : d->kind == 2 ? "mouse" : "tablet");
    return 1;
}

static void attach_port(UINT32 port) {
    UINT32 off = 0x400 + 0x10 * (port - 1), sc = rd32(opr, off);
    if (!(sc & 1)) return;                                                                            /* nothing connected */
    wr32(opr, off, (sc & 0x0E01C3E0u & ~0x00FE0000u) | (1u << 4));                                     /* reset the port (keep the power bit, do not touch change bits) */
    for (int i = 0; i < 500 && !(rd32(opr, off) & (1u << 21)); ++i) delay_us(1000);
    sc = rd32(opr, off); wr32(opr, off, (sc & 0x0E01C3E0u & ~0x00FE0000u) | (1u << 21));                /* acknowledge the reset-complete bit */
    sc = rd32(opr, off); if (!(sc & 2)) return;                                                        /* not enabled */
    setup_device(port, (sc >> 10) & 15);
}
int caldera_usb_init(caldera_pmm *pmm, void (*log)(const char *)) {
    pm = pmm; logf = log; ndev = 0;
    caldera_pci_dev p; int found = 0;
    for (unsigned i = 0; i < caldera_pci_count() && !found; ++i) if (caldera_pci_get(i, &p) && (caldera_pci_cfg_read(&p, 8) >> 8) == 0x0C0330) found = 1;
    if (!found) return 0;
    UINT64 size = 0, bar = caldera_pci_bar(&p, 0, &size); if (!bar) return 0;
    caldera_pci_enable(&p);
    capr = (volatile UINT8 *)(UINTN)bar; opr = capr + (rd32(capr, 0) & 0xFF); rtr = capr + (rd32(capr, 0x18) & ~0x1Fu); dbr = capr + (rd32(capr, 0x14) & ~3u);
    UINT32 hcs1 = rd32(capr, 4), hcs2 = rd32(capr, 8), hcc = rd32(capr, 0x10);
    max_slots = hcs1 & 255; max_ports = hcs1 >> 24; csz = (hcc & 4) ? 64 : 32;
    if (max_slots > 8) max_slots = 8;
    arena_size = 64 * 4096; arena_phys = caldera_pmm_alloc_contiguous(pmm, 64); if (!arena_phys) return 0; arena = (UINT8 *)(UINTN)arena_phys; arena_used = 0;
    for (UINT64 i = 0; i < arena_size; ++i) arena[i] = 0;
    wr32(opr, 0, rd32(opr, 0) & ~1u); for (int i = 0; i < 100 && !(rd32(opr, 4) & 1); ++i) delay_us(1000);        /* stop, then reset */
    wr32(opr, 0, 2); for (int i = 0; i < 1000 && ((rd32(opr, 0) & 2) || (rd32(opr, 4) & (1u << 11))); ++i) delay_us(1000);
    if ((rd32(opr, 4) & (1u << 11)) || (rd32(opr, 0) & 2)) { say("USB: the controller did not reset", ""); return 0; }
    wr32(opr, 0x38, max_slots);
    UINT64 ph; dcbaa = carve(256 * 8, 64, &ph); UINT64 dcbaa_phys = ph; ring_new(&cmd, 64); evr = carve(64 * 16, 64, &evr_phys);
    UINT64 *erst = carve(16, 64, &ph); UINT64 erst_phys = ph;
    UINT32 scratch = ((hcs2 >> 27) & 31) | (((hcs2 >> 21) & 31) << 5);
    if (scratch) { UINT64 *arr = carve(scratch * 8, 64, &ph); dcbaa[0] = ph; for (UINT32 i = 0; i < scratch; ++i) { UINT64 pg; if (!carve(4096, 4096, &pg)) return 0; arr[i] = pg; } }
    if (!dcbaa || !evr || !erst || !cmd.base) return 0;
    wr64(opr, 0x30, dcbaa_phys); wr64(opr, 0x18, cmd.phys | 1);
    erst[0] = evr_phys; erst[1] = 64; ev_deq = 0; ev_cycle = 1;
    wr32(rtr, 0x20 + 8, 1); wr64(rtr, 0x20 + 0x18, evr_phys); wr64(rtr, 0x20 + 0x10, erst_phys);
    wr32(opr, 0, 1); for (int i = 0; i < 100 && (rd32(opr, 4) & 1); ++i) delay_us(1000);                  /* run */
    if (rd32(opr, 4) & 1) { say("USB: the controller would not start", ""); return 0; }
    for (UINT32 port = 1; port <= max_ports; ++port) attach_port(port);
    ctrl_up = 1;
    return (int)ndev;
}

static void detach_port(UINT32 port, caldera_usb_emit emit, void *ctx, unsigned base) {
    for (unsigned i = 0; i < ndev; ++i) if (dev[i].ok && dev[i].port == port) {
        udev_t *d = &dev[i]; UINT8 zero[8] = {0}; hid_event ev[HID_MAX_EVENTS];
        int n = d->kind == 1 ? hid_keyboard_report(&d->hs, zero, 8, ev) : d->kind == 2 ? hid_mouse_report(&d->hs, zero, 4, ev) : 0;          /* release whatever was held */
        for (int k = 0; k < n; ++k) emit(ctx, base + i, ev[k].type, ev[k].code, ev[k].value);
        d->ok = 0; d->gone = 1; command(0, 0, (10u << 10) | ((UINT32)d->slot << 24), 0); dcbaa[d->slot] = 0;
        say("USB: HID device removed: ", d->kind == 1 ? "keyboard" : d->kind == 2 ? "mouse" : "tablet");
    }
    if (msc.ok && msc_port == port) { msc.ok = 0; command(0, 0, (10u << 10) | ((UINT32)msc.slot << 24), 0); dcbaa[msc.slot] = 0; say("USB: mass storage device removed", ""); }
}
void caldera_usb_poll(caldera_usb_emit emit, void *ctx, unsigned base) {
    if (!ctrl_up) return;
    drain_events();
    if (port_event) {
        UINT32 m = port_event; port_event = 0;
        for (UINT32 port = 1; port <= max_ports && port < 32; ++port) if (m & (1u << port)) {
            UINT32 off = 0x400 + 0x10 * (port - 1), sc = rd32(opr, off);
            wr32(opr, off, (sc & 0x0E01C3E0u) | (sc & 0x00FE0000u));                                      /* acknowledge the change bits (write 1 to clear) */
            int known = msc.ok && msc_port == port; for (unsigned i = 0; i < ndev; ++i) known |= dev[i].ok && dev[i].port == port;
            if ((sc & 1) && !known) attach_port(port); else if (!(sc & 1) && known) detach_port(port, emit, ctx, base);
        }
    }
    UINT8 touched[CALDERA_USB_MAX_HID] = {0};
    while (fifo_count) {
        unsigned i = fifo[fifo_head].dev; UINT32 slot = fifo[fifo_head].slot, code = fifo[fifo_head].code; fifo_head = (fifo_head + 1) % 128; --fifo_count;
        udev_t *d = &dev[i]; if (!d->ok) continue; touched[i] = 1;
        if (code == 1 || code == 13) {
            const UINT8 *r = d->buf + 16 * slot; hid_event ev[HID_MAX_EVENTS];
            int n = d->kind == 1 ? hid_keyboard_report(&d->hs, r, 8, ev) : d->kind == 2 ? hid_mouse_report(&d->hs, r, 4, ev) : hid_tablet_report(&d->hs, r, 8, ev);
            for (int k = 0; k < n; ++k) emit(ctx, base + i, ev[k].type, ev[k].code, ev[k].value);
        }
        UINT64 b = d->buf_phys + 16ull * d->intr.enq;                                               /* the freed slot is the next one in line */
        ring_push(&d->intr, (UINT32)b, (UINT32)(b >> 32), (UINT32)(d->mps < 8 ? 8 : d->mps), (1u << 10) | (1u << 5));
    }
    for (unsigned i = 0; i < ndev; ++i) if (touched[i] && dev[i].ok) ring_db(dev[i].slot, dev[i].dci);
}
const char *caldera_usb_name(unsigned i) { return i < ndev ? (dev[i].kind == 1 ? "keyboard" : dev[i].kind == 2 ? "mouse" : "tablet") : ""; }
int caldera_usb_is_absolute(unsigned i) { return i < ndev && dev[i].kind == 3; }

int caldera_usb_msc_present(void) { return msc.ok; }
UINT64 caldera_usb_msc_sectors(void) { return msc.ok ? msc.sectors : 0; }
int caldera_usb_msc_read(UINT64 lba, UINT32 count, void *out) {
    if (!msc.ok || !count || lba + count > msc.sectors) return -1;
    UINT8 *o = out;
    while (count) {
        UINT32 n = count > 64 ? 64 : count; UINT8 cdb[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        put_be32(cdb + 2, (UINT32)lba); cdb[7] = (UINT8)(n >> 8); cdb[8] = (UINT8)n;
        if (msc_command(cdb, 10, 1, n * 512)) return -2;
        for (UINT32 i = 0; i < n * 512; ++i) o[i] = msc.buf[64 + i];
        o += n * 512; lba += n; count -= n;
    }
    return 0;
}
int caldera_usb_msc_write(UINT64 lba, UINT32 count, const void *in) {
    if (!msc.ok || !count || lba + count > msc.sectors) return -1;
    const UINT8 *p = in;
    while (count) {
        UINT32 n = count > 64 ? 64 : count; UINT8 cdb[10] = { 0x2A, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        put_be32(cdb + 2, (UINT32)lba); cdb[7] = (UINT8)(n >> 8); cdb[8] = (UINT8)n;
        for (UINT32 i = 0; i < n * 512; ++i) msc.buf[64 + i] = p[i];
        if (msc_command(cdb, 10, 0, n * 512)) return -2;
        p += n * 512; lba += n; count -= n;
    }
    return 0;
}

int caldera_usb_controller(void) { return ctrl_up; }
