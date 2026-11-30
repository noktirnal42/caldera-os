#ifndef CALDERA_ARM64_NETSVC_H
#define CALDERA_ARM64_NETSVC_H
#include "pmm.h"
#include "process.h"
#include "../../vfs.h"
/* The kernel's network service: owns the virtio-net device and the IPv4 stack while programs run, and implements the socket
 * system calls. A pump task polls the device and the stack's timers every millisecond (with interrupts masked, because the stack is
 * single-threaded) and wakes sleeping socket calls. Sockets are descriptors: TCP sockets use read/write/close, UDP sockets use
 * sendto/recvfrom. Every blocking call gives up after the socket's timeout (default 30 s). */
int caldera_netsvc_start(caldera_pmm *pmm);                 /* find the device, bring it up and get an address by DHCP; 1 on success */
void caldera_netsvc_stop(void);                             /* close every socket and release the device */
void caldera_netsvc_pump_task(void *ignored);               /* run as a scheduler task; returns when no processes remain */
const caldera_net_ops *caldera_netsvc_ops(void);
void caldera_netsvc_attach(caldera_vfs *v);                 /* hook sockets into the VFS (read, write, close) */
int caldera_netsvc_sock_ready(void *ctx, int id, UINT32 events);   /* VFS poll hook */
int caldera_netsvc_active(void);
UINT32 caldera_netsvc_ip(void);
UINT64 caldera_netsvc_sockets_open(void);
#endif
