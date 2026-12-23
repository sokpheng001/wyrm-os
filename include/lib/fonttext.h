/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Text in an added font (lib/fonttext.c): characters looked up in the font reader's
 * checked answer (include/lib/fontout.h), each glyph filled anti-aliased
 * (lib/outline.c) at its exact sub-pixel pen position and blended into a surface.
 */

#ifndef WYRM_LIB_FONTTEXT_H
#define WYRM_LIB_FONTTEXT_H

#include "lib/fontout.h"
#include "lib/gfx.h"
#include "lib/outline.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define FONTTEXT_MAX_SIZE 128 /* largest pixels per em */
#define FONTTEXT_BOX	  256 /* largest glyph drawn, in pixels each way (more is cut) */

/* A checked answer with an index of where each character's record starts. */
struct fonttext_font {
	const u8 *answer;
	struct fontout_header h;
	u32 first, count;
	u32 offset[FONTOUT_MAX_CHARS];
};

/* Working space for drawing one glyph at a time. */
struct fonttext_work {
	struct ttf_outline glyph;
	u8 alpha[FONTTEXT_BOX * FONTTEXT_BOX];
	s32 acc[(FONTTEXT_BOX + 2) * FONTTEXT_BOX];
};

/*
 * Index a checked answer (fontout_check passed for first and count with header h) into
 * *f; answer must stay as it is while f is used. False if a record cannot be read.
 */
bool fonttext_open(struct fonttext_font *f, const u8 *answer, const struct fontout_header *h,
		   u32 first, u32 count, struct fonttext_work *w);

/* The pen's advance over the len bytes of s at size pixels per em, in 1/256 pixel.
 * Bytes outside the answer's characters advance nothing. */
s64 fonttext_width(const struct fonttext_font *f, const char *s, usize len, u32 size);

/*
 * Draw the len bytes of s at size pixels per em (1..FONTTEXT_MAX_SIZE) in color into
 * dst, inside clip, the pen starting at x (1/256 pixel) on the baseline y (pixels).
 * Each glyph lands at the pen's exact position, so text keeps its spacing at every
 * size. Bytes outside the answer's characters are skipped. False for a bad size.
 */
bool fonttext_draw(struct gfx_surface *dst, struct gfx_rect clip, const struct fonttext_font *f,
		   s32 x, s32 y, u32 size, const char *s, usize len, u32 color,
		   struct fonttext_work *w);

/* The sample a font is shown with: a w x h picture (at least FONTTEXT_SAMPLE_W x
 * FONTTEXT_SAMPLE_H) filled white, its name and three lines at 16, 28 and 44 pixels per
 * em in near-black. Returns how many pixels are not white (0 if s is too small). */
#define FONTTEXT_SAMPLE_W 640
#define FONTTEXT_SAMPLE_H 200
u32 fonttext_sample(struct gfx_surface *s, const struct fonttext_font *f, const char *name,
		    struct fonttext_work *w);

#endif

#endif
