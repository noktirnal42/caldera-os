#ifndef CALDERA_INPUT_CORE_H
#define CALDERA_INPUT_CORE_H
#include <stdint.h>
/* Input decoding for the desktop, independent of any bus: it consumes Linux-style input events (type, code, value: what virtio-input delivers) from up
 * to INPUT_MAX_DEVICES devices and produces desktop events: pointer moves, button presses, scrolling and key presses with the US keyboard layout
 * applied (shift, caps lock). Absolute pointers (tablets, touchscreens, absolute touchpads) are scaled to the screen; relative pointers (mice,
 * relative touchpads) accumulate. Pure integer logic, host-tested, with no allocation: a bad or hostile device can only produce events inside the
 * screen and a bounded queue (overflow is counted and the newest events are dropped). */
#define INPUT_MAX_DEVICES 4
#define INPUT_QUEUE 128
#define INPUT_PENDING_BUTTONS 8
enum { EV_SYN = 0, EV_KEY = 1, EV_REL = 2, EV_ABS = 3 };
enum { REL_X = 0, REL_Y = 1, REL_HWHEEL = 6, REL_WHEEL = 8 };
enum { ABS_X = 0, ABS_Y = 1 };
enum { BTN_LEFT = 0x110, BTN_RIGHT = 0x111, BTN_MIDDLE = 0x112, BTN_TOUCH = 0x14a };          /* BTN_TOUCH (a finger on a touchpad or screen) acts as the left button */
typedef enum { INPUT_EV_NONE = 0, INPUT_EV_POINTER_MOVE, INPUT_EV_POINTER_DOWN, INPUT_EV_POINTER_UP, INPUT_EV_SCROLL, INPUT_EV_KEY } input_kind;
enum { INPUT_MOD_SHIFT = 1, INPUT_MOD_CTRL = 2, INPUT_MOD_ALT = 4, INPUT_MOD_META = 8, INPUT_MOD_CAPS = 16 };
/* `key` is an ASCII character (Enter is '\n', Tab '\t', Backspace 8, Escape 27, Delete 127) or one of these for keys without a character. */
enum { INPUT_KEY_UP = 0x101, INPUT_KEY_DOWN, INPUT_KEY_LEFT, INPUT_KEY_RIGHT, INPUT_KEY_HOME, INPUT_KEY_END, INPUT_KEY_PGUP, INPUT_KEY_PGDN, INPUT_KEY_INSERT,
       INPUT_KEY_F1 = 0x120 };                                                                  /* F1..F12 = INPUT_KEY_F1 + 0..11 */
typedef struct { int kind, x, y, button, dz, key, mods; } input_event;                          /* button: 0 left, 1 right, 2 middle; dz: scroll steps (+ away from the user) */
typedef struct {
    int sw, sh, x, y;
    int abs_min[INPUT_MAX_DEVICES][2], abs_max[INPUT_MAX_DEVICES][2];
    uint8_t keys[32];                                   /* bitmap of the keyboard keys currently held (codes 0..255) */
    int caps;                                           /* caps lock state */
    uint8_t buttons;                                    /* bit n: button n is down */
    int moved, scroll;                                  /* this frame's pending movement and scrolling */
    struct { uint8_t button, down; } pend[INPUT_PENDING_BUTTONS]; int npend;
    uint32_t repeat_code, repeat_at_ms; unsigned repeat_on;      /* key-repeat state (repeat_on: a key is armed) */
    uint32_t now_ms;
    input_event q[INPUT_QUEUE]; unsigned head, count, dropped;
} input_t;
void input_init(input_t *in, int screen_w, int screen_h);
/* The range an absolute axis reports (axis 0 = X, 1 = Y); until set, 0..32767 (QEMU's tablet). A range with max <= min is ignored. */
void input_set_abs_range(input_t *in, unsigned dev, unsigned axis, int min, int max);
void input_feed(input_t *in, unsigned dev, unsigned type, unsigned code, int value);
int input_pop(input_t *in, input_event *out);           /* 1 and fills *out, or 0 if the queue is empty */
/* Software key repeat: after INPUT_REPEAT_DELAY_MS a held repeatable key repeats every INPUT_REPEAT_INTERVAL_MS until released. `now_ms` is a
 * monotonic millisecond clock. Repeats go through the same US-layout mapping as the original press. */
#define INPUT_REPEAT_DELAY_MS 400u
#define INPUT_REPEAT_INTERVAL_MS 50u
void input_tick(input_t *in, uint32_t now_ms);
void input_set_pointer(input_t *in, int x, int y);       /* warp the pointer (clamped); queues nothing */
int input_modifiers(const input_t *in);
#endif
