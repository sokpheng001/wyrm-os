/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * Drawing the stroke font. Each stroke segment is a line of the stroke's width; a pixel
 * is covered by how far its centre lies inside it, measured as a distance (a smooth edge
 * one pixel wide, the coverage-by-distance method of Gupta and Sproull, "Filtering Edges
 * for Gray-Scale Displays", SIGGRAPH 1981). Inside a stroke the joins are round; the two
 * free ends of a stroke are cut flat, as Wyrm Sans is. A glyph's coverage is the most any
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

/* A design point (tenths of a unit) in the cell, in 1/256 pixel. */
static s64 to_x(u8 v, u32 scale)
{
	return ((s64)v * scale * STROKE_UNIT_PX * F) / 1000 + (s64)STROKE_LEFT * scale * F / 10;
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

bool stroke_glyph(u8 *cov, char c, u32 scale)
{
	if (scale == 0 || scale > STROKE_SCALE_MAX)
		return false;

	s32 cw = (s32)STROKE_CELL_W(scale), ch = (s32)STROKE_CELL_H(scale);
	unsigned char u = (unsigned char)c;

	if (u < STROKE_FIRST || u > STROKE_LAST)
		u = '?';
	for (s32 i = 0; i < cw * ch; i++)
		cov[i] = 0;

	s64 hw = (s64)scale * STROKE_WIDTH * STROKE_UNIT_PX * F / 20000;
	const u8 *p = stroke_font_data + stroke_font_start[u - STROKE_FIRST];

	while (*p != STROKE_END_GLYPH) {
		/* One stroke: its points up to STROKE_END_LINE. */
		const u8 *first = p;
		usize n = 0;

		while (p[2 * n] != STROKE_END_LINE)
			n++;
		bool closed = n > 2 && first[0] == first[2 * n - 2] && first[1] == first[2 * n - 1];

		for (usize i = 0; i + 1 < n; i++) {
			struct seg g = {to_x(first[2 * i], scale),
					to_y(first[2 * i + 1], scale),
					to_x(first[2 * i + 2], scale),
					to_y(first[2 * i + 3], scale),
					i == 0 && !closed,
					i + 2 == n && !closed};

			cover(cov, cw, ch, &g, hw);
		}
		p = first + 2 * n + 1;
	}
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
		struct gfx_rect cell = {0, 0, cw, ch};

		if (cx + cw <= lim.x || cx < -(s64)GFX_COORD_MAX * 2)
			continue;
		cell.x = (s32)cx;
		cell.y = y;
		struct gfx_rect a = gfx_rect_intersect(cell, lim);

		if (gfx_rect_empty(a) || s[i] == ' ')
			continue;
		(void)stroke_glyph(scratch, s[i], scale);
		for (s32 py = a.y; py < a.y + a.h; py++) {
			u32 *row = dst->pixels + (usize)py * dst->stride;
			const u8 *c = scratch + (usize)(py - y) * (usize)cw;

			for (s32 px = a.x; px < a.x + a.w; px++) {
				u8 v = c[px - cell.x];

				if (v)
					row[px] = stroke_blend(row[px], color, v);
			}
		}
	}
	return true;
}
