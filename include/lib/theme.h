/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Appearance (lib/theme.c): the user's choices of docs/DESIGN.md, Customization (mode,
 * accent colour, corner style and font) worked out into what drawing code uses: colours,
 * corner radii and a font family. Every window, bar and button takes its look from here.
 */

#ifndef WYRM_LIB_THEME_H
#define WYRM_LIB_THEME_H

#include "lib/stroke.h"
#include "types.h"

#ifndef __ASSEMBLY__

/* Mode. By time of day: light from THEME_DAY_START to THEME_DAY_END (minutes after
 * midnight), dark the rest of the day. */
#define THEME_LIGHT	  0u
#define THEME_DARK	  1u
#define THEME_BY_TIME	  2u
#define THEME_MODES	  3u
#define THEME_DAY_START	  (7u * 60u)
#define THEME_DAY_END	  (19u * 60u)
#define THEME_MINUTES_DAY (24u * 60u)

/* Accent colours: blue (the default), green, orange, violet, pink. */
#define THEME_BLUE    0u
#define THEME_GREEN   1u
#define THEME_ORANGE  2u
#define THEME_VIOLET  3u
#define THEME_PINK    4u
#define THEME_ACCENTS 5u

/* Corner styles: square, soft, round (the default), extra round. */
#define THEME_SQUARE	  0u
#define THEME_SOFT	  1u
#define THEME_ROUND	  2u
#define THEME_EXTRA_ROUND 3u
#define THEME_CORNERS	  4u
#define THEME_RADIUS_MAX  34 /* the largest radius of any style */

/* Fonts: the four Wyrm OS families (fonts the user adds come later). */
#define THEME_SANS    0u
#define THEME_ROUNDED 1u
#define THEME_SERIF   2u
#define THEME_SIMPLE  3u
#define THEME_FONTS   4u

struct fonttext_font; /* lib/fonttext.h */

/* Glass: how clear, from 0 (frosted) to THEME_GLASS_MAX; mostly clear by default. */
#define THEME_GLASS_MAX	    100u
#define THEME_GLASS_DEFAULT 80u

struct theme_settings {
	u8 mode, accent, corners, font;
	u8 glass;
	u8 motion; /* 1: the wallpaper may move; 0: "Reduce motion", nothing moves */
};

/* The defaults: light, blue, round corners, Wyrm Sans, mostly clear glass, motion on. */
#define THEME_DEFAULTS                                                                             \
	((struct theme_settings){THEME_LIGHT, THEME_BLUE, THEME_ROUND, THEME_SANS,                 \
				 THEME_GLASS_DEFAULT, 1})

struct theme {
	bool dark; /* the mode in effect */
	/* Colours, 0x00RRGGBB. */
	u32 desktop;		       /* where nothing else is (until wallpapers come) */
	u32 surface;		       /* window title bars and panels */
	u32 text;		       /* text on surface */
	u32 line;		       /* frame and separator lines */
	u32 accent;		       /* selection, focus and the main button */
	u32 on_accent;		       /* text on the accent colour */
	u32 close, minimise, maximise; /* the window buttons */
	/* Corner radii in pixels: window, inner pane, small control, top bar, dock. */
	s32 r_window, r_pane, r_control, r_bar, r_dock;
	const struct stroke_family *font;
	u8 glass; /* how clear glass is, 0..THEME_GLASS_MAX */
	/* A font the user added, drawn instead of font where it is set (never by
	 * theme_resolve: the kernel sets it, include/console.h). */
	const struct fonttext_font *added;
};

/* True if every choice in s is one of those above. */
bool theme_settings_valid(const struct theme_settings *s);

/*
 * Work out the look for settings s at minute (minutes after midnight, local time; only
 * used for THEME_BY_TIME, and read modulo a day). Invalid choices fall back to the
 * defaults one by one, so the result is always a whole, usable look.
 */
void theme_resolve(const struct theme_settings *s, u32 minute, struct theme *out);

/* Names, for settings and the shell: "light", "blue", "round", "sans" and so on; NULL
 * past the end. */
const char *theme_mode_name(u32 mode);
const char *theme_accent_name(u32 accent);
const char *theme_corners_name(u32 corners);
const char *theme_font_name(u32 font);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_THEME_H */
