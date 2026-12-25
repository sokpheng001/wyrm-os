/*
 * Project: Wyrm OS
 * Date: 2026-12-24
 * Authors: kwan, oda, sokpheng001
 *
 * Glass (lib/glass.c), as docs/DESIGN.md describes it: a picture blurred once (a box blur
 * run three times, close to a Gaussian), and see-through panels with rounded corners that
 * show the matching part of the blurred picture, tinted, with a thin bright edge and a
 * highlight along their top. Cheap on purpose, for drawing without a graphics card.
 */

#ifndef WYRM_LIB_GLASS_H
#define WYRM_LIB_GLASS_H

#include "lib/gfx.h"
#include "types.h"

#ifndef __ASSEMBLY__

/* The largest blur radius, in pixels. */
#define GLASS_BLUR_MAX 64u

/* Pixels of work space glass_blur needs for a surface s: two lines of the longer side. */
#define GLASS_BLUR_WORK(w, h) (2u * ((w) > (h) ? (w) : (h)))

/* Strength of a colour laid over glass: 0 (none) to GLASS_ALPHA_ONE (covers it). */
#define GLASS_ALPHA_ONE 256u

/* How a panel looks: each colour (0x00RRGGBB) with its strength. */
struct glass_look {
	u32 tint, tint_alpha;		/* over the whole panel */
	u32 edge, edge_alpha;		/* the one-pixel outline */
	u32 highlight, highlight_alpha; /* the row just inside the top edge */
};

/*
 * Blur s in place: a box of 2 * radius + 1 pixels, run three times along every row and
 * then three times down every column. By the central limit theorem three box passes come
 * close to a Gaussian with a standard deviation of sqrt(radius * (radius + 1)) (W. M.
 * Wells, "Efficient synthesis of Gaussian filters by cascaded uniform filters", IEEE
 * Trans. PAMI 8(2), 1986). Each pass costs the same whatever the radius (a running sum).
 * Pixels past the edges count as copies of the edge pixel, so edges do not darken. Each
 * colour channel is blurred alone and rounded to the nearest value.
 *
 * work must hold work_len >= GLASS_BLUR_WORK(width, height) pixels. Returns false,
 * changing nothing, if radius is above GLASS_BLUR_MAX, the work space is too small or s
 * has no pixels. A radius of 0 changes nothing.
 */
bool glass_blur(struct gfx_surface *s, u32 radius, u32 *work, usize work_len);

/*
 * Draw a glass panel filling frame with its corners rounded by radius (cut to half the
 * frame's width or height; pixel centres tested against the circle, as the windows of
 * kernel/wm.c are), inside clip. blurred is the blurred picture behind, lined up with
 * dst (its pixel x, y lies under dst's pixel x, y): each panel pixel is that pixel with
 * the tint over it, then the edge or highlight over that. Pixels of the panel outside
 * blurred, clip or dst, and pixels outside the rounded outline, are left as they were.
 */
void glass_panel(struct gfx_surface *dst, struct gfx_rect clip, struct gfx_rect frame, s32 radius,
		 const struct gfx_surface *blurred, const struct glass_look *look);

/* True if pixel x, y lies inside frame with its corners rounded by radius. */
bool glass_holds(struct gfx_rect frame, s32 radius, s32 x, s32 y);

/* How clear glass is: 0 (frosted, the tint covers 90 % or more) to GLASS_CLEAR_MAX
 * (clearest); the default, mostly clear, gives the looks of docs/DESIGN.md. */
#define GLASS_CLEAR_MAX	    100u
#define GLASS_CLEAR_DEFAULT 80u

/* The looks of docs/DESIGN.md at clear (above GLASS_CLEAR_MAX counts as it): white glass in
 * light mode (about 26 % at the default), navy glass in dark mode (about 30 %), from
 * about 10 % and 14 % at the clearest to 90 % and 94 % frosted, each with its bright edge
 * and top highlight. */
void glass_look_for(bool dark, u32 clear, struct glass_look *out);

/* a with b laid over it at strength alpha (0..GLASS_ALPHA_ONE), each channel rounded. */
u32 glass_mix(u32 a, u32 b, u32 alpha);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_GLASS_H */
