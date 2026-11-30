#include "caldera.h"
/* Client: handle 0 sends requests (send right only), handle 1 receives replies (receive right only). */
int main(uint64_t arg) {
    (void)arg;
    int fails = 0;
    message_t m = { 1, 0, 0 };
    /* Capability checks first: each of these must be refused, and none may kill or confuse the process. */
    if (sys_send(7, &m) != CALDERA_E_BADHANDLE) ++fails;                    /* no such handle */
    if (sys_recv(0, &m, 0) != CALDERA_E_PERM) ++fails;                      /* the request handle cannot receive */
    if (sys_send(1, &m) != CALDERA_E_PERM) ++fails;                         /* the reply handle cannot send */
    if (sys_send(0, (const message_t *)0x48000000ULL) != CALDERA_E_FAULT) ++fails;   /* kernel memory as a message */
    if (sys_recv(1, (message_t *)0x400000ULL, 0) != CALDERA_E_FAULT) ++fails;        /* read-only memory as a buffer */
    for (uint32_t i = 0; i < 5; ++i) {
        message_t req = { 1, i, 0x1000u + i }, rep;
        if (sys_send(0, &req) != 0) { ++fails; continue; }
        if (sys_recv(1, &rep, CALDERA_RECV_WAIT) != 0) { ++fails; continue; }
        if (rep.type != 2 || rep.value != i + 1000 || rep.request != 0x1000u + i) ++fails;
    }
    message_t quit = { 0xDEAD, 0, 0 };
    if (sys_send(0, &quit) != 0) ++fails;
    print(fails ? "ping: FAILED\n" : "ping: 5 round trips and all capability checks ok\n");
    return fails;
}
