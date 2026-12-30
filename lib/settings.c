/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * The settings file (include/lib/settings.h): written with one line per setting, and
 * read back line by line, each line split into its key and its value and checked, with
 * a mark for every setting seen so that a missing or repeated one refuses the file.
 */

#include "lib/settings.h"
#include "lib/clock.h"
#include "lib/wallpaper.h"

#define LINE_MAX 96u /* a line's length at most */

/* What each key sets (in the file's order). */
enum {
	K_MODE,
	K_ACCENT,
	K_CORNERS,
	K_FONT,
	K_GLASS,
	K_MOTION,
	K_WALLPAPER,
	K_ZONE,
	K_DPOS,
	K_DSIZE,
	K_DHIDE,
	K_DAPPS,
	K_COUNT
};

static const char *const keys[K_COUNT] = {"mode",	   "accent",	"corners",   "font",
					  "glass",	   "motion",	"wallpaper", "zone",
					  "dock-position", "dock-size", "dock-hide", "dock-apps"};

const char *settings_dock_position_name(u32 i)
{
	static const char *const names[] = {"bottom", "left", "right"};

	return i <= SETTINGS_DOCK_RIGHT ? names[i] : NULL;
}

const char *settings_dock_app_name(u32 i)
{
	static const char *const names[] = {"files", "terminal", "text",
					    "notes", "ask",	 "settings"};

	return i < SETTINGS_DOCK_APPS ? names[i] : NULL;
}

void settings_defaults(struct settings *out)
{
	const char *hills = wallpaper_scene_name(WALLPAPER_HILLS);
	usize i = 0;

	out->look = THEME_DEFAULTS;
	for (; hills[i]; i++)
		out->wallpaper[i] = hills[i];
	out->wallpaper[i] = '\0';
	out->zone = 0;
	out->dock_pos = SETTINGS_DOCK_BOTTOM;
	out->dock_icon = 48;
	out->dock_hide = false;
	for (u32 i = 0; i < SETTINGS_DOCK_APPS; i++)
		out->dock_apps[i] = i;
	out->dock_count = SETTINGS_DOCK_APPS;
}

static bool name_char(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
	       c == '_' || c == '-';
}

bool settings_wallpaper_ok(const char *name, usize len)
{
	usize i = 0, ext = 0;

	if (!name || len == 0 || len > SETTINGS_WALLPAPER_MAX)
		return false;
	for (u32 k = 0; wallpaper_scene_name(k); k++) {
		const char *n = wallpaper_scene_name(k);
		usize j = 0;

		while (j < len && n[j] && n[j] == name[j])
			j++;
		if (j == len && !n[j])
			return true;
	}
	while (i < len && name_char(name[i]))
		i++;
	if (i == 0 || i > 8)
		return false;
	if (i == len)
		return true;
	if (name[i++] != '.')
		return false;
	while (i < len && name_char(name[i]))
		i++, ext++;
	return i == len && ext >= 1 && ext <= 3;
}

bool settings_valid(const struct settings *s)
{
	u32 seen = 0;
	usize n = 0;

	while (n <= SETTINGS_WALLPAPER_MAX && s->wallpaper[n])
		n++;
	if (n > SETTINGS_WALLPAPER_MAX || !settings_wallpaper_ok(s->wallpaper, n))
		return false;

	if (!theme_settings_valid(&s->look) || s->zone < CLOCK_ZONE_MIN ||
	    s->zone > CLOCK_ZONE_MAX || s->dock_pos > SETTINGS_DOCK_RIGHT ||
	    s->dock_icon < SETTINGS_DOCK_ICON_MIN || s->dock_icon > SETTINGS_DOCK_ICON_MAX ||
	    (s->dock_icon - SETTINGS_DOCK_ICON_MIN) % SETTINGS_DOCK_ICON_STEP ||
	    s->dock_count < 1 || s->dock_count > SETTINGS_DOCK_APPS)
		return false;
	for (u32 k = 0; k < s->dock_count; k++) {
		if (s->dock_apps[k] >= SETTINGS_DOCK_APPS || (seen & (1u << s->dock_apps[k])))
			return false;
		seen |= 1u << s->dock_apps[k];
	}
	return true;
}

/* Appending to a buffer that remembers whether everything fitted. */
struct out {
	char *buf;
	usize cap, len;
	bool full;
};

static void put(struct out *o, const char *s)
{
	for (; *s; s++) {
		if (o->len + 1 >= o->cap) {
			o->full = true;
			return;
		}
		o->buf[o->len++] = *s;
	}
}

static void put_int(struct out *o, s32 v)
{
	char digits[12];
	usize n = 0;
	u32 u = v < 0 ? (u32) - (s64)v : (u32)v;

	if (v < 0)
		put(o, "-");
	do {
		digits[n++] = (char)('0' + u % 10);
		u /= 10;
	} while (u);
	while (n) {
		char one[2] = {digits[--n], '\0'};

		put(o, one);
	}
}

static void put_line(struct out *o, u32 key, const char *value)
{
	put(o, keys[key]);
	put(o, " ");
	put(o, value);
	put(o, "\n");
}

usize settings_format(const struct settings *s, char *buf, usize cap)
{
	struct out o = {buf, cap, 0, false};

	if (!settings_valid(s) || !cap)
		return 0;
	put(&o, SETTINGS_HEADER "\n");
	put_line(&o, K_MODE, theme_mode_name(s->look.mode));
	put_line(&o, K_ACCENT, theme_accent_name(s->look.accent));
	put_line(&o, K_CORNERS, theme_corners_name(s->look.corners));
	put_line(&o, K_FONT, theme_font_name(s->look.font));
	put(&o, "glass ");
	put_int(&o, s->look.glass);
	put(&o, "\n");
	put_line(&o, K_MOTION, s->look.motion ? "on" : "off");
	put_line(&o, K_WALLPAPER, s->wallpaper);
	put(&o, "zone ");
	put_int(&o, s->zone);
	put(&o, "\n");
	put_line(&o, K_DPOS, settings_dock_position_name(s->dock_pos));
	put(&o, "dock-size ");
	put_int(&o, s->dock_icon);
	put(&o, "\n");
	put_line(&o, K_DHIDE, s->dock_hide ? "on" : "off");
	put(&o, "dock-apps");
	for (u32 k = 0; k < s->dock_count; k++) {
		put(&o, " ");
		put(&o, settings_dock_app_name(s->dock_apps[k]));
	}
	put(&o, "\n");
	if (o.full)
		return 0;
	buf[o.len] = '\0';
	return o.len;
}

/* True if a (len bytes) is the word w. */
static bool is(const char *a, usize len, const char *w)
{
	usize i = 0;

	for (; i < len && w[i]; i++)
		if (a[i] != w[i])
			return false;
	return i == len && !w[i];
}

/* The place of word a (len bytes) among names(0), names(1)...; -1 if none. */
static int pick(const char *a, usize len, const char *(*names)(u32))
{
	for (u32 i = 0; names(i); i++)
		if (is(a, len, names(i)))
			return (int)i;
	return -1;
}

/* A whole number, maybe negative, of at most 4 digits; false if a is not one. */
static bool number(const char *a, usize len, s32 *out)
{
	usize i = a[0] == '-' ? 1 : 0;
	s32 v = 0;

	if (len == i || len - i > 4)
		return false;
	for (; i < len; i++) {
		if (a[i] < '0' || a[i] > '9')
			return false;
		v = v * 10 + (a[i] - '0');
	}
	*out = a[0] == '-' ? -v : v;
	return true;
}

static const char *on_off(u32 i)
{
	return i == 0 ? "off" : i == 1 ? "on" : NULL;
}

/* One setting's value v (len bytes) into s; false if it is not one offered. */
static bool take(u32 key, const char *v, usize len, struct settings *s)
{
	int c = 0;
	s32 n = 0;

	switch (key) {
	case K_MODE:
		c = pick(v, len, theme_mode_name);
		s->look.mode = (u8)c;
		break;
	case K_ACCENT:
		c = pick(v, len, theme_accent_name);
		s->look.accent = (u8)c;
		break;
	case K_CORNERS:
		c = pick(v, len, theme_corners_name);
		s->look.corners = (u8)c;
		break;
	case K_FONT:
		c = pick(v, len, theme_font_name);
		s->look.font = (u8)c;
		break;
	case K_GLASS:
		if (!number(v, len, &n) || n < 0 || n > (s32)THEME_GLASS_MAX)
			return false;
		s->look.glass = (u8)n;
		break;
	case K_MOTION:
		c = pick(v, len, on_off);
		s->look.motion = c == 1;
		break;
	case K_WALLPAPER:
		if (!settings_wallpaper_ok(v, len))
			return false;
		for (usize i = 0; i < len; i++)
			s->wallpaper[i] = v[i];
		s->wallpaper[len] = '\0';
		break;
	case K_ZONE:
		if (!number(v, len, &n))
			return false;
		s->zone = n;
		break;
	case K_DPOS:
		c = pick(v, len, settings_dock_position_name);
		s->dock_pos = (u32)c;
		break;
	case K_DSIZE:
		if (!number(v, len, &n))
			return false;
		s->dock_icon = n;
		break;
	case K_DHIDE:
		c = pick(v, len, on_off);
		s->dock_hide = c == 1;
		break;
	default: /* K_DAPPS: names split by single spaces */
		s->dock_count = 0;
		for (usize i = 0; i <= len && c >= 0;) {
			usize j = i;

			while (j < len && v[j] != ' ')
				j++;
			if (s->dock_count == SETTINGS_DOCK_APPS)
				return false;
			c = pick(v + i, j - i, settings_dock_app_name);
			s->dock_apps[s->dock_count++] = (u32)c;
			i = j + 1;
		}
		break;
	}
	return c >= 0;
}

bool settings_parse(const char *text, usize len, struct settings *out)
{
	struct settings s;
	u32 seen = 0;
	usize i = 0, hl = sizeof(SETTINGS_HEADER) - 1;

	if (!text || len > SETTINGS_MAX || len < hl + 1 || !is(text, hl, SETTINGS_HEADER) ||
	    text[hl] != '\n')
		return false;
	settings_defaults(&s);
	for (i = hl + 1; i < len;) {
		usize end = i, sp;

		while (end < len && text[end] != '\n')
			end++;
		/* Every line ends with a newline, holds printable text only and is short. */
		if (end == len || end - i > LINE_MAX)
			return false;
		for (usize k = i; k < end; k++)
			if (text[k] < ' ' || text[k] > '~')
				return false;
		for (sp = i; sp < end && text[sp] != ' '; sp++)
			;
		if (sp == end || sp + 1 == end)
			return false;

		u32 key = K_COUNT;

		for (u32 k = 0; k < K_COUNT; k++)
			if (is(text + i, sp - i, keys[k]))
				key = k;
		if (key == K_COUNT || (seen & (1u << key)) ||
		    !take(key, text + sp + 1, end - sp - 1, &s))
			return false;
		seen |= 1u << key;
		i = end + 1;
	}
	if (seen != (1u << K_COUNT) - 1 || !settings_valid(&s))
		return false;
	*out = s;
	return true;
}
