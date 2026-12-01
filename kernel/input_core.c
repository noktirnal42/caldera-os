#include "input_core.h"

static void zero(void *p, unsigned n) { unsigned char *b = p; while (n--) *b++ = 0; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* US layout, Linux key codes (linux/input-event-codes.h): the two tables are filled once from short strings. */
static uint16_t plain_map[128], shift_map[128];
static int maps_built;
static void put_run(uint16_t *map, unsigned first, const char *chars) { for (unsigned i = 0; chars[i]; ++i) map[first + i] = (uint16_t)(unsigned char)chars[i]; }
static void build_maps(void) {
    if (maps_built) return;
    zero(plain_map, sizeof plain_map); zero(shift_map, sizeof shift_map);
    plain_map[1] = shift_map[1] = 27;
    put_run(plain_map, 2, "1234567890-="); put_run(shift_map, 2, "!@#$%^&*()_+");
    plain_map[14] = shift_map[14] = 8; plain_map[15] = shift_map[15] = '\t';
    put_run(plain_map, 16, "qwertyuiop[]"); put_run(shift_map, 16, "QWERTYUIOP{}");
    plain_map[28] = shift_map[28] = '\n';
    put_run(plain_map, 30, "asdfghjkl;'`"); put_run(shift_map, 30, "ASDFGHJKL:\"~");
    plain_map[43] = '\\'; shift_map[43] = '|';
    put_run(plain_map, 44, "zxcvbnm,./"); put_run(shift_map, 44, "ZXCVBNM<>?");
    plain_map[57] = shift_map[57] = ' ';
    /* keypad, with num lock assumed on */
    put_run(plain_map, 71, "789-456+1230."); put_run(shift_map, 71, "789-456+1230.");
    plain_map[55] = shift_map[55] = '*'; plain_map[96] = shift_map[96] = '\n'; plain_map[98] = shift_map[98] = '/';
    for (unsigned i = 0; i < 10; ++i) plain_map[59 + i] = shift_map[59 + i] = (uint16_t)(INPUT_KEY_F1 + i);          /* F1..F10 */
    plain_map[87] = shift_map[87] = INPUT_KEY_F1 + 10; plain_map[88] = shift_map[88] = INPUT_KEY_F1 + 11;
    plain_map[102] = shift_map[102] = INPUT_KEY_HOME; plain_map[103] = shift_map[103] = INPUT_KEY_UP; plain_map[104] = shift_map[104] = INPUT_KEY_PGUP;
    plain_map[105] = shift_map[105] = INPUT_KEY_LEFT; plain_map[106] = shift_map[106] = INPUT_KEY_RIGHT; plain_map[107] = shift_map[107] = INPUT_KEY_END;
    plain_map[108] = shift_map[108] = INPUT_KEY_DOWN; plain_map[109] = shift_map[109] = INPUT_KEY_PGDN; plain_map[110] = shift_map[110] = INPUT_KEY_INSERT;
    plain_map[111] = shift_map[111] = 127;
    maps_built = 1;
}
enum { K_LCTRL = 29, K_LSHIFT = 42, K_RSHIFT = 54, K_LALT = 56, K_CAPS = 58, K_RCTRL = 97, K_RALT = 100, K_LMETA = 125, K_RMETA = 126 };

static int key_down(const input_t *in, unsigned code) { return code < 256 && (in->keys[code >> 3] >> (code & 7)) & 1; }
int input_modifiers(const input_t *in) {
    return (key_down(in, K_LSHIFT) || key_down(in, K_RSHIFT) ? INPUT_MOD_SHIFT : 0) | (key_down(in, K_LCTRL) || key_down(in, K_RCTRL) ? INPUT_MOD_CTRL : 0) |
           (key_down(in, K_LALT) || key_down(in, K_RALT) ? INPUT_MOD_ALT : 0) | (key_down(in, K_LMETA) || key_down(in, K_RMETA) ? INPUT_MOD_META : 0) |
           (in->caps ? INPUT_MOD_CAPS : 0);
}

void input_init(input_t *in, int sw, int sh) {
    zero(in, sizeof *in); build_maps();
    in->sw = sw > 0 ? sw : 1; in->sh = sh > 0 ? sh : 1; in->x = in->sw / 2; in->y = in->sh / 2;
    for (unsigned d = 0; d < INPUT_MAX_DEVICES; ++d) for (unsigned a = 0; a < 2; ++a) { in->abs_min[d][a] = 0; in->abs_max[d][a] = 32767; }
}
void input_set_abs_range(input_t *in, unsigned dev, unsigned axis, int min, int max) {
    if (dev < INPUT_MAX_DEVICES && axis < 2 && max > min) { in->abs_min[dev][axis] = min; in->abs_max[dev][axis] = max; }
}
void input_set_pointer(input_t *in, int x, int y) { in->x = clampi(x, 0, in->sw - 1); in->y = clampi(y, 0, in->sh - 1); }

static void push(input_t *in, const input_event *e) {
    if (in->count >= INPUT_QUEUE) { ++in->dropped; return; }
    in->q[(in->head + in->count++) % INPUT_QUEUE] = *e;
}
int input_pop(input_t *in, input_event *out) {
    if (!in->count) return 0;
    *out = in->q[in->head]; in->head = (in->head + 1) % INPUT_QUEUE; --in->count;
    return 1;
}

static int emit_key(input_t *in, unsigned code) {
    if (code >= 128) return 0;
    int mods = input_modifiers(in);
    int shift = mods & INPUT_MOD_SHIFT;
    unsigned plain = plain_map[code];
    int letter = plain >= 'a' && plain <= 'z';
    int use_shift = letter ? (shift != 0) != (in->caps != 0) : shift != 0;
    unsigned ch = use_shift ? shift_map[code] : plain;
    if (!ch) return 0;                                                                /* modifiers and keys we have no meaning for */
    input_event e = { INPUT_EV_KEY, in->x, in->y, 0, 0, (int)ch, mods };
    push(in, &e); return 1;
}

static void flush_frame(input_t *in) {
    if (in->moved) { in->moved = 0; input_event e = { INPUT_EV_POINTER_MOVE, in->x, in->y, 0, 0, 0, input_modifiers(in) }; push(in, &e); }
    for (int i = 0; i < in->npend; ++i) {
        input_event e = { in->pend[i].down ? INPUT_EV_POINTER_DOWN : INPUT_EV_POINTER_UP, in->x, in->y, in->pend[i].button, 0, 0, input_modifiers(in) };
        push(in, &e);
    }
    in->npend = 0;
    if (in->scroll) { input_event e = { INPUT_EV_SCROLL, in->x, in->y, 0, in->scroll, 0, input_modifiers(in) }; in->scroll = 0; push(in, &e); }
}

static void set_button(input_t *in, unsigned button, int down) {
    unsigned bit = 1u << button;
    if (down == ((in->buttons & bit) != 0)) return;                                   /* a repeated press or a release of a button that is not down */
    if (in->npend >= INPUT_PENDING_BUTTONS) flush_frame(in);                          /* a device that sends many transitions without SYN: do not lose them */
    in->buttons = (uint8_t)(down ? in->buttons | bit : in->buttons & ~bit);
    in->pend[in->npend].button = (uint8_t)button; in->pend[in->npend].down = (uint8_t)down; ++in->npend;
}

void input_feed(input_t *in, unsigned dev, unsigned type, unsigned code, int value) {
    if (dev >= INPUT_MAX_DEVICES) return;
    if (type == EV_SYN) { if (code == 0) flush_frame(in); return; }
    if (type == EV_ABS) {
        if (code > ABS_Y) return;
        int lo = in->abs_min[dev][code], hi = in->abs_max[dev][code];
        int64_t span = (int64_t)hi - lo; int64_t pos = (int64_t)clampi(value, lo, hi) - lo;
        int size = code == ABS_X ? in->sw : in->sh;
        int v = (int)(pos * (size - 1) / span);
        if (code == ABS_X) { if (v != in->x) { in->x = v; in->moved = 1; } } else if (v != in->y) { in->y = v; in->moved = 1; }
    } else if (type == EV_REL) {
        if (code == REL_X) { int nx = clampi((int)((int64_t)in->x + value), 0, in->sw - 1); if (nx != in->x) { in->x = nx; in->moved = 1; } }
        else if (code == REL_Y) { int ny = clampi((int)((int64_t)in->y + value), 0, in->sh - 1); if (ny != in->y) { in->y = ny; in->moved = 1; } }
        else if (code == REL_WHEEL) in->scroll = clampi(in->scroll + clampi(value, -64, 64), -64, 64);
    } else if (type == EV_KEY) {
        if (code == BTN_LEFT || code == BTN_TOUCH) set_button(in, 0, value != 0);
        else if (code == BTN_RIGHT) set_button(in, 1, value != 0);
        else if (code == BTN_MIDDLE) set_button(in, 2, value != 0);
        else if (code < 256) {
            int was = key_down(in, code);
            if (value == 0) { in->keys[code >> 3] = (uint8_t)(in->keys[code >> 3] & ~(1u << (code & 7))); if (in->repeat_on && in->repeat_code == code) in->repeat_on = 0; return; }
            if (value == 2 && !was) return;                                           /* a repeat for a key we never saw go down */
            if (value == 1 && was) return;                                            /* a duplicate press */
            if (value == 1) {
                in->keys[code >> 3] = (uint8_t)(in->keys[code >> 3] | (1u << (code & 7))); if (code == K_CAPS) in->caps = !in->caps;
                /* arm software key repeat if this key produces output */
                in->repeat_code = code; in->repeat_at_ms = in->now_ms + INPUT_REPEAT_DELAY_MS;
                { if (emit_key(in, code)) in->repeat_on = 1; else in->repeat_on = 0; return; }
            }
            emit_key(in, code);                                                       /* a hardware repeat (value == 2) */
            if (in->repeat_on && in->repeat_code == code) in->repeat_at_ms = in->now_ms + INPUT_REPEAT_INTERVAL_MS;
        }
    }
}

void input_tick(input_t *in, uint32_t now_ms) {
    in->now_ms = now_ms;
    if (!in->repeat_on || !in->repeat_code) return;
    unsigned code = in->repeat_code;
    if (!key_down(in, code)) { in->repeat_on = 0; return; }                           /* released */
    if ((int32_t)(now_ms - in->repeat_at_ms) < 0) return;
    if (emit_key(in, code)) in->repeat_at_ms = now_ms + INPUT_REPEAT_INTERVAL_MS; else in->repeat_on = 0;
    /* coalesce missed intervals so a busy frame cannot cause a burst */
    if ((int32_t)(in->repeat_at_ms - now_ms) < 0) in->repeat_at_ms = now_ms + INPUT_REPEAT_INTERVAL_MS;
}
