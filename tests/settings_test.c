/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the settings file (lib/settings.c): the defaults and other settings
 * written and read back the same; every way a file can be wrong refused (the header,
 * missing, repeated and unknown settings, each value out of what is offered, the dock's
 * apps, line ends, bytes that are not text, sizes), leaving what was there; writing
 * refused when it does not fit or the settings are not valid; and many files with
 * random bytes changed either refused or read as valid settings.
 */

#include "lib/settings.h"
#include "lib/clock.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("settings_test: %s\n", what);
		failures++;
	}
}

static bool same(const struct settings *a, const struct settings *b)
{
	if (a->look.mode != b->look.mode || a->look.accent != b->look.accent ||
	    a->look.corners != b->look.corners || a->look.font != b->look.font ||
	    a->look.glass != b->look.glass || a->look.motion != b->look.motion ||
	    a->zone != b->zone || a->dock_pos != b->dock_pos || a->dock_icon != b->dock_icon ||
	    a->dock_hide != b->dock_hide || a->dock_count != b->dock_count ||
	    strcmp(a->wallpaper, b->wallpaper) != 0)
		return false;
	for (u32 k = 0; k < a->dock_count; k++)
		if (a->dock_apps[k] != b->dock_apps[k])
			return false;
	return true;
}

static const char good[] = "wyrm-settings 1\n"
			   "mode dark\n"
			   "accent green\n"
			   "corners square\n"
			   "font serif\n"
			   "glass 0\n"
			   "motion off\n"
			   "wallpaper SUN-1.PNG\n"
			   "zone -330\n"
			   "dock-position left\n"
			   "dock-size 64\n"
			   "dock-hide on\n"
			   "dock-apps terminal notes\n";

/* good with the first occurrence of from changed to to: refused, *s left alone. */
static void refused(const char *from, const char *to, const char *what)
{
	char text[2 * SETTINGS_MAX];
	const char *at = strstr(good, from);
	struct settings s, before;

	if (!at) {
		check(false, what);
		return;
	}
	snprintf(text, sizeof(text), "%.*s%s%s", (int)(at - good), good, to, at + strlen(from));
	settings_defaults(&s);
	before = s;
	check(!settings_parse(text, strlen(text), &s) && same(&s, &before), what);
}

int main(void)
{
	struct settings d, s, back;
	char buf[SETTINGS_MAX];
	usize n;

	/* The defaults, written and read back. */
	settings_defaults(&d);
	check(settings_valid(&d), "the defaults are not valid");
	check(d.look.motion == 1, "motion is not on by default");
	check(strcmp(d.wallpaper, "hills") == 0, "the hills are not the default wallpaper");
	check(settings_wallpaper_ok("aurora", 6) && settings_wallpaper_ok("A", 1) &&
		  settings_wallpaper_ok("ABCDEFGH.PNG", 12) &&
		  settings_wallpaper_ok("x_y-z.p", 7) && !settings_wallpaper_ok("A.", 2) &&
		  !settings_wallpaper_ok(NULL, 1) && !settings_wallpaper_ok("A B", 3),
	      "wallpaper names");
	s = d;
	s.wallpaper[0] = '/';
	check(!settings_valid(&s), "a bad wallpaper name valid");
	s = d;
	for (u32 i = 0; i <= SETTINGS_WALLPAPER_MAX; i++)
		s.wallpaper[i] = 'A'; /* no NUL at all */
	check(!settings_valid(&s), "a wallpaper name without its end valid");
	s = d;
	s.look.motion = 2;
	check(!settings_valid(&s) && settings_format(&s, buf, sizeof(buf)) == 0, "motion 2 taken");
	n = settings_format(&d, buf, sizeof(buf));
	check(n > 0 && n == strlen(buf) && settings_parse(buf, n, &back) && same(&d, &back),
	      "the defaults do not come back");

	/* Other settings: read, written the same as the file, read back. */
	check(settings_parse(good, strlen(good), &s), "a good file refused");
	check(s.look.mode == THEME_DARK && s.look.accent == THEME_GREEN &&
		  s.look.corners == THEME_SQUARE && s.look.font == THEME_SERIF &&
		  s.look.glass == 0 && !s.look.motion && strcmp(s.wallpaper, "SUN-1.PNG") == 0 &&
		  s.zone == -330 && s.dock_pos == 1 && s.dock_icon == 64 && s.dock_hide &&
		  s.dock_count == 2 && s.dock_apps[0] == 1 && s.dock_apps[1] == 3,
	      "a good file read wrong");
	n = settings_format(&s, buf, sizeof(buf));
	check(n == strlen(good) && memcmp(buf, good, n) == 0, "not written as the file was");

	/* Refused. */
	refused("wyrm-settings 1", "wyrm-settings 2", "another version taken");
	refused("wyrm-settings 1\n", "", "no header taken");
	refused("mode dark\n", "", "a missing setting taken");
	refused("mode dark\n", "mode dark\nmode light\n", "a repeated setting taken");
	refused("mode dark\n", "mode dark\ncolour red\n", "an unknown setting taken");
	refused("mode dark", "mode purple", "a mode not offered taken");
	refused("accent green", "accent grey", "an accent not offered taken");
	refused("corners square", "corners sharp", "corners not offered taken");
	refused("font serif", "font comic", "a font not offered taken");
	refused("glass 0", "glass 101", "glass over 100 taken");
	refused("glass 0", "glass -1", "glass below 0 taken");
	refused("glass 0", "glass 0x10", "glass not a number taken");
	refused("motion off", "motion maybe", "motion not on or off taken");
	refused("wallpaper SUN-1.PNG\n", "", "no wallpaper setting taken");
	refused("SUN-1.PNG", "../A.PNG", "a wallpaper path taken");
	refused("SUN-1.PNG", "A/B.PNG", "a wallpaper in a folder taken");
	refused("SUN-1.PNG", "NINECHARS.PNG", "a wallpaper name past 8 letters taken");
	refused("SUN-1.PNG", "SUN.PNGS", "a wallpaper extension past 3 letters taken");
	refused("SUN-1.PNG", "SUN.", "a wallpaper with an empty extension taken");
	refused("SUN-1.PNG", ".PNG", "a wallpaper with no name taken");
	refused("SUN-1.PNG", "A.B.C", "a wallpaper with two dots taken");
	refused("motion off\n", "", "no motion setting taken");
	refused("zone -330", "zone 841", "a zone past +14:00 taken");
	refused("zone -330", "zone -721", "a zone before -12:00 taken");
	refused("zone -330", "zone 99999", "a long number taken");
	refused("zone -330", "zone -", "a lone minus taken");
	refused("dock-position left", "dock-position top", "a dock place not offered taken");
	refused("dock-size 64", "dock-size 50", "a dock size between steps taken");
	refused("dock-size 64", "dock-size 72", "a dock size too large taken");
	refused("dock-hide on", "dock-hide yes", "dock-hide not on or off taken");
	refused("terminal notes", "terminal terminal", "an app twice taken");
	refused("terminal notes", "terminal games", "an unknown app taken");
	refused("terminal notes", "terminal  notes", "two spaces between apps taken");
	refused("terminal notes", "terminal notes ", "a space after the apps taken");
	refused("dock-apps terminal notes", "dock-apps", "no apps taken");
	refused("terminal notes", "files terminal text notes ask settings files",
		"seven apps taken");
	refused("dock-apps terminal notes\n", "dock-apps terminal notes", "no final newline taken");
	refused("mode dark\n", "mode dark\r\n", "a carriage return taken");
	refused("mode dark", "mode\tdark", "a tab taken");
	refused("mode dark", "mode  dark", "two spaces after a key taken");
	refused("mode dark\n", "mode dark\n\n", "an empty line taken");
	refused("mode dark\n", "mode dark\n# a note\n", "a note line taken");
	refused("font serif", "font serif\xe9", "a byte past ASCII taken");

	/* A NUL inside, a line too long, a file too long. */
	char text[2 * SETTINGS_MAX];

	memcpy(text, good, sizeof(good));
	text[20] = '\0';
	settings_defaults(&s);
	back = s;
	check(!settings_parse(text, strlen(good), &s) && same(&s, &back), "a NUL byte taken");
	refused("dock-hide on\n",
		"dock-hide on\nmode "
		"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
		"aaaaaaaaaaaaaaaa\n",
		"a line too long taken");
	memset(text, 'a', sizeof(text));
	memcpy(text, good, strlen(good));
	check(!settings_parse(text, SETTINGS_MAX + 1, &s), "a file too long taken");
	check(!settings_parse(NULL, 10, &s), "no text taken");

	/* Writing: not when it does not fit or the settings are wrong. */
	settings_defaults(&s);
	check(settings_format(&s, buf, 40) == 0, "written into too small a buffer");
	s.dock_icon = 50;
	check(settings_format(&s, buf, sizeof(buf)) == 0, "a bad dock size written");
	settings_defaults(&s);
	s.dock_apps[1] = s.dock_apps[0];
	check(settings_format(&s, buf, sizeof(buf)) == 0, "an app twice written");
	settings_defaults(&s);
	s.zone = CLOCK_ZONE_MAX + 1;
	check(!settings_valid(&s), "a zone too far east valid");

	/* Random bytes changed: refused, or valid settings. */
	u32 seed = 12345, taken = 0;

	for (u32 round = 0; round < 20000; round++) {
		usize len = strlen(good);

		memcpy(text, good, len);
		for (u32 k = 0; k < 1 + round % 3; k++) {
			seed = seed * 1103515245u + 12345u;
			usize at = (seed >> 8) % len;

			seed = seed * 1103515245u + 12345u;
			text[at] = (char)(seed >> 16);
		}
		settings_defaults(&s);
		if (settings_parse(text, len, &s)) {
			taken++;
			check(settings_valid(&s), "a changed file read as settings not valid");
		}
	}
	check(taken > 0, "no changed file was ever taken (the check is too strict to test)");

	if (failures) {
		printf("settings_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("settings_test: all passed (%u of 20000 changed files taken)\n", taken);
	return 0;
}
