#include "console_in.h"
#include "irq.h"
#include "task.h"
#include "../../tty.h"
#include "../../lock.h"

#include "platform_kernel.h"
#define UART ((volatile UINT32 *)(UINTN)caldera_plat()->uart)
enum { DR = 0, FR = 6, CR = 12, IMSC = 14, ICR = 17 };
#define FR_RXFE (1U << 4)
#define CR_UARTEN (1U << 0)
#define CR_LBE (1U << 7)
#define CR_TXE (1U << 8)
#define CR_RXE (1U << 9)
#define INT_RX (1U << 4)
#define INT_RT (1U << 6)
#define UART_IRQ (caldera_plat()->uart_intid)

extern void caldera_console_write(const char *text, UINT64 length);
static caldera_tty tty;
static int inited, irq_on;
static UINT64 uart_bytes;
static char key_object;

static void echo(void *ctx, const char *text, UINT32 n) { (void)ctx; caldera_console_write(text, n); }

/* pre: runs with the line still asserted; drain the FIFO into the line discipline and clear the interrupt causes. */
static void rx_pre(void *ctx) {
    (void)ctx;
    while (!(UART[FR] & FR_RXFE)) { UINT32 d = UART[DR]; if (!(d & 0xF00)) { caldera_tty_input(&tty, (UINT8)d); ++uart_bytes; } }   /* framing/parity/break/overrun errors are dropped */
    UART[ICR] = INT_RX | INT_RT;
}
static void rx_post(void *ctx) { (void)ctx; if (caldera_tty_ready(&tty)) caldera_task_wake(&key_object); }

int caldera_console_in_init(void) {
    caldera_irq_flags f = caldera_irq_save();
    if (!inited) { caldera_tty_init(&tty, echo, 0); inited = 1; }
    if (!irq_on) {
        caldera_irq_init();
        if (!caldera_irq_register(UART_IRQ, rx_pre, rx_post, 0) || !caldera_irq_enable(UART_IRQ, 0)) { caldera_irq_restore(f); return 0; }
        irq_on = 1;
    }
    UART[CR] |= CR_UARTEN | CR_TXE | CR_RXE;
    while (!(UART[FR] & FR_RXFE)) (void)UART[DR];       /* anything typed before now is not ours to interpret */
    UART[ICR] = INT_RX | INT_RT;
    UART[IMSC] |= INT_RX | INT_RT;
    caldera_irq_restore(f);
    return 1;
}

void caldera_console_in_shutdown(void) {
    caldera_irq_flags f = caldera_irq_save();
    UART[IMSC] &= ~(UINT32)(INT_RX | INT_RT);
    if (irq_on) { caldera_irq_disable(UART_IRQ); caldera_irq_unregister(UART_IRQ); irq_on = 0; }
    caldera_irq_restore(f);
}

int caldera_console_in_read(void *ctx, void *buf, UINT32 length) {
    (void)ctx;
    caldera_irq_flags f = caldera_irq_save();
    int r = inited ? caldera_tty_read(&tty, buf, length) : 0;
    caldera_irq_restore(f);
    return r;
}
int caldera_console_in_ready(void *ctx) {
    (void)ctx;
    caldera_irq_flags f = caldera_irq_save();
    int r = !inited || caldera_tty_ready(&tty);
    caldera_irq_restore(f);
    return r;
}
const void *caldera_console_in_key(void) { return &key_object; }

void caldera_console_in_inject(UINT8 byte) {
    caldera_irq_flags f = caldera_irq_save();
    if (inited) { caldera_tty_input(&tty, byte); if (caldera_tty_ready(&tty)) caldera_task_wake(&key_object); }
    caldera_irq_restore(f);
}
UINT64 caldera_console_in_uart_bytes(void) { return uart_bytes; }

/* The PL011's loopback bit routes transmitted bytes back to the receiver, so the real interrupt path can be exercised without a host
 * to type. */
int caldera_console_in_loopback_test(void) {         /* must run in a task under the scheduler: that is the only place interrupts are unmasked */
    if (!caldera_console_in_init()) return 0;
    UINT64 irqs0 = caldera_irq_count(UART_IRQ), bytes0 = uart_bytes;
    caldera_irq_flags f = caldera_irq_save();
    caldera_tty_echo_fn saved = tty.echo;
    tty.echo = 0;                                  /* echo goes out through the same loopback: it would feed itself */
    UART[CR] |= CR_LBE;
    static const char msg[] = "ok\r";
    for (UINT32 i = 0; i < 3; ++i) { while (UART[FR] & (1U << 5)) { } UART[DR] = (UINT8)msg[i]; }
    caldera_irq_restore(f);                       /* the receive interrupt can fire as soon as IRQs are unmasked */
    for (UINT32 i = 0; i < 50 && uart_bytes - bytes0 < 3; ++i) caldera_task_sleep(1);
    f = caldera_irq_save();
    UART[CR] &= ~(UINT32)CR_LBE;
    char line[8];
    int n = caldera_tty_read(&tty, line, sizeof line);
    tty.echo = saved;
    caldera_irq_restore(f);
    return uart_bytes - bytes0 == 3 && caldera_irq_count(UART_IRQ) > irqs0 && n == 3 && line[0] == 'o' && line[1] == 'k' && line[2] == '\n';
}
