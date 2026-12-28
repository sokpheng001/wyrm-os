/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Wall-clock time (lib/clock.c): seconds since 1970-01-01 00:00:00 UTC to and from a
 * date and time of day in the proleptic Gregorian calendar, and the PC's CMOS clock
 * registers decoded into seconds. No hardware access, so the host tests can check it.
 */

#ifndef WYRM_LIB_CLOCK_H
#define WYRM_LIB_CLOCK_H

#include "types.h"

#ifndef __ASSEMBLY__

#define CLOCK_YEAR_MIN 1970u
#define CLOCK_YEAR_MAX 9999u

struct clock_time {
	u32 year;	 /* CLOCK_YEAR_MIN..CLOCK_YEAR_MAX */
	u8 month, day;	 /* 1..12, 1..31 */
	u8 hour, minute; /* 0..23, 0..59 */
	u8 second;	 /* 0..59 */
};

/* The date and time seconds after 1970-01-01 00:00:00 UTC (no leap seconds); false,
 * leaving *t unset, past CLOCK_YEAR_MAX. */
bool clock_from_seconds(u64 seconds, struct clock_time *t);

/* The other way; false if *t is not a real date and time in the range above. */
bool clock_to_seconds(const struct clock_time *t, u64 *seconds);

/* Days in month (1..12) of year; 0 for a bad month. */
u32 clock_days_in_month(u32 year, u32 month);

/*
 * Time zones as minutes east of UTC, CLOCK_ZONE_MIN..CLOCK_ZONE_MAX (every zone in use
 * lies between UTC-12:00 and UTC+14:00). Parsed from "UTC" or a sign and hours with
 * optional minutes ("+9", "+09", "+09:00", "-05:30"); written as "UTC" for 0, else as
 * "+09:00" (CLOCK_ZONE_TEXT bytes with the final NUL).
 */
#define CLOCK_ZONE_MIN	(-12 * 60)
#define CLOCK_ZONE_MAX	(14 * 60)
#define CLOCK_ZONE_TEXT 7u

bool clock_parse_zone(const char *s, s32 *minutes);
void clock_zone_text(s32 minutes, char out[CLOCK_ZONE_TEXT]);

/* The minute of the local day (0..1439) at utc_seconds in zone (minutes east of UTC). */
u32 clock_local_minute(u64 utc_seconds, s32 zone);

/*
 * The short local date and time the top bar shows, "Wed 23 Dec 07:00" (the day without
 * a leading zero), at utc_seconds in zone, in CLOCK_SHORT_TEXT bytes with the final NUL.
 * False, leaving out empty, if the local time is before 1970 or past CLOCK_YEAR_MAX.
 */
#define CLOCK_SHORT_TEXT 17u

bool clock_short_text(u64 utc_seconds, s32 zone, char out[CLOCK_SHORT_TEXT]);

/*
 * The PC's CMOS clock (Motorola MC146818A data sheet, as in every PC): its time
 * registers, read while no update was in progress. status_b says how they are written:
 * bit 2 set for binary (else BCD), bit 1 set for 24-hour (else 12-hour, the hour's bit 7
 * meaning PM). century is the ACPI FADT's century register's value, or 0 if there is
 * none (then the year is taken as 20xx).
 */
#define CLOCK_CMOS_BINARY 0x04u
#define CLOCK_CMOS_24H	  0x02u
#define CLOCK_CMOS_PM	  0x80u

struct clock_cmos {
	u8 second, minute, hour, day, month, year, century, status_b;
};

/* Seconds since 1970 for the registers; false if any is not a valid value. */
bool clock_from_cmos(const struct clock_cmos *r, u64 *seconds);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_CLOCK_H */
