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

/* Draw only r of s (clipped to it) as wallpaper_draw would: what a moving part covered,
 * put back. False, drawing nothing, as wallpaper_draw refuses. */
bool wallpaper_draw_rect(struct gfx_surface *s, bool dark, struct gfx_rect r);

/* The colour wallpaper_draw gives pixel x, y of a w x h picture (0 outside it or for a
 * size wallpaper_draw refuses). For tests and for checking a screen. */
u32 wallpaper_pixel(u32 w, u32 h, bool dark, u32 x, u32 y);

/*
 * The night look's twinkling stars, the first living part of the wallpaper: a few
 * brighter stars that slowly brighten and fade, each in turn, over the wallpaper drawn
 * once. Each lies in a small square (wallpaper_twinkle_rect) of the sky, away from the
 * moon and the hills; drawing it changes nothing else, so a screen redraws only these
 * squares, and the glass keeps the blur of the still picture.
 */
#define WALLPAPER_TWINKLES	 12u
#define WALLPAPER_TWINKLE_SIDE	 7   /* pixels: the square around each star */
#define WALLPAPER_TWINKLE_FRAMES 32u /* frames from dark to bright and back */

/* Star k's square in a w x h picture, inside it (empty for k past the last). */
struct gfx_rect wallpaper_twinkle_rect(u32 w, u32 h, u32 k);

/*
 * Draw star k's square of s at frame (any count; the star's look repeats every
 * WALLPAPER_TWINKLE_FRAMES): the still wallpaper there with the star over it, from
 * unseen to its brightest and back. False, drawing nothing, for the day look (it has no
 * stars), for k past the last or for a surface wallpaper_draw refuses.
 */
bool wallpaper_twinkle(struct gfx_surface *s, bool dark, u32 k, u32 frame);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_WALLPAPER_H */
