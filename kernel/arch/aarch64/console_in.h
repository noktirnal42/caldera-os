#ifndef CALDERA_ARM64_CONSOLE_IN_H
#define CALDERA_ARM64_CONSOLE_IN_H
#include "../../../bootloader/uefi.h"
/* Console input: the PL011 UART receive interrupt (GIC id 33 on QEMU virt) feeds the tty line discipline (kernel/tty.h), which echoes
 * back through the UART. Readers sleep on caldera_console_in_key() and are woken when a line is complete. */
int caldera_console_in_init(void);                         /* enable UART receive + its interrupt; 0 on failure */
void caldera_console_in_shutdown(void);
int caldera_console_in_read(void *ctx, void *buf, UINT32 length);   /* VFS hook: bytes, 0 = EOF, -1 = would block */
int caldera_console_in_ready(void *ctx);                           /* VFS poll hook: 1 if a read would not block */
const void *caldera_console_in_key(void);
void caldera_console_in_inject(UINT8 byte);                // test hook: as if the byte had arrived from the UART
UINT64 caldera_console_in_uart_bytes(void);                // bytes received through the UART interrupt path
int caldera_console_in_loopback_test(void);                // UART loopback self-test of the real receive path (run it from a scheduler task): 1 on success
#endif
