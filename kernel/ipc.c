#include "ipc.h"

/* Nonblocking. Each operation is atomic against other tasks and interrupt handlers (it runs under the
 * channel's lock), so one producer and one consumer, or several of either, may share a channel. */
void caldera_channel_init(caldera_channel *channel) {
    if (!channel) return;
    caldera_lock_init(&channel->lock);
    channel->head = 0;
    channel->count = 0;
}

int caldera_channel_send(caldera_channel *channel, const caldera_message *message) {
    if (!channel || !message) return -1;
    caldera_irq_flags flags = caldera_lock_acquire(&channel->lock);
    int result;
    if (channel->head >= CALDERA_CHANNEL_CAPACITY || channel->count > CALDERA_CHANNEL_CAPACITY) result = -1;
    else if (channel->count == CALDERA_CHANNEL_CAPACITY) result = 0;
    else {
        UINT32 tail = (channel->head + channel->count) % CALDERA_CHANNEL_CAPACITY;
        channel->messages[tail] = *message;
        ++channel->count;
        result = 1;
    }
    caldera_lock_release(&channel->lock, flags);
    return result;
}

int caldera_channel_receive(caldera_channel *channel, caldera_message *message) {
    if (!channel || !message) return -1;
    caldera_irq_flags flags = caldera_lock_acquire(&channel->lock);
    int result;
    if (channel->head >= CALDERA_CHANNEL_CAPACITY || channel->count > CALDERA_CHANNEL_CAPACITY) result = -1;
    else if (!channel->count) result = 0;
    else {
        *message = channel->messages[channel->head];
        channel->head = (channel->head + 1) % CALDERA_CHANNEL_CAPACITY;
        --channel->count;
        result = 1;
    }
    caldera_lock_release(&channel->lock, flags);
    return result;
}
