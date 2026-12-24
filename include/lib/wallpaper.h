/*
 * Project: Wyrm OS
 * Date: 2026-12-25
 * Authors: kwan, oda, sokpheng001
 *
 * The Wyrm OS wallpaper (lib/wallpaper.c), our own: dusk hills by day (a warm sky, a low
 * sun with a soft glow, three hill ranges fading into the distance) and the same hills at
 * night (a navy sky, a moon and a few stars). Worked out with integers only, for any
 * screen size, with smooth (anti-aliased) hill and sun edges.
 */

#ifndef WYRM_LIB_WALLPAPER_H
#define WYRM_LIB_WALLPAPER_H

#include "lib/gfx.h"
#include "types.h"

#ifndef __ASSEMBLY__

/* The largest picture: each side at most this many pixels. */
#define WALLPAPER_MAX_SIDE 8192u

/*
 * Draw the wallpaper over the whole of s, sized to s (dark: the night look). Returns false,
 * drawing nothing, if s has no pixels or a side above WALLPAPER_MAX_SIDE.
 */
bool wallpaper_draw(struct gfx_surface *s, bool dark);

/* The colour wallpaper_draw gives pixel x, y of a w x h picture (0 outside it or for a
 * size wallpaper_draw refuses). For tests and for checking a screen. */
u32 wallpaper_pixel(u32 w, u32 h, bool dark, u32 x, u32 y);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_WALLPAPER_H */
