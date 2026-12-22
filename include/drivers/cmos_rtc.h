/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * The PC's CMOS real-time clock (an MC146818A or a chip compatible with it), read
 * through I/O ports 0x70 and 0x71.
 */

#ifndef WYRM_DRIVERS_CMOS_RTC_H
#define WYRM_DRIVERS_CMOS_RTC_H

#include "types.h"

#ifndef __ASSEMBLY__

/* Seconds since 1970-01-01 UTC (QEMU and most PC firmware keep the clock in UTC; the
 * year is taken as 20xx). False if no stable, valid time could be read. */
bool cmos_rtc_read(u64 *seconds);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_DRIVERS_CMOS_RTC_H */
