#include "clock.h"
#include "timer.h"
#include "mmu.h"
#include "../../clock_core.h"

#define PL031_BASE 0x09010000ULL
static caldera_clock clk; static int rtc_found;

void caldera_wall_boot(void) {
    caldera_clock_init(&clk, caldera_counter_frequency());
    rtc_found = 0;
    if (!caldera_mmu_map_device(PL031_BASE, 0x1000)) return;
    volatile UINT32 *r = (volatile UINT32 *)(UINTN)PL031_BASE;
    if ((r[0xFE0 / 4] & 0xFF) != 0x31) return;                       /* PrimeCell PeriphID0 of the PL031 */
    rtc_found = 1;
    UINT64 now = caldera_counter_read();
    caldera_clock_set(&clk, (INT64)r[0] * 1000000LL, now, CLOCK_RTC);   /* DR: seconds since 1970 */
}
int64_t caldera_wall_now_us(void) { return caldera_clock_now_us(&clk, caldera_counter_read()); }
int caldera_wall_source(void) { return clk.source; }
int caldera_wall_set_us(int64_t us, int source) { return caldera_clock_set(&clk, us, caldera_counter_read(), source); }
int caldera_wall_rtc_present(void) { return rtc_found; }
