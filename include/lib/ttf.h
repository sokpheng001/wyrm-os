/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * TrueType font reader (lib/ttf.c): checks a TrueType or OpenType file with TrueType
 * outlines (OpenType specification 1.9, tables head, maxp, hhea, hmtx, cmap, loca and
 * glyf), maps characters to glyphs and turns a glyph's outline into Wyrm OS's own outline
 * form. Every offset and count in the file is checked before it is used, as the file may
 * come from anywhere; it reads the file in place and allocates nothing.
 */

#ifndef WYRM_LIB_TTF_H
#define WYRM_LIB_TTF_H

#include "types.h"

#ifndef __ASSEMBLY__

#define TTF_MAX_POINTS	   2048 /* outline points, after the implied ones are added */
#define TTF_MAX_CONTOURS   256
#define TTF_MAX_DEPTH	   8	/* composite glyphs inside composite glyphs */
#define TTF_MAX_COMPONENTS 1024 /* components read for one glyph, at every depth */

/* A checked font: the file, and where its tables lie in it. */
struct ttf_font {
	const u8 *data;
	usize len;
	u32 glyf, glyf_len, loca, hmtx, cmap4, cmap4_len;
	u16 units_per_em, num_glyphs, num_hmetrics;
	bool long_loca;
	s16 ascent, descent, line_gap; /* hhea, font units */
};

/*
 * A glyph's outline in Wyrm OS's form: contours of points in font units (y up), each
 * either on the curve or the control point of a quadratic curve between the on-curve
 * points before and after it. Unlike TrueType's form no two control points follow each
 * other and every contour starts on the curve, so a renderer needs no implied points.
 * Contour k is points end[k - 1] + 1 .. end[k] (from 0 for the first), closed.
 */
struct ttf_point {
	s16 x, y;
	bool on;
};

struct ttf_outline {
	struct ttf_point pt[TTF_MAX_POINTS];
	u16 end[TTF_MAX_CONTOURS];
	u16 npoints, ncontours;
	u16 advance; /* font units */
	s16 lsb;     /* left side bearing, font units */
	/* ttf_glyph's working space: the glyph as stored in the file. */
	s16 raw_x[TTF_MAX_POINTS], raw_y[TTF_MAX_POINTS];
	u8 raw_flags[TTF_MAX_POINTS];
	u16 raw_end[TTF_MAX_CONTOURS];
};

/* Check the len bytes at data as a font and fill *f; false (f unusable) for anything
 * malformed, unsupported (no TrueType outlines, no Unicode BMP character map) or out of
 * range. data must stay as it is while f is used. */
bool ttf_open(struct ttf_font *f, const u8 *data, usize len);

/* The glyph for Unicode character c (BMP only); 0, the missing-glyph box, if the font
 * has none. */
u32 ttf_glyph_index(const struct ttf_font *f, u32 c);

/* Glyph g's outline and metrics into *out; false for a bad glyph number, a malformed
 * glyph, or one too large for struct ttf_outline. A composite glyph (made of others,
 * each moved, scaled or turned) gives its components' contours in place; one nested
 * deeper than TTF_MAX_DEPTH (or made of itself) or with more than TTF_MAX_COMPONENTS
 * components in all is refused. An empty glyph (a space) gives no contours. */
bool ttf_glyph(const struct ttf_font *f, u32 g, struct ttf_outline *out);

#endif

#endif
