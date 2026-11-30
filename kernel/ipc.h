#ifndef CALDERA_KERNEL_IPC_H
#define CALDERA_KERNEL_IPC_H
#include "../bootloader/uefi.h"
#include "lock.h"
#define CALDERA_CHANNEL_CAPACITY 8U
typedef struct { UINT32 type; UINT32 value; UINT64 request; } caldera_message;
typedef struct {
    caldera_message messages[CALDERA_CHANNEL_CAPACITY];
    UINT32 head, count;
    caldera_lock lock;
} caldera_channel;
void caldera_channel_init(caldera_channel *channel);
int caldera_channel_send(caldera_channel *channel, const caldera_message *message);
int caldera_channel_receive(caldera_channel *channel, caldera_message *message);
#endif
