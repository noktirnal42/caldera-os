#include "caldera.h"
/* IPC test server: handle 0 receives requests, handle 1 sends replies. Replies value + 1000 until told to quit. */
int main(uint64_t arg) {
    (void)arg;
    for (;;) {
        message_t m;
        if (sys_recv(0, &m, CALDERA_RECV_WAIT) != 0) return 1;
        if (m.type == 0xDEAD) break;
        message_t reply = { 2, m.value + 1000, m.request };
        while (sys_send(1, &reply) == CALDERA_E_AGAIN) sys_yield();
    }
    print("echo: shutting down\n");
    return 0;
}
