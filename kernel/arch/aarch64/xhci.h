#ifndef CALDERA_ARM64_XHCI_H
#define CALDERA_ARM64_XHCI_H
#include "pmm.h"
/* A small USB 3 host controller (xHCI) driver for USB HID input: finds the first xHCI controller on PCI, resets it, enumerates the devices on its root ports
 * (no hubs), reads their descriptors, and for each keyboard, mouse or absolute pointer sets up its interrupt endpoint. Reports are decoded by kernel/usb_hid.c into
 * Linux-style events. Polled (no interrupts), one controller, at most 4 HID devices, root-hub ports only, no hot-plug, no suspend, no isochronous or bulk endpoints.
 * DMA memory comes from the page allocator and is identity mapped; on real hardware with non-coherent DMA the rings would need cache maintenance (not done). Tested on
 * QEMU's qemu-xhci with usb-kbd, usb-mouse and usb-tablet only. */
#define CALDERA_USB_MAX_HID 4
typedef void (*caldera_usb_emit)(void *ctx, unsigned device, unsigned type, unsigned code, int value);
int caldera_usb_init(caldera_pmm *pmm, void (*log)(const char *));    /* the number of HID devices ready (0 if there is no controller or nothing HID attached) */
void caldera_usb_poll(caldera_usb_emit emit, void *ctx, unsigned device_base);   /* drain finished reports; device numbers passed to emit are device_base + index */
/* USB mass storage (bulk-only transport, SCSI read/write 10, 512-byte sectors): the first such device found. Calls return 0 on success. */
int caldera_usb_msc_present(void);
UINT64 caldera_usb_msc_sectors(void);
int caldera_usb_msc_read(UINT64 lba, UINT32 count, void *buffer);
int caldera_usb_msc_write(UINT64 lba, UINT32 count, const void *buffer);
int caldera_usb_controller(void);                                      /* a controller is running (devices may be plugged in later) */
const char *caldera_usb_name(unsigned index);                          /* "keyboard", "mouse" or "tablet" */
int caldera_usb_is_absolute(unsigned index);
#endif
