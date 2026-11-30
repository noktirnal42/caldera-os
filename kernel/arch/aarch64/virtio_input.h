#ifndef CALDERA_ARM64_VIRTIO_INPUT_H
#define CALDERA_ARM64_VIRTIO_INPUT_H
#include "virtio.h"
/* virtio-input (device id 18): keyboards, mice, tablets and touchpads. The device writes 8-byte Linux input events (type, code, value) into buffers the
 * driver keeps posted on queue 0; the driver reposts each buffer as soon as its event is copied out. Polled. The device's configuration space says what
 * it is (name) and, for absolute pointers, the range of each axis. Events go to kernel/input_core.c. */
#define VINPUT_OK 0
#define VINPUT_E_ARG (-1)
#define VINPUT_E_DEVICE (-2)
#define VINPUT_QUEUE_SIZE 64
typedef struct {
    caldera_virtio_dev dev;
    caldera_virtq q;
    caldera_pmm *pmm;
    UINT64 buf;                          /* one page: VINPUT_QUEUE_SIZE event buffers of 8 bytes */
    UINT8 slot_of[256];                  /* head descriptor -> buffer slot */
    int ready, has_abs;
    int abs_min[2], abs_max[2];        /* X and Y ranges when has_abs */
    char name[40];
    UINT32 bad_events;                   /* events of the wrong length or from an unknown buffer, dropped */
} caldera_vinput;
int caldera_vinput_init(caldera_vinput *d, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm);
void caldera_vinput_shutdown(caldera_vinput *d);
/* 1 and fills the event if one is ready, 0 if not, negative VINPUT_E_* on misuse. Never blocks. */
int caldera_vinput_poll(caldera_vinput *d, UINT16 *type, UINT16 *code, int *value);
#endif
