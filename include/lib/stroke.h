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

extern const u16 stroke_font_start[STROKE_LAST - STROKE_FIRST + 1];
extern const u8 stroke_font_data[];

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

/* bg moved toward fg by a / 255, each 8-bit channel rounded to nearest. */
u32 stroke_blend(u32 bg, u32 fg, u32 a);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_STROKE_H */
