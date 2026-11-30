#ifndef CALDERA_ARM64_VIRTIO_NET_H
#define CALDERA_ARM64_VIRTIO_NET_H
#include "virtio.h"

/* virtio-net over the modern transport: queue 0 receives, queue 1 transmits. No offloads, no mergeable receive buffers,
 * so every frame travels behind a plain 12-byte header. Polled (call recv from the network pump). */
#define VIRTIO_NET_F_MAC (1ULL << 5)
#define VIRTIO_NET_HDR_BYTES 12u
#define CALDERA_VNET_BUFFERS 16u            /* per direction */
#define CALDERA_VNET_BUFFER_BYTES 2048u
#define CALDERA_VNET_FRAME_MAX 1514u
enum { VNET_OK = 0, VNET_E_ARG = -1, VNET_E_DEVICE = -2, VNET_E_FULL = -3, VNET_E_SIZE = -4 };

typedef struct {
    caldera_virtio_dev dev;
    caldera_virtq rx, tx;
    UINT8 mac[6];
    int mac_from_device;
    caldera_pmm *pmm;
    UINT64 rx_pool, tx_pool, pool_pages;       /* DMA memory: 16 receive and 16 transmit buffers */
    UINT16 rx_buffer_of[CALDERA_VNET_BUFFERS * 2], tx_buffer_of[CALDERA_VNET_BUFFERS * 2];   /* descriptor head -> buffer index */
    UINT16 tx_free[CALDERA_VNET_BUFFERS]; UINT32 tx_free_count;
    UINT64 rx_frames, tx_frames, rx_dropped, tx_dropped;
} caldera_vnet;

int caldera_vnet_init(caldera_vnet *vn, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm);
void caldera_vnet_shutdown(caldera_vnet *vn);
/* Queue one Ethernet frame (14..1514 bytes) for transmission; finished transmit buffers are reclaimed first. */
int caldera_vnet_send(caldera_vnet *vn, const UINT8 *frame, UINT32 length);
/* The next received frame, copied out: 1 with *length set, 0 if none is waiting. Frames shorter than an Ethernet header
 * or longer than `capacity` are counted and dropped. The receive buffer is handed straight back to the device. */
int caldera_vnet_recv(caldera_vnet *vn, UINT8 *frame, UINT32 capacity, UINT32 *length);
#endif
