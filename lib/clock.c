/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Wall-clock dates. A day number is turned into a date by counting in 400-year eras
 * (146097 days each, the Gregorian calendar's full cycle) with the year taken to start
 * on 1 March, so the leap day falls at the end of a year: the method of Howard Hinnant,
 * "chrono-Compatible Low-Level Date Algorithms" (2013). Integers only.
 */

#include "lib/clock.h"

#define SECONDS_DAY	 86400u
#define DAYS_ERA	 146097u /* 400 Gregorian years */
#define DAYS_1970_FROM_0 719468u /* from 0000-03-01 to 1970-01-01 */

static bool leap(u32 y)
{
	return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

u32 clock_days_in_month(u32 year, u32 month)
{
	static const u8 days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

	if (month < 1 || month > 12)
		return 0;
	return days[month - 1] + (month == 2 && leap(year) ? 1u : 0u);
}

/* Days since 1970-01-01 of a valid date. */
static u64 days_from_civil(u32 y, u32 m, u32 d)
{
	y -= m <= 2;				/* January and February belong to the year before */
	u64 era = y / 400, yoe = y - era * 400; /* year of era, 0..399 */
	u64 mp = (m + 9) % 12;			/* March = 0 */
	u64 doy = (153 * mp + 2) / 5 + d - 1;	/* day of the year */
	u64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; /* day of era */

	return era * DAYS_ERA + doe - DAYS_1970_FROM_0;
}

bool clock_from_seconds(u64 seconds, struct clock_time *t)
{
	u64 days = seconds / SECONDS_DAY, rest = seconds % SECONDS_DAY;
	u64 z = days + DAYS_1970_FROM_0;
	u64 era = z / DAYS_ERA, doe = z - era * DAYS_ERA;
	u64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	u64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	u64 mp = (5 * doy + 2) / 153;
	u64 d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
	u64 y = yoe + era * 400 + (m <= 2);

	if (y > CLOCK_YEAR_MAX)
		return false;
	t->year = (u32)y;
	t->month = (u8)m;
	t->day = (u8)d;
	t->hour = (u8)(rest / 3600);
	t->minute = (u8)(rest / 60 % 60);
	t->second = (u8)(rest % 60);
	return true;
}

bool clock_to_seconds(const struct clock_time *t, u64 *seconds)
{
	if (t->year < CLOCK_YEAR_MIN || t->year > CLOCK_YEAR_MAX || t->day < 1 ||
	    t->day > clock_days_in_month(t->year, t->month) || t->hour > 23 || t->minute > 59 ||
	    t->second > 59)
		return false;
	*seconds = days_from_civil(t->year, t->month, t->day) * SECONDS_DAY + (u64)t->hour * 3600 +
		   (u64)t->minute * 60 + t->second;
	return true;
}

bool clock_parse_zone(const char *s, s32 *minutes)
{
	if (s[0] == 'U' && s[1] == 'T' && s[2] == 'C' && s[3] == '\0') {
		*minutes = 0;
		return true;
	}
	if (s[0] != '+' && s[0] != '-')
		return false;
	s32 sign = s[0] == '-' ? -1 : 1, h = 0, m = 0;
	usize i = 1, digits = 0;

	while (s[i] >= '0' && s[i] <= '9' && digits < 2) {
		h = h * 10 + (s[i++] - '0');
		digits++;
	}
	if (digits == 0)
		return false;
	if (s[i] == ':') {
		if (!(s[i + 1] >= '0' && s[i + 1] <= '5' && s[i + 2] >= '0' && s[i + 2] <= '9'))
			return false;
		m = (s[i + 1] - '0') * 10 + (s[i + 2] - '0');
		i += 3;
	}
	s32 z = sign * (h * 60 + m);

	if (s[i] != '\0' || z < CLOCK_ZONE_MIN || z > CLOCK_ZONE_MAX)
		return false;
	*minutes = z;
	return true;
}

void clock_zone_text(s32 minutes, char out[CLOCK_ZONE_TEXT])
{
	if (minutes == 0) {
		out[0] = 'U';
		out[1] = 'T';
		out[2] = 'C';
		out[3] = '\0';
		return;
	}
	u32 a = (u32)(minutes < 0 ? -minutes : minutes);

	out[0] = minutes < 0 ? '-' : '+';
	out[1] = (char)('0' + a / 600 % 10);
	out[2] = (char)('0' + a / 60 % 10);
	out[3] = ':';
	out[4] = (char)('0' + a % 60 / 10);
	out[5] = (char)('0' + a % 10);
	out[6] = '\0';
}

u32 clock_local_minute(u64 utc_seconds, s32 zone)
{
	/* Moved by a whole number of days first, so a zone west of UTC near 1970 never
	 * goes below zero. */
	u64 m = utc_seconds / 60 % (24 * 60) + 24 * 60;

	return (u32)((m + (u64)(s64)zone) % (24 * 60));
}

/* A register's value as a number: binary as it is, BCD digit by digit; false for a
 * BCD byte with a digit above 9. */
static bool cmos_value(u8 v, bool binary, u32 *out)
{
	if (binary) {
		*out = v;
		return true;
	}
	if ((v & 0x0f) > 9 || (v >> 4) > 9)
		return false;
	*out = (u32)(v >> 4) * 10 + (v & 0x0f);
	return true;
}

bool clock_from_cmos(const struct clock_cmos *r, u64 *seconds)
{
	bool binary = r->status_b & CLOCK_CMOS_BINARY;
	bool h24 = r->status_b & CLOCK_CMOS_24H;
	bool pm = !h24 && (r->hour & CLOCK_CMOS_PM);
	u32 s, mi, h, d, mo, y, c = 20;
	struct clock_time t;

	if (!cmos_value(r->second, binary, &s) || !cmos_value(r->minute, binary, &mi) ||
	    !cmos_value(h24 ? r->hour : (u8)(r->hour & ~CLOCK_CMOS_PM), binary, &h) ||
	    !cmos_value(r->day, binary, &d) || !cmos_value(r->month, binary, &mo) ||
	    !cmos_value(r->year, binary, &y) || y > 99 ||
	    (r->century && !cmos_value(r->century, binary, &c)))
		return false;
	if (!h24) {
		if (h < 1 || h > 12)
			return false;
		h = h % 12 + (pm ? 12 : 0); /* 12 AM is 0, 12 PM is 12 */
	}
	t.year = c * 100 + y;
	t.month = (u8)(mo > 255 ? 0 : mo);
	t.day = (u8)(d > 255 ? 0 : d);
	t.hour = (u8)(h > 255 ? 255 : h);
	t.minute = (u8)(mi > 255 ? 255 : mi);
	t.second = (u8)(s > 255 ? 255 : s);
	return clock_to_seconds(&t, seconds);
}
