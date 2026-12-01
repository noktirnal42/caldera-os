#ifndef CALDERA_USB_HID_H
#define CALDERA_USB_HID_H
#include <stdint.h>
/* USB HID input reports to Linux-style input events (the form kernel/input_core.c consumes). Pure: keyboards in the boot protocol (modifier byte + up to six
 * keys; presses and releases are found by comparing with the previous report), mice in the boot protocol (buttons, dx, dy, optional wheel), and absolute
 * pointers in QEMU's usb-tablet layout (buttons, 16-bit x and y over 0..32767, wheel). A report with the "phantom" error code (0x01 in every key slot: too many
 * keys held) changes nothing. Host-tested; the xHCI driver (kernel/arch/aarch64/xhci.c) moves the bytes. */
typedef struct { uint16_t type, code; int32_t value; } hid_event;
typedef struct { uint8_t keys[6]; uint8_t mod, buttons; } hid_state;
#define HID_MAX_EVENTS 24
int hid_keyboard_report(hid_state *s, const uint8_t *r, unsigned len, hid_event *out);    /* returns the number of events written (<= HID_MAX_EVENTS) */
int hid_mouse_report(hid_state *s, const uint8_t *r, unsigned len, hid_event *out);
int hid_tablet_report(hid_state *s, const uint8_t *r, unsigned len, hid_event *out);
int hid_usage_to_linux(unsigned usage);                                                     /* the Linux key code for a keyboard usage, or 0 */
#endif
