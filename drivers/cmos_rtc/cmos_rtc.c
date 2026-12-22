/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * The PC's CMOS clock. Register numbers and the update-in-progress rule from the
 * Motorola MC146818A data sheet: the time registers may be read safely while status
 * register A's UIP bit is clear. The registers are read twice and used only when both
 * reads agree, so an update starting between the check and the reads is caught too.
 */

#include "drivers/cmos_rtc.h"
#include "arch/x86_64/io.h"
#include "lib/clock.h"

#define CMOS_INDEX    0x70
#define CMOS_DATA     0x71
#define CMOS_SECONDS  0x00
#define CMOS_MINUTES  0x02
#define CMOS_HOURS    0x04
#define CMOS_DAY      0x07
#define CMOS_MONTH    0x08
#define CMOS_YEAR     0x09
#define CMOS_STATUS_A 0x0a
#define CMOS_STATUS_B 0x0b
#define CMOS_UIP      0x80 /* status A: an update is in progress */

#define CMOS_WAIT  100000 /* reads of status A before giving up (an update takes ~2 ms) */
#define CMOS_TRIES 5

static u8 cmos(u8 reg)
{
	outb(CMOS_INDEX, reg); /* bit 7 clear: NMIs stay enabled */
	return inb(CMOS_DATA);
}

static bool read_once(struct clock_cmos *r)
{
	int i = 0;

	while ((cmos(CMOS_STATUS_A) & CMOS_UIP) && ++i < CMOS_WAIT)
		;
	if (i == CMOS_WAIT)
		return false;
	r->second = cmos(CMOS_SECONDS);
	r->minute = cmos(CMOS_MINUTES);
	r->hour = cmos(CMOS_HOURS);
	r->day = cmos(CMOS_DAY);
	r->month = cmos(CMOS_MONTH);
	r->year = cmos(CMOS_YEAR);
	r->century = 0;
	r->status_b = cmos(CMOS_STATUS_B);
	return true;
}

bool cmos_rtc_read(u64 *seconds)
{
	struct clock_cmos a, b;

	for (int t = 0; t < CMOS_TRIES; t++) {
		if (!read_once(&a) || !read_once(&b))
			return false;
		if (a.second == b.second && a.minute == b.minute && a.hour == b.hour &&
		    a.day == b.day && a.month == b.month && a.year == b.year &&
		    a.status_b == b.status_b)
			return clock_from_cmos(&a, seconds);
	}
	return false;
}
