#include <assert.h>
#include <stdio.h>
#include "../kernel/ipc.h"
int main(void) {
    caldera_channel channel;
    caldera_message message = {1, 0, 10}, result;
    caldera_channel_init(&channel);
    assert(caldera_channel_receive(&channel, &result) == 0);
    assert(caldera_channel_send(0, &message) == -1);
    for (UINT32 i = 0; i < CALDERA_CHANNEL_CAPACITY; ++i) { message.value = i; assert(caldera_channel_send(&channel, &message) == 1); }
    assert(caldera_channel_send(&channel, &message) == 0);
    for (UINT32 i = 0; i < 4; ++i) { assert(caldera_channel_receive(&channel, &result) == 1); assert(result.value == i); }
    for (UINT32 i = 8; i < 12; ++i) { message.value = i; assert(caldera_channel_send(&channel, &message) == 1); }
    for (UINT32 i = 4; i < 12; ++i) { assert(caldera_channel_receive(&channel, &result) == 1); assert(result.value == i); }
    assert(caldera_channel_receive(&channel, &result) == 0);
    puts("Kernel channel tests passed");
}
