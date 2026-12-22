/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * Text in the fixed-width Wyrm Sans (docs/DESIGN.md, Typography): letters stored as
 * strokes (lib/stroke_font.c, made by tools/mkstroke.c) and drawn with smooth edges at
 * any scale, blended into what lies below (lib/stroke.c). No floating point.
 */

#ifndef WYRM_LIB_STROKE_H
#define WYRM_LIB_STROKE_H

#include "lib/gfx.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define STROKE_FIRST	 32  /* the first character with a glyph (space) */
#define STROKE_LAST	 126 /* and the last ('~') */
#define STROKE_END_LINE	 255 /* in the data: a stroke ends */
#define STROKE_END_GLYPH 254 /* a glyph ends */
#define STROKE_HAIR	 253 /* before a stroke: a hairline, half the stroke width */

extern const u16 stroke_font_start[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_font_data[];
/* The proportional families: glyph data and each glyph's advance (tenths of a unit). */
extern const u16 stroke_sans_start[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_sans_advance[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_sans_data[];
extern const u16 stroke_rounded_start[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_rounded_advance[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_rounded_data[];
extern const u16 stroke_serif_start[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_serif_advance[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_serif_data[];
extern const u16 stroke_simple_start[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_simple_advance[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_simple_data[];

/* Each character fills a cell of the console's size at the same scale (include/fbcon.h). */
#define STROKE_CELL_W(scale) (6u * (scale))
#define STROKE_CELL_H(scale) (10u * (scale))
#define STROKE_SCALE_MAX     8u

/*
 * How the 10-unit design cell (points in tenths of a unit) lands in a pixel cell: one
 * unit is STROKE_UNIT_PX / 100 of a pixel per scale step, the point (0, STROKE_TOP)
 * goes to (STROKE_LEFT / 10 * scale, 0) of the cell, and strokes are STROKE_WIDTH / 100
 * units wide.
 */
#define STROKE_UNIT_PX 58  /* 0.58 px per unit at scale 1: 10 units = 5.8 of 6 px */
#define STROKE_LEFT    1   /* 0.1 px per scale step: the 5.8 px centred in 6 */
#define STROKE_TOP     46  /* y = 4.6 at the cell's top: 4.6..21.8 fits 10 px */
#define STROKE_WIDTH   145 /* 1.45 units */

/* Bytes of scratch memory stroke_text needs at scale. */
#define STROKE_SCRATCH(scale) (STROKE_CELL_W(scale) * STROKE_CELL_H(scale))

/*
 * Draw the len characters of s in color, the first cell's top-left pixel at (x, y),
 * inside clip: every pixel a stroke touches is blended toward color by how much of it
 * the stroke covers, the rest left as it was. Characters without a glyph are drawn as
 * '?'. scratch holds STROKE_SCRATCH(scale) bytes. Returns false (drawing nothing) if
 * scale is 0 or above STROKE_SCALE_MAX.
 */
bool stroke_text(struct gfx_surface *dst, struct gfx_rect clip, s32 x, s32 y, const char *s,
		 usize len, u32 scale, u32 color, u8 *scratch);

/*
 * The coverage of character c's cell at scale, as stroke_text draws it: one byte per
 * pixel, row by row (STROKE_CELL_W(scale) a row), 0 for none and 255 for full, written
 * to cov (STROKE_SCRATCH(scale) bytes). A character without a glyph gives '?'. Returns
 * false (writing nothing) for a bad scale, as stroke_text.
 */
bool stroke_glyph(u8 *cov, char c, u32 scale);

/*
 * Proportional text (the desktop's fonts, docs/DESIGN.md, Typography): a family's glyphs
 * each as wide as their own advance (at most STROKE_PROP_ADV_MAX tenths of a unit), in
 * two weights. Bold: strokes bold_width / 100 units wide (1.6 times), and every glyph but
 * the space bold_bear tenths (at most STROKE_BOLD_BEAR_MAX) wider on either side, so the
 * space between letters stays the same (the approved samples' rule: half the stroke
 * width plus the family's air on each side). At most STROKE_PROP_BOX_W pixels are worked
 * on for one glyph (one more on either side for smooth edges).
 */
#define STROKE_REGULAR	     0u
#define STROKE_BOLD	     1u
#define STROKE_PROP_ADV_MAX  142
#define STROKE_BOLD_BEAR_MAX 5
#define STROKE_PROP_BOX_W(scale)                                                                   \
	((STROKE_PROP_ADV_MAX + 2 * STROKE_BOLD_BEAR_MAX) * STROKE_UNIT_PX * (scale) / 1000u + 4u)
#define STROKE_PROP_SCRATCH(scale) (STROKE_PROP_BOX_W(scale) * STROKE_CELL_H(scale))

struct stroke_family {
	const u16 *start;      /* each glyph's offset in data */
	const u8 *advance;     /* each glyph's width, tenths of a unit */
	const u8 *data;	       /* strokes, as stroke_font_data */
	u16 width, bold_width; /* stroke widths, hundredths of a unit */
	u8 bold_bear;	       /* tenths added on either side of a Bold glyph */
	bool round_ends;       /* round stroke ends (else flat) */
};

/* Wyrm Sans (the system default), Wyrm Rounded (round ends, rounder bowls), Wyrm Serif
 * (round bowls, fine serifs drawn as hairlines) and Wyrm Simple (circles and straight
 * lines, a light stroke). */
extern const struct stroke_family stroke_wyrm_sans;
extern const struct stroke_family stroke_wyrm_rounded;
extern const struct stroke_family stroke_wyrm_serif;
extern const struct stroke_family stroke_wyrm_simple;

/* Pixels the len characters of s take in family fam at scale in weight (STROKE_REGULAR
 * or STROKE_BOLD; 0 for a bad family, scale or weight; at most 0xffffffff). Characters
 * without a glyph count as '?'. */
u32 stroke_prop_width(const struct stroke_family *fam, const char *s, usize len, u32 scale,
		      u32 weight);

/*
 * As stroke_text, in family fam in weight (false, drawing nothing, for a bad family,
 * scale or weight): the first character's left edge at x, each next one its advance
 * further (positions kept in 1/256 pixel, so the text is as wide as stroke_prop_width
 * says), STROKE_CELL_H(scale) pixels tall from y. scratch holds STROKE_PROP_SCRATCH(scale)
 * bytes.
 */
bool stroke_prop_text(struct gfx_surface *dst, struct gfx_rect clip, s32 x, s32 y,
		      const struct stroke_family *fam, const char *s, usize len, u32 scale,
		      u32 weight, u32 color, u8 *scratch);

/* bg moved toward fg by a / 255, each 8-bit channel rounded to nearest. */
u32 stroke_blend(u32 bg, u32 fg, u32 a);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_STROKE_H */
