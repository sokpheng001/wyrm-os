/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for wall-clock dates (lib/clock.c), run by tests/clock_test.sh: every day
 * from 1970 to 9999 against a plain day-by-day count, known dates, times of day, bad
 * dates refused, and the PC's CMOS clock registers in BCD and binary, 12 and 24 hours.
 */

#include "lib/clock.h"

int puts(const char *s);
int printf(const char *fmt, ...);

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		puts(what);
		failures++;
	}
}

static bool same(const struct clock_time *a, u32 y, u32 mo, u32 d, u32 h, u32 mi, u32 s)
{
	return a->year == y && a->month == mo && a->day == d && a->hour == h && a->minute == mi &&
	       a->second == s;
}

/* Every day, counted one by one with the calendar's rules written out plainly. */
static void test_every_day(void)
{
	static const u32 len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	u32 y = 1970, m = 1, d = 1;
	u64 day = 0;
	int bad = 0;

	for (;;) {
		struct clock_time t;
		u64 s = day * 86400 + 12 * 3600 + 34 * 60 + 56, back = 0;
		bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
		u32 days = len[m - 1] + (m == 2 && leap);

		if (!clock_from_seconds(s, &t) || !same(&t, y, m, d, 12, 34, 56) ||
		    !clock_to_seconds(&t, &back) || back != s ||
		    clock_days_in_month(y, m) != days) {
			if (bad++ < 5)
				printf("day %llu (%u-%u-%u) wrong\n", (unsigned long long)day, y, m,
				       d);
		}
		if (y == 9999 && m == 12 && d == 31)
			break;
		day++;
		if (++d > days) {
			d = 1;
			if (++m > 12) {
				m = 1;
				y++;
			}
		}
	}
	check(bad == 0, "clock: a day converts wrong");
	struct clock_time t;

	check(!clock_from_seconds((day + 1) * 86400, &t), "clock: a date past 9999 given");
}

static void test_known(void)
{
	static const struct {
		u64 s;
		u32 y, mo, d, h, mi, sec;
	} known[] = {
	    {0, 1970, 1, 1, 0, 0, 0},
	    {86399, 1970, 1, 1, 23, 59, 59},
	    {951782400, 2000, 2, 29, 0, 0, 0}, /* a leap day in a year divisible by 400 */
	    {1767225599, 2025, 12, 31, 23, 59, 59},
	    {1798502400, 2026, 12, 29, 0, 0, 0},
	    {2147483647, 2038, 1, 19, 3, 14, 7}, /* the last second of a signed 32-bit count */
	    {4107542400, 2100, 3, 1, 0, 0, 0},	 /* 2100 is not a leap year */
	};
	struct clock_time t;
	u64 s;

	for (unsigned i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
		check(clock_from_seconds(known[i].s, &t) &&
			  same(&t, known[i].y, known[i].mo, known[i].d, known[i].h, known[i].mi,
			       known[i].sec),
		      "clock: a known date wrong");
		check(clock_to_seconds(&t, &s) && s == known[i].s, "clock: a known date not back");
	}
	/* Every second of one day. */
	for (u32 i = 0; i < 86400; i++) {
		check(clock_from_seconds(1798502400 + i, &t) &&
			  same(&t, 2026, 12, 29, i / 3600, i / 60 % 60, i % 60),
		      "clock: a time of day wrong");
		if (failures)
			break;
	}

	/* Not real dates and times. */
	static const struct clock_time bad[] = {
	    {1969, 12, 31, 0, 0, 0}, {10000, 1, 1, 0, 0, 0}, {2026, 0, 1, 0, 0, 0},
	    {2026, 13, 1, 0, 0, 0},  {2026, 1, 0, 0, 0, 0},  {2026, 4, 31, 0, 0, 0},
	    {2100, 2, 29, 0, 0, 0},  {2026, 2, 29, 0, 0, 0}, {2026, 1, 1, 24, 0, 0},
	    {2026, 1, 1, 0, 60, 0},  {2026, 1, 1, 0, 0, 60},
	};

	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		check(!clock_to_seconds(&bad[i], &s), "clock: a bad date accepted");
	check(clock_to_seconds(&(struct clock_time){2024, 2, 29, 0, 0, 0}, &s),
	      "clock: a real leap day refused");
	check(clock_days_in_month(2026, 0) == 0 && clock_days_in_month(2026, 13) == 0,
	      "clock: a bad month has days");
}

static void test_cmos(void)
{
	u64 s, want;

	clock_to_seconds(&(struct clock_time){2026, 12, 22, 21, 45, 9}, &want);
	/* BCD, 24 hours, with and without the century register. */
	check(clock_from_cmos(
		  &(struct clock_cmos){0x09, 0x45, 0x21, 0x22, 0x12, 0x26, 0x20, CLOCK_CMOS_24H},
		  &s) &&
		  s == want,
	      "cmos: BCD 24-hour wrong");
	check(
	    clock_from_cmos(
		&(struct clock_cmos){0x09, 0x45, 0x21, 0x22, 0x12, 0x26, 0, CLOCK_CMOS_24H}, &s) &&
		s == want,
	    "cmos: no century not 20xx");
	/* Binary, 24 hours. */
	check(clock_from_cmos(&(struct clock_cmos){9, 45, 21, 22, 12, 26, 20,
						   CLOCK_CMOS_24H | CLOCK_CMOS_BINARY},
			      &s) &&
		  s == want,
	      "cmos: binary wrong");
	/* 12 hours: 9 PM, and midnight and noon. */
	check(clock_from_cmos(&(struct clock_cmos){0x09, 0x45, 0x89, 0x22, 0x12, 0x26, 0x20, 0},
			      &s) &&
		  s == want,
	      "cmos: 12-hour PM wrong");
	clock_to_seconds(&(struct clock_time){2026, 12, 22, 0, 0, 0}, &want);
	check(clock_from_cmos(&(struct clock_cmos){0, 0, 0x12, 0x22, 0x12, 0x26, 0x20, 0}, &s) &&
		  s == want,
	      "cmos: 12 AM not midnight");
	check(clock_from_cmos(&(struct clock_cmos){0, 0, 0x92, 0x22, 0x12, 0x26, 0x20, 0}, &s) &&
		  s == want + 12 * 3600,
	      "cmos: 12 PM not noon");
	/* A century from the register: 1999. */
	clock_to_seconds(&(struct clock_time){1999, 12, 31, 23, 59, 59}, &want);
	check(clock_from_cmos(
		  &(struct clock_cmos){0x59, 0x59, 0x23, 0x31, 0x12, 0x99, 0x19, CLOCK_CMOS_24H},
		  &s) &&
		  s == want,
	      "cmos: century register not used");

	/* Bad registers are refused: BCD digits above 9, out-of-range values, hour 0 or 13
	 * in 12-hour mode, a date that does not exist, a year before 1970. */
	static const struct clock_cmos bad[] = {
	    {0x0a, 0x45, 0x21, 0x22, 0x12, 0x26, 0x20, CLOCK_CMOS_24H},
	    {0x60, 0x45, 0x21, 0x22, 0x12, 0x26, 0x20, CLOCK_CMOS_24H},
	    {0x09, 0x45, 0x24, 0x22, 0x12, 0x26, 0x20, CLOCK_CMOS_24H},
	    {0x09, 0x45, 0x00, 0x22, 0x12, 0x26, 0x20, 0},
	    {0x09, 0x45, 0x13, 0x22, 0x12, 0x26, 0x20, 0},
	    {0x09, 0x45, 0x21, 0x31, 0x11, 0x26, 0x20, CLOCK_CMOS_24H},
	    {0x09, 0x45, 0x21, 0x29, 0x02, 0x26, 0x20, CLOCK_CMOS_24H},
	    {0x09, 0x45, 0x21, 0x22, 0x13, 0x26, 0x20, CLOCK_CMOS_24H},
	    {0x09, 0x45, 0x21, 0x22, 0x12, 0x69, 0x19, CLOCK_CMOS_24H},
	    {0x09, 0x45, 0x21, 0x22, 0x12, 0xa6, 0x20, CLOCK_CMOS_24H},
	    {0x09, 0x45, 0x21, 0x22, 0x12, 0x26, 0x2f, CLOCK_CMOS_24H},
	    {9, 45, 21, 22, 12, 100, 20, CLOCK_CMOS_24H | CLOCK_CMOS_BINARY},
	};

	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		check(!clock_from_cmos(&bad[i], &s), "cmos: bad registers accepted");
}

static bool text_is(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

static void test_zones(void)
{
	static const struct {
		const char *in;
		s32 minutes;
		const char *out;
	} good[] = {
	    {"UTC", 0, "UTC"},	       {"+0", 0, "UTC"},	  {"+9", 540, "+09:00"},
	    {"+09", 540, "+09:00"},    {"+09:00", 540, "+09:00"}, {"-05:30", -330, "-05:30"},
	    {"+05:45", 345, "+05:45"}, {"-12", -720, "-12:00"},	  {"+14:00", 840, "+14:00"},
	    {"-00:30", -30, "-00:30"},
	};
	static const char *const bad[] = {"",	    "utc",    "9",	 "+",	   "+123",
					  "+09:6",  "+09:60", "+09:00x", "-12:01", "+14:01",
					  "+09:0a", "UTC+1",  "+-1",	 "+15"};
	char text[CLOCK_ZONE_TEXT];
	s32 z;

	for (unsigned i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
		z = 12345;
		check(clock_parse_zone(good[i].in, &z) && z == good[i].minutes,
		      "zone: a good zone not read");
		clock_zone_text(z, text);
		check(text_is(text, good[i].out), "zone: written wrong");
	}
	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		z = 12345;
		check(!clock_parse_zone(bad[i], &z) && z == 12345, "zone: a bad zone accepted");
	}
	/* Every zone written and read back gives itself. */
	for (s32 m = CLOCK_ZONE_MIN; m <= CLOCK_ZONE_MAX; m++) {
		clock_zone_text(m, text);
		check(clock_parse_zone(text, &z) && z == m, "zone: not read back");
		if (failures)
			break;
	}

	/* Local minutes: 2026-12-22 21:45:30 UTC in a few zones, and near 1970. */
	u64 t;

	clock_to_seconds(&(struct clock_time){2026, 12, 22, 21, 45, 30}, &t);
	check(clock_local_minute(t, 0) == 21 * 60 + 45 &&
		  clock_local_minute(t, 540) == 6 * 60 + 45 &&
		  clock_local_minute(t, -330) == 16 * 60 + 15 &&
		  clock_local_minute(t, 840) == 11 * 60 + 45 &&
		  clock_local_minute(t, -720) == 9 * 60 + 45 &&
		  clock_local_minute(0, -720) == 12 * 60 && clock_local_minute(59, 0) == 0 &&
		  clock_local_minute(60, 0) == 1,
	      "zone: local minute wrong");

	/* The top bar's text: the same moment in a few zones, across a day, a month and a
	 * year, with one-digit days; the weekday from 1970 on; nothing before 1970. */
	char bar[CLOCK_SHORT_TEXT];

	check(clock_short_text(t, 0, bar) && text_is(bar, "Tue 22 Dec 21:45"), "bar: UTC wrong");
	check(clock_short_text(t, 540, bar) && text_is(bar, "Wed 23 Dec 06:45"),
	      "bar: +09:00 wrong");
	check(clock_short_text(t, -720, bar) && text_is(bar, "Tue 22 Dec 09:45"),
	      "bar: -12:00 wrong");
	clock_to_seconds(&(struct clock_time){2026, 12, 31, 20, 5, 0}, &t);
	check(clock_short_text(t, 240, bar) && text_is(bar, "Fri 1 Jan 00:05"),
	      "bar: new year wrong");
	check(clock_short_text(0, 0, bar) && text_is(bar, "Thu 1 Jan 00:00"), "bar: 1970 wrong");
	check(!clock_short_text(0, -60, bar) && bar[0] == '\0', "bar: before 1970 given a text");
	clock_to_seconds(&(struct clock_time){2000, 2, 29, 12, 0, 0}, &t);
	check(clock_short_text(t, 0, bar) && text_is(bar, "Tue 29 Feb 12:00"),
	      "bar: leap day wrong");
	/* Every day of 2027 to 2030: the weekday steps by one, the text fits. */
	clock_to_seconds(&(struct clock_time){2027, 1, 4, 23, 59, 0}, &t); /* a Monday */
	for (u32 k = 0; k < 4 * 365 && !failures; k++) {
		char want[4] = {0};

		check(clock_short_text(t + (u64)k * 86400u, 0, bar), "bar: a day not written");
		for (u32 i = 0; i < 3; i++)
			want[i] = "MonTueWedThuFriSatSun"[k % 7 * 3 + i];
		check(bar[0] == want[0] && bar[1] == want[1] && bar[2] == want[2],
		      "bar: weekday wrong");
	}
	check(!clock_short_text(~(u64)0, 0, bar) && bar[0] == '\0', "bar: far future given a text");
}

int main(void)
{
	test_zones();
	test_every_day();
	test_known();
	test_cmos();
	if (failures) {
		printf("clock_test: %d failures\n", failures);
		return 1;
	}
	puts("clock_test: all passed");
	return 0;
}
