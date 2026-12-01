#include "usb_hid.h"
#include "input_core.h"
static const uint8_t letters[26] = { 30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44 };      /* usages 4..29: a..z */
int hid_usage_to_linux(unsigned u) {
    if (u >= 4 && u <= 29) return letters[u - 4];
    if (u >= 30 && u <= 38) return (int)(u - 30 + 2);                          /* 1..9 */
    if (u == 39) return 11;                                                     /* 0 */
    static const struct { uint8_t usage, code; } t[] = { {40,28},{41,1},{42,14},{43,15},{44,57},{45,12},{46,13},{47,26},{48,27},{49,43},{50,43},{51,39},{52,40},{53,41},{54,51},{55,52},{56,53},{57,58},
        {58,59},{59,60},{60,61},{61,62},{62,63},{63,64},{64,65},{65,66},{66,67},{67,68},{68,87},{69,88},{73,110},{74,102},{75,104},{76,111},{77,107},{78,109},{79,106},{80,105},{81,108},{82,103},
        {84,98},{85,55},{86,74},{87,78},{88,96},{89,79},{90,80},{91,81},{92,75},{93,76},{94,77},{95,71},{96,72},{97,73},{98,82},{99,83} };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; ++i) if (t[i].usage == u) return t[i].code;
    return 0;
}
static const uint8_t modcodes[8] = { 29, 42, 56, 125, 97, 54, 100, 126 };       /* bit 0..7: left ctrl, shift, alt, gui; right ctrl, shift, alt, gui */
static int emit(hid_event *o, int n, unsigned t, unsigned c, int v) { o[n].type = (uint16_t)t; o[n].code = (uint16_t)c; o[n].value = v; return n + 1; }

int hid_keyboard_report(hid_state *s, const uint8_t *r, unsigned len, hid_event *out) {
    if (len < 8) return 0;
    int phantom = 1; for (int i = 2; i < 8; ++i) if (r[i] != 1) phantom = 0;
    if (phantom) return 0;
    int n = 0;
    for (int b = 0; b < 8; ++b) { int was = (s->mod >> b) & 1, is = (r[0] >> b) & 1; if (was != is) n = emit(out, n, EV_KEY, modcodes[b], is); }
    for (int i = 0; i < 6; ++i) {                                                   /* keys that were down and are not any more */
        uint8_t u = s->keys[i]; if (u < 4) continue; int still = 0; for (int k = 2; k < 8; ++k) still |= r[k] == u;
        int c = hid_usage_to_linux(u); if (!still && c && n < HID_MAX_EVENTS - 2) n = emit(out, n, EV_KEY, (unsigned)c, 0);
    }
    for (int k = 2; k < 8; ++k) {                                                   /* new ones */
        uint8_t u = r[k]; if (u < 4) continue; int had = 0; for (int i = 0; i < 6; ++i) had |= s->keys[i] == u;
        int c = hid_usage_to_linux(u); if (!had && c && n < HID_MAX_EVENTS - 2) n = emit(out, n, EV_KEY, (unsigned)c, 1);
    }
    s->mod = r[0]; for (int i = 0; i < 6; ++i) s->keys[i] = r[2 + i];
    if (n) n = emit(out, n, EV_SYN, 0, 0);
    return n;
}
static int buttons(hid_state *s, uint8_t now, hid_event *out, int n) {
    static const uint16_t codes[3] = { BTN_LEFT, BTN_RIGHT, BTN_MIDDLE };
    for (int b = 0; b < 3; ++b) if (((s->buttons ^ now) >> b) & 1) n = emit(out, n, EV_KEY, codes[b], (now >> b) & 1);
    s->buttons = now; return n;
}
int hid_mouse_report(hid_state *s, const uint8_t *r, unsigned len, hid_event *out) {
    if (len < 3) return 0;
    int n = buttons(s, r[0], out, 0);
    if ((int8_t)r[1]) n = emit(out, n, EV_REL, REL_X, (int8_t)r[1]);
    if ((int8_t)r[2]) n = emit(out, n, EV_REL, REL_Y, (int8_t)r[2]);
    if (len >= 4 && (int8_t)r[3]) n = emit(out, n, EV_REL, REL_WHEEL, (int8_t)r[3]);
    if (n) n = emit(out, n, EV_SYN, 0, 0);
    return n;
}
int hid_tablet_report(hid_state *s, const uint8_t *r, unsigned len, hid_event *out) {
    if (len < 6) return 0;
    int n = buttons(s, r[0], out, 0);
    n = emit(out, n, EV_ABS, ABS_X, r[1] | (r[2] << 8)); n = emit(out, n, EV_ABS, ABS_Y, r[3] | (r[4] << 8));
    if ((int8_t)r[5]) n = emit(out, n, EV_REL, REL_WHEEL, (int8_t)r[5]);
    return emit(out, n, EV_SYN, 0, 0);
}
