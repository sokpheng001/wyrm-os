/*
 * Project: Wyrm OS
 * Date: 2026-12-25
 * Authors: kwan, oda, sokpheng001
 *
 * The Wyrm OS wallpapers (lib/wallpaper.c), our own scenes, each with a day and a night
 * look: the dusk hills (a warm sky, a low sun with a soft glow, three hill ranges fading
 * into the distance; at night a navy sky, a moon and a few stars) and the northern
 * lights (high mountains under a cold clear sky; at night green and violet curtains of
 * light over them, a small moon and stars) and the slow sea (a calm sea under a low sun,
 * its light a path on the water; at night under a moon and stars) and the night city (a
 * skyline of towers, a third of their windows lit at night; by day in a soft haze under a
 * high sun). Worked out with integers only, for any screen size, with smooth
 * (anti-aliased) edges.
 */

#ifndef WYRM_LIB_WALLPAPER_H
#define WYRM_LIB_WALLPAPER_H

#include "lib/gfx.h"
#include "types.h"

#ifndef __ASSEMBLY__

/* The largest picture: each side at most this many pixels. */
#define WALLPAPER_MAX_SIDE 8192u

/* The scenes, and a look: a scene by day or by night. Plain true or false is the dusk
 * hills' night or day look. */
#define WALLPAPER_HILLS		    0u
#define WALLPAPER_AURORA	    1u
#define WALLPAPER_SEA		    2u
#define WALLPAPER_CITY		    3u
#define WALLPAPER_SCENES	    4u
#define WALLPAPER_LOOK(scene, dark) ((u32)(scene) * 2u + ((dark) ? 1u : 0u))

/* A scene's name for the shell ("hills", "aurora", "sea", "city"); NULL past the last. */
const char *wallpaper_scene_name(u32 scene);

/*
 * Draw the wallpaper in look (WALLPAPER_LOOK) over the whole of s, sized to s. Returns
 * false, drawing nothing, for a look past the last scene's, if s has no pixels or a side
 * above WALLPAPER_MAX_SIDE.
 */
bool wallpaper_draw(struct gfx_surface *s, u32 look);

/* Draw only r of s (clipped to it) as wallpaper_draw would: what a moving part covered,
 * put back. False, drawing nothing, as wallpaper_draw refuses. */
bool wallpaper_draw_rect(struct gfx_surface *s, u32 look, struct gfx_rect r);

/* The colour wallpaper_draw gives pixel x, y of a w x h picture (0 outside it or for a
 * size wallpaper_draw refuses). For tests and for checking a screen. */
u32 wallpaper_pixel(u32 w, u32 h, u32 look, u32 x, u32 y);

/*
 * The living wallpaper: slow movement over the picture drawn once. By night twelve
 * brighter stars brighten and fade, each in turn, each in a small square of the sky; by
 * day three soft clouds drift to the right across the sky, about five minutes from one
 * side to the other, between 20% and 44% of the height (above the hills and the sun).
 * Under the northern lights a brighter stretch also runs slowly along the curtains,
 * about two minutes from one side to the other, in a strip of 12% of the width; on the
 * slow sea the glints in the light's path shimmer, only the path changing; in the night
 * city a window lights up or goes dark every two seconds, for 48 seconds. A
 * frame changes only those parts, so a screen redraws only them, and the glass keeps
 * the blur of the still picture. Frames count from 0 to WALLPAPER_FRAMES - 1 and then
 * start again, the movement going on smoothly.
 */
#define WALLPAPER_FRAMES      4800u /* frames in one whole cycle of every movement */
#define WALLPAPER_CHANGES_MAX 14u   /* parts one frame changes, at most */
#define WALLPAPER_TWINKLES    12u
#define WALLPAPER_CLOUDS      3u

/*
 * The parts of a w x h picture in look that differ between frame - 1 (the
 * last frame, for frame 0) and frame, into out (room for WALLPAPER_CHANGES_MAX), inside
 * the picture; their number. Drawing each of them at frame over a picture drawn at
 * frame - 1 gives the picture drawn at frame. 0 for a size wallpaper_draw refuses.
 */
u32 wallpaper_changes(u32 w, u32 h, u32 look, u32 frame, struct gfx_rect *out);

/* Draw r of s (clipped to it) as the living wallpaper looks at frame (taken modulo
 * WALLPAPER_FRAMES). False, drawing nothing, as wallpaper_draw refuses. */
bool wallpaper_draw_frame(struct gfx_surface *s, u32 look, struct gfx_rect r, u32 frame);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_WALLPAPER_H */
