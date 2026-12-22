/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * Drawing the stroke font. Each stroke segment is a line of the stroke's width; a pixel
 * is covered by how far its centre lies inside it, measured as a distance (a smooth edge
 * one pixel wide, the coverage-by-distance method of Gupta and Sproull, "Filtering Edges
 * for Gray-Scale Displays", SIGGRAPH 1981). Inside a stroke the joins are round; the two
 * free ends of a stroke are cut flat, as Wyrm Sans is (or round, as Wyrm Rounded's are),
 * and a hairline stroke is half as wide. A glyph's coverage is the most any
 * of its segments gives each pixel, so joins are not darker, and is then blended into the
 * surface. All in integers: positions in 1/256 pixel.
 */

#include "lib/stroke.h"

#define F 256 /* fixed-point steps per pixel */

static u64 isqrt(u64 v)
{
	u64 r = 0, bit = (u64)1 << 62;

	while (bit > v)
		bit >>= 2;
	while (bit) {
		if (v >= r + bit) {
			v -= r + bit;
			r = (r >> 1) + bit;
		} else {
			r >>= 1;
		}
		bit >>= 2;
	}
	return r;
}

static s64 clamp(s64 v, s64 lo, s64 hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* A design x (tenths of a unit) in 1/256 pixel, design x 0 lying at x0. */
static s64 to_x(u8 v, u32 scale, s64 x0)
{
	return ((s64)v * scale * STROKE_UNIT_PX * F) / 1000 + x0;
}

static s64 to_y(u8 v, u32 scale)
{
	return (((s64)v - STROKE_TOP) * scale * STROKE_UNIT_PX * F) / 1000;
}

struct seg {
	s64 ax, ay, bx, by;
	bool flat_a, flat_b; /* a free end of the stroke, cut flat */
};

/* Coverage (0..F) of the pixel whose centre is px, py by the segment. */
static s64 coverage(const struct seg *g, s64 px, s64 py, s64 hw)
{
	s64 dx = g->bx - g->ax, dy = g->by - g->ay;
	s64 l2 = dx * dx + dy * dy;
	s64 qx = px - g->ax, qy = py - g->ay;
	s64 t = qx * dx + qy * dy;

	if (l2 == 0) {
		s64 d = (s64)isqrt((u64)(qx * qx + qy * qy));

		return clamp(hw + F / 2 - d, 0, F);
	}
	s64 len = (s64)isqrt((u64)l2);
	s64 cross = qx * dy - qy * dx;
	s64 perp = (cross < 0 ? -cross : cross) / len;
	s64 side = clamp(hw + F / 2 - perp, 0, F);

	if ((t < 0 && !g->flat_a) || (t > l2 && !g->flat_b)) {
		/* Past a joined end: round, by the distance from that end point. */
		s64 ex = t < 0 ? qx : px - g->bx, ey = t < 0 ? qy : py - g->by;
		s64 d = (s64)isqrt((u64)(ex * ex + ey * ey));

		return clamp(hw + F / 2 - d, 0, F);
	}
	/* A flat end fades out across the half pixel either side of its line. */
	if (g->flat_a)
		side = clamp(F / 2 + t / len, 0, side);
	if (g->flat_b)
		side = clamp(F / 2 + (l2 - t) / len, 0, side);
	return side;
}

/* Add the segment's coverage to the cell's (the larger of the two for each pixel). */
static void cover(u8 *cov, s32 cw, s32 ch, const struct seg *g, s64 hw)
{
	s64 m = hw + F;
	s64 x0 = (g->ax < g->bx ? g->ax : g->bx) - m, x1 = (g->ax > g->bx ? g->ax : g->bx) + m;
	s64 y0 = (g->ay < g->by ? g->ay : g->by) - m, y1 = (g->ay > g->by ? g->ay : g->by) + m;
	s32 px0 = (s32)clamp(x0 / F, 0, cw), px1 = (s32)clamp(x1 / F + 1, 0, cw);
	s32 py0 = (s32)clamp(y0 / F, 0, ch), py1 = (s32)clamp(y1 / F + 1, 0, ch);

	for (s32 py = py0; py < py1; py++)
		for (s32 px = px0; px < px1; px++) {
			s64 c = coverage(g, (s64)px * F + F / 2, (s64)py * F + F / 2, hw);
			u8 v = (u8)(c >= F ? 255 : c);

			if (v > cov[py * cw + px])
				cov[py * cw + px] = v;
		}
}

/* The coverage of the glyph whose data starts at p in a cw x ch box, design x 0 lying x0
 * (1/256 pixel) from the box's left edge, its strokes width / 100 units wide (hairlines
 * half that). */
static void glyph_cov(u8 *cov, s32 cw, s32 ch, const u8 *p, s64 x0, u32 scale, u32 width,
		      bool round_ends)
{
	for (s32 i = 0; i < cw * ch; i++)
		cov[i] = 0;

	s64 hw = (s64)scale * width * STROKE_UNIT_PX * F / 20000;

	while (*p != STROKE_END_GLYPH) {
		/* One stroke: its points up to STROKE_END_LINE. */
		s64 w = hw;

		if (*p == STROKE_HAIR) {
			w = hw / 2;
			p++;
		}
		const u8 *first = p;
		usize n = 0;

		while (p[2 * n] != STROKE_END_LINE)
			n++;
		bool closed = n > 2 && first[0] == first[2 * n - 2] && first[1] == first[2 * n - 1];

		for (usize i = 0; i + 1 < n; i++) {
			struct seg g = {to_x(first[2 * i], scale, x0),
					to_y(first[2 * i + 1], scale),
					to_x(first[2 * i + 2], scale, x0),
					to_y(first[2 * i + 3], scale),
					i == 0 && !closed && !round_ends,
					i + 2 == n && !closed && !round_ends};

			cover(cov, cw, ch, &g, w);
		}
		p = first + 2 * n + 1;
	}
}

/* Character c's index in the tables ('?' for one without a glyph). */
static u32 index_of(char c)
{
	unsigned char u = (unsigned char)c;

	if (u < STROKE_FIRST || u > STROKE_LAST)
		u = '?';
	return u - STROKE_FIRST;
}

bool stroke_glyph(u8 *cov, char c, u32 scale)
{
	if (scale == 0 || scale > STROKE_SCALE_MAX)
		return false;
	glyph_cov(cov, (s32)STROKE_CELL_W(scale), (s32)STROKE_CELL_H(scale),
		  stroke_font_data + stroke_font_start[index_of(c)],
		  (s64)STROKE_LEFT * scale * F / 10, scale, STROKE_WIDTH, false);
	return true;
}

u32 stroke_blend(u32 bg, u32 fg, u32 a)
{
	u32 r = 0;

	for (u32 shift = 0; shift < 24; shift += 8) {
		u32 b = (bg >> shift) & 0xff, f = (fg >> shift) & 0xff;

		r |= ((f * a + b * (255 - a) + 127) / 255) << shift;
	}
	return r;
}

/* Blend the box's coverage (box.w a row) in color into dst, inside lim. */
static void put(struct gfx_surface *dst, struct gfx_rect lim, const u8 *cov, struct gfx_rect box,
		u32 color)
{
	struct gfx_rect a = gfx_rect_intersect(box, lim);

	if (gfx_rect_empty(a))
		return;
	for (s32 py = a.y; py < a.y + a.h; py++) {
		u32 *row = dst->pixels + (usize)py * dst->stride;
		const u8 *c = cov + (usize)(py - box.y) * (usize)box.w;

		for (s32 px = a.x; px < a.x + a.w; px++) {
			u8 v = c[px - box.x];

			if (v)
				row[px] = stroke_blend(row[px], color, v);
		}
	}
}

bool stroke_text(struct gfx_surface *dst, struct gfx_rect clip, s32 x, s32 y, const char *s,
		 usize len, u32 scale, u32 color, u8 *scratch)
{
	if (scale == 0 || scale > STROKE_SCALE_MAX)
		return false;

	struct gfx_rect lim = gfx_rect_intersect(clip, gfx_surface_rect(dst));
	s32 cw = (s32)STROKE_CELL_W(scale), ch = (s32)STROKE_CELL_H(scale);

	for (usize i = 0; i < len; i++) {
		s64 cx = (s64)x + (s64)i * cw;

		if (cx >= (s64)lim.x + lim.w)
			break; /* this cell and every later one lie right of the area */
		if (cx + cw <= lim.x || s[i] == ' ')
			continue;
		struct gfx_rect cell = {(s32)cx, y, cw, ch};

		if (gfx_rect_empty(gfx_rect_intersect(cell, lim)))
			continue;
		(void)stroke_glyph(scratch, s[i], scale);
		put(dst, lim, scratch, cell, color);
	}
	return true;
}

const struct stroke_family stroke_wyrm_sans = {
    stroke_sans_start, stroke_sans_advance, stroke_sans_data, STROKE_WIDTH, 232, 4, false,
};

/* Wyrm Rounded: strokes 1.65 units wide (Bold 2.64), with round ends. */
const struct stroke_family stroke_wyrm_rounded = {
    stroke_rounded_start, stroke_rounded_advance, stroke_rounded_data, 165, 264, 5, true,
};

/* Wyrm Serif: strokes 1.25 units wide (Bold 2.0), serifs half that, flat ends. */
const struct stroke_family stroke_wyrm_serif = {
    stroke_serif_start, stroke_serif_advance, stroke_serif_data, 125, 200, 4, false,
};

/* Wyrm Simple: a light even stroke, 1.15 units wide (Bold 1.84), flat ends. */
const struct stroke_family stroke_wyrm_simple = {
    stroke_simple_start, stroke_simple_advance, stroke_simple_data, 115, 184, 3, false,
};

/* A glyph's advance in weight, in 1/256 pixel (a space keeps its width). */
static s64 prop_advance(const struct stroke_family *fam, u32 index, u32 scale, u32 weight)
{
	u32 tenths = fam->advance[index];

	if (weight == STROKE_BOLD && index != ' ' - STROKE_FIRST)
		tenths += 2u * fam->bold_bear;
	return (s64)tenths * scale * STROKE_UNIT_PX * F / 1000;
}

static bool prop_args_ok(const struct stroke_family *fam, u32 scale, u32 weight)
{
	return fam && scale >= 1 && scale <= STROKE_SCALE_MAX &&
	       (weight == STROKE_REGULAR || weight == STROKE_BOLD);
}

u32 stroke_prop_width(const struct stroke_family *fam, const char *s, usize len, u32 scale,
		      u32 weight)
{
	if (!prop_args_ok(fam, scale, weight))
		return 0;

	u64 pen = 0;

	for (usize i = 0; i < len; i++) {
		pen += (u64)prop_advance(fam, index_of(s[i]), scale, weight);
		if (pen >= (u64)0xffffffffu * F)
			return 0xffffffffu;
	}
	return (u32)((pen + F - 1) / F);
}

bool stroke_prop_text(struct gfx_surface *dst, struct gfx_rect clip, s32 x, s32 y,
		      const struct stroke_family *fam, const char *s, usize len, u32 scale,
		      u32 weight, u32 color, u8 *scratch)
{
	if (!prop_args_ok(fam, scale, weight))
		return false;

	struct gfx_rect lim = gfx_rect_intersect(clip, gfx_surface_rect(dst));
	s32 ch = (s32)STROKE_CELL_H(scale);
	bool bold = weight == STROKE_BOLD;
	u32 width = bold ? fam->bold_width : fam->width;
	/* Bold glyphs sit bold_bear further in, for their wider strokes. */
	s64 shift = bold ? (s64)fam->bold_bear * scale * STROKE_UNIT_PX * F / 1000 : 0;
	s64 pen = (s64)x * F; /* the glyph's left edge, in 1/256 pixel */

	for (usize i = 0; i < len; pen += prop_advance(fam, index_of(s[i]), scale, weight), i++) {
		u32 k = index_of(s[i]);
		s64 adv = prop_advance(fam, k, scale, weight);
		/* Whole pixels from one left of the glyph to one right of it, so the smooth
		 * edges of ink near either side are kept. */
		s64 left = (pen >= 0 ? pen / F : -((-pen + F - 1) / F)) - 1;
		s64 frac = pen - (left + 1) * F;
		s32 bw = (s32)((frac + adv + F - 1) / F) + 2;

		if (left >= (s64)lim.x + lim.w)
			break; /* this glyph and every later one lie right of the area */
		if (left + bw <= lim.x || s[i] == ' ')
			continue;
		struct gfx_rect box = {(s32)left, y, bw, ch};

		if (gfx_rect_empty(gfx_rect_intersect(box, lim)))
			continue;
		glyph_cov(scratch, bw, ch, fam->data + fam->start[k], frac + F + shift, scale,
			  width, fam->round_ends);
		put(dst, lim, scratch, box, color);
	}
	return true;
}
