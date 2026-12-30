/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * The settings file (lib/settings.c): the appearance, the time zone and the dock, kept
 * on the disk as short lines of text, one setting each, so they can be read and fixed
 * by hand. Reading is strict, as the file comes from a disk anyone may have changed:
 * the first line must be SETTINGS_HEADER, every setting must be there exactly once with
 * a value offered, nothing else may be in the file, and it must fit SETTINGS_MAX bytes.
 * Anything else and the whole file is refused, so the caller keeps the defaults.
 *
 *   wyrm-settings 1
 *   mode light            light, dark or time
 *   accent blue           blue, green, orange, violet or pink
 *   corners round         square, soft, round or extra
 *   font sans             sans, rounded, serif or simple
 *   glass 80              0 to 100
 *   motion on             on or off (off: "Reduce motion", the wallpaper keeps still)
 *   wallpaper hills       a drawn scene (hills, aurora) or a photo's file name, 8.3
 *   zone 540              minutes east of UTC, -720 to 840
 *   dock-position bottom  bottom, left or right
 *   dock-size 48          32, 40, 48, 56 or 64
 *   dock-hide off         on or off
 *   dock-apps files terminal text notes ask settings   1 to 6 different apps
 */

#ifndef WYRM_LIB_SETTINGS_H
#define WYRM_LIB_SETTINGS_H

#include "lib/theme.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define SETTINGS_HEADER "wyrm-settings 1"
#define SETTINGS_MAX	1024u /* bytes in the file at most */

/* The dock's places, icon sizes and apps, as include/wm.h and the console number them. */
#define SETTINGS_DOCK_BOTTOM	0u
#define SETTINGS_DOCK_RIGHT	2u
#define SETTINGS_DOCK_ICON_MIN	32
#define SETTINGS_DOCK_ICON_MAX	64
#define SETTINGS_DOCK_ICON_STEP 8
#define SETTINGS_DOCK_APPS	6u

#define SETTINGS_WALLPAPER_MAX 12u /* a scene's name or an 8.3 file name, at most */

struct settings {
	struct theme_settings look;
	char wallpaper[SETTINGS_WALLPAPER_MAX + 1]; /* NUL-terminated */
	s32 zone;				    /* minutes east of UTC */
	u32 dock_pos;
	s32 dock_icon;
	bool dock_hide;
	u32 dock_apps[SETTINGS_DOCK_APPS]; /* in the dock's order */
	u32 dock_count;
};

/* The settings Wyrm OS starts with. */
void settings_defaults(struct settings *out);

/* Names, as the file and the dock command use them; NULL past the end. */
const char *settings_dock_position_name(u32 i);
const char *settings_dock_app_name(u32 i);

/* True if name (len bytes) may be the wallpaper: a scene's name, or a file name of 1 to
 * 8 letters, digits, '_' or '-', then maybe a dot and 1 to 3 more of them. Nothing that
 * could reach another folder or device. */
bool settings_wallpaper_ok(const char *name, usize len);

/* True if every value in s is one offered (the dock's apps all different). */
bool settings_valid(const struct settings *s);

/* Write s as the file's text into buf (cap bytes, a final NUL included); returns its
 * length, or 0 if s is not valid or does not fit. */
usize settings_format(const struct settings *s, char *buf, usize cap);

/* Read the file's len bytes in text into *out; false, leaving *out alone, if the file
 * is refused (see above). */
bool settings_parse(const char *text, usize len, struct settings *out);

#endif /* __ASSEMBLY__ */

#endif /* WYRM_LIB_SETTINGS_H */
