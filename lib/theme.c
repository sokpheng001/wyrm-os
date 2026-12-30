/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Appearance: settings worked out into colours, radii and a font (docs/DESIGN.md,
 * Customization). Light mode keeps the colours the desktop has used so far; dark mode
 * uses deep navy greys, with text and lines lighter than what lies under them by about
 * the same contrast. The accents are our own picks, each readable with white text.
 */

#include "lib/theme.h"

struct palette {
	u32 desktop, surface, text, line;
};

static const struct palette light = {0x5b7fa6u, 0xf4f4f7u, 0x1c1c24u, 0xc4c4ceu};
static const struct palette dark = {0x1b2433u, 0x2a2d38u, 0xececf2u, 0x464a5au};

/* Each accent in light mode and, a little brighter for dark backgrounds, in dark mode. */
static const u32 accents[THEME_ACCENTS][2] = {
    {0x2f6fdeu, 0x4c8df5u}, /* blue */
    {0x23935au, 0x34b072u}, /* green */
    {0xd8720fu, 0xf08a2au}, /* orange */
    {0x7a4fdeu, 0x9772f2u}, /* violet */
    {0xd3437fu, 0xea6299u}, /* pink */
};

/* Window / inner pane / small control / top bar / dock, per style (docs/DESIGN.md). */
static const s32 radii[THEME_CORNERS][5] = {
    {6, 4, 4, 6, 8},	  /* square */
    {12, 8, 6, 10, 16},	  /* soft */
    {22, 14, 9, 14, 26},  /* round */
    {32, 20, 14, 19, 34}, /* extra round */
};

static const struct stroke_family *const fonts[THEME_FONTS] = {
    &stroke_wyrm_sans, &stroke_wyrm_rounded, &stroke_wyrm_serif, &stroke_wyrm_simple};

static const char *const mode_names[THEME_MODES] = {"light", "dark", "time"};
static const char *const accent_names[THEME_ACCENTS] = {"blue", "green", "orange", "violet",
							"pink"};
static const char *const corner_names[THEME_CORNERS] = {"square", "soft", "round", "extra"};
static const char *const font_names[THEME_FONTS] = {"sans", "rounded", "serif", "simple"};

bool theme_settings_valid(const struct theme_settings *s)
{
	return s && s->mode < THEME_MODES && s->accent < THEME_ACCENTS &&
	       s->corners < THEME_CORNERS && s->font < THEME_FONTS && s->glass <= THEME_GLASS_MAX &&
	       s->motion <= 1;
}

void theme_resolve(const struct theme_settings *s, u32 minute, struct theme *out)
{
	struct theme_settings d = THEME_DEFAULTS, v = s ? *s : d;

	if (v.mode >= THEME_MODES)
		v.mode = d.mode;
	if (v.accent >= THEME_ACCENTS)
		v.accent = d.accent;
	if (v.corners >= THEME_CORNERS)
		v.corners = d.corners;
	if (v.font >= THEME_FONTS)
		v.font = d.font;
	if (v.glass > THEME_GLASS_MAX)
		v.glass = d.glass;

	minute %= THEME_MINUTES_DAY;
	bool is_dark =
	    v.mode == THEME_DARK ||
	    (v.mode == THEME_BY_TIME && (minute < THEME_DAY_START || minute >= THEME_DAY_END));
	const struct palette *p = is_dark ? &dark : &light;
	const s32 *r = radii[v.corners];

	out->dark = is_dark;
	out->desktop = p->desktop;
	out->surface = p->surface;
	out->text = p->text;
	out->line = p->line;
	out->accent = accents[v.accent][is_dark ? 1 : 0];
	out->on_accent = 0xffffffu;
	out->close = 0xe5484du;
	out->minimise = 0xf2a93bu;
	out->maximise = 0x3fb06bu;
	out->r_window = r[0];
	out->r_pane = r[1];
	out->r_control = r[2];
	out->r_bar = r[3];
	out->r_dock = r[4];
	out->font = fonts[v.font];
	out->glass = v.glass;
	out->added = NULL;
}

static const char *name(const char *const *names, u32 n, u32 i)
{
	return i < n ? names[i] : NULL;
}

const char *theme_mode_name(u32 mode)
{
	return name(mode_names, THEME_MODES, mode);
}

const char *theme_accent_name(u32 accent)
{
	return name(accent_names, THEME_ACCENTS, accent);
}

const char *theme_corners_name(u32 corners)
{
	return name(corner_names, THEME_CORNERS, corners);
}

const char *theme_font_name(u32 font)
{
	return name(font_names, THEME_FONTS, font);
}
