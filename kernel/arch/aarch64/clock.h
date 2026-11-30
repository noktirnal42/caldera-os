#ifndef CALDERA_ARM64_CLOCK_H
#define CALDERA_ARM64_CLOCK_H
#include "../../../bootloader/uefi.h"
#include <stdint.h>
/* The kernel's wall clock (kernel/clock_core.h) with the QEMU virt PL031 real-time clock as its boot-time source. A real port reads whatever RTC the
 * board has (or none, and relies on SNTP). */
void caldera_wall_boot(void);                  /* find the RTC, map it, and set the clock from it if it holds a plausible time */
int64_t caldera_wall_now_us(void);             /* microseconds since 1970, or 0 if the clock was never set */
int caldera_wall_source(void);                 /* CLOCK_NONE / CLOCK_RTC / CLOCK_NTP / CLOCK_MANUAL */
int caldera_wall_set_us(int64_t unix_us, int source);   /* 1 if accepted (plausible) */
int caldera_wall_rtc_present(void);
#endif
