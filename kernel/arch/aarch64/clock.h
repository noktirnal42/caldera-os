#ifndef CALDERA_ARM64_CLOCK_H
#define CALDERA_ARM64_CLOCK_H
#include "../../../bootloader/uefi.h"
#include <stdint.h>
struct caldera_time_info_s;
/* The kernel's wall clock (kernel/clock_core.h) with the QEMU virt PL031 real-time clock as its boot-time source. A real port reads whatever RTC the
 * board has (or none, and relies on SNTP). */
void caldera_wall_boot(void);                  /* find the RTC, map it, and set the clock from it if it holds a plausible time */
int64_t caldera_wall_now_us(void);             /* microseconds since 1970, or 0 if the clock was never set */
int caldera_wall_source(void);                 /* CLOCK_NONE / CLOCK_RTC / CLOCK_NTP / CLOCK_MANUAL */
int caldera_wall_set_us(int64_t unix_us, int source);   /* 1 if accepted (plausible) */
int caldera_wall_rtc_present(void);
/* Corrections, leap seconds and time zones (kernel/clock_core.h, leap.h, tz.h). */
int caldera_wall_adjust_us(int64_t delta_us, int source);                 /* 1 slewing, 0 stepped, negative refused */
void caldera_wall_fill_info(struct caldera_time_info_s *ti);              /* the whole picture: see abi.h caldera_time_info */
int caldera_wall_note_leap(int li);                                        /* 1 if the leap-second schedule changed */
int caldera_zone_load(const uint8_t *tzif, uint64_t len);                  /* 0 on success; the zone stays UTC if the file is refused */
void caldera_zone_at(int64_t unix_s, int32_t *utoff, int32_t *isdst, char abbr[8]);
int caldera_wall_in_leap_second(void);
#endif
