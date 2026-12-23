/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Filled outlines, anti-aliased (include/lib/outline.h), by signed area accumulation:
 * every edge, cut at each pixel row and column it crosses, adds to an accumulation row
 * the signed height it climbs in that pixel, split between the pixel (the part of the
 * pixel left of the edge does not get it) and the pixel to its right; a running sum
 * along the row then gives each pixel the share of it inside the shape, exactly for
 * straight edges. The same idea as R. Levien's font-rs renderer (2016, described in
 * "Inside the fastest font renderer in the world"); written here from the geometry,
 * in fixed point. Curves are cut into straight pieces, more for bigger bends.
 */

#include "lib/outline.h"

struct raster {
	s32 *acc;
	u32 w, h;
	s32 stride; /* w + 2: a column for edges right of the map, one spare */
};

/* a * b / c for c > 0, rounded down, in 64 bits. */
static s64 muldiv(s64 a, s64 b, s64 c)
{
	s64 p = a * b;

	return p >= 0 ? p / c : -((-p + c - 1) / c);
}

static s32 clamp(s32 v, s32 lo, s32 hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* One piece of edge inside pixel row r and column c (x in 1/256, relative to the map):
 * climbing d (1/256 px, signed) at mean x m in the cell. */
static void cell(struct raster *R, s32 r, s32 c, s32 d, s32 m)
{
	s32 *row = R->acc + r * R->stride;

	m = clamp(m, 0, OUTLINE_SUB);
	row[c] += d * (OUTLINE_SUB - m);
	row[c + 1] += d * m;
}

/* The part of an edge inside one pixel row: x from xa to xb (1/256, clamped to the map),
 * climbing d over that row, cut at every pixel column. */
static void row_piece(struct raster *R, s32 r, s32 xa, s32 xb, s32 d)
{
	s32 xmax = (s32)R->w * OUTLINE_SUB;

	xa = clamp(xa, 0, xmax);
	xb = clamp(xb, 0, xmax);
	s32 ca = xa / OUTLINE_SUB, cb = xb / OUTLINE_SUB;

	if (ca == cb || xa == xb) {
		s32 c = (xa < xb ? xa : xb) / OUTLINE_SUB;

		cell(R, r, c, d, (xa + xb) / 2 - c * OUTLINE_SUB);
		return;
	}
	/* Several columns: share d out by the x distance in each. */
	s32 step = xa < xb ? 1 : -1, dx = xb - xa, done = 0, x = xa;

	for (s32 c = ca;; c += step) {
		s32 edge = step > 0 ? (c + 1) * OUTLINE_SUB : c * OUTLINE_SUB;
		bool last = c == cb;
		s32 x2 = last ? xb : edge;
		s32 part = last ? d - done : (s32)muldiv(d, x2 - xa, dx) - done;

		cell(R, r, c, part, (x + x2) / 2 - c * OUTLINE_SUB);
		done += part;
		if (last)
			break;
		x = x2;
	}
}

/* A straight edge from (x0, y0) to (x1, y1), 1/256 pixel, y down. */
static void line(struct raster *R, s32 x0, s32 y0, s32 x1, s32 y1)
{
	if (y0 == y1)
		return; /* flat edges climb nothing */
	s32 ymax = (s32)R->h * OUTLINE_SUB;
	s32 lo = y0 < y1 ? y0 : y1, hi = y0 < y1 ? y1 : y0;

	if (hi <= 0 || lo >= ymax)
		return;
	s32 sign = y1 > y0 ? 1 : -1;
	s32 from = clamp(lo, 0, ymax), to = clamp(hi, 0, ymax);

	for (s32 r = from / OUTLINE_SUB; r * OUTLINE_SUB < to; r++) {
		s32 ya = clamp(r * OUTLINE_SUB, from, to),
		    yb = clamp((r + 1) * OUTLINE_SUB, from, to);

		if (ya == yb)
			continue;
		s32 xa = x0 + (s32)muldiv(x1 - x0, ya - y0, y1 - y0);
		s32 xb = x0 + (s32)muldiv(x1 - x0, yb - y0, y1 - y0);

		/* Walked downwards here; the sign says which way the edge really goes. */
		row_piece(R, r, xa, xb, sign * (yb - ya));
	}
}

/* A quadratic curve from p0 over control p1 to p2, as straight pieces. */
static void curve(struct raster *R, s32 x0, s32 y0, s32 x1, s32 y1, s32 x2, s32 y2)
{
	s64 ex = (s64)x0 - 2 * x1 + x2, ey = (s64)y0 - 2 * y1 + y2;
	u64 dev = (u64)(ex < 0 ? -ex : ex) + (u64)(ey < 0 ? -ey : ey);
	u32 n = 1;

	/* The pieces stay within about a tenth of a pixel of the curve: the error of n
	 * pieces is dev / (8 n^2). */
	while (n < OUTLINE_MAX_SPLIT && dev > (u64)n * n * 8 * (OUTLINE_SUB / 10))
		n++;
	s32 px = x0, py = y0;

	for (u32 k = 1; k <= n; k++) {
		s64 a = (s64)(n - k) * (n - k), b = 2 * (s64)k * (n - k), c = (s64)k * k,
		    nn = (s64)n * n;
		s32 qx = (s32)muldiv(a * x0 + b * x1 + c * x2, 1, nn);
		s32 qy = (s32)muldiv(a * y0 + b * y1 + c * y2, 1, nn);

		line(R, px, py, qx, qy);
		px = qx;
		py = qy;
	}
}

bool outline_fill(const struct ttf_outline *o, u32 units_per_em, u32 size, s32 ox, s32 oy,
		  u8 *alpha, s32 *acc, u32 w, u32 h)
{
	if (!o || !alpha || !acc || w == 0 || h == 0 || size == 0 || size > OUTLINE_MAX_SIZE ||
	    units_per_em < 16 || units_per_em > 16384 || w > 4096 || h > 4096 ||
	    o->npoints > TTF_MAX_POINTS || o->ncontours > TTF_MAX_CONTOURS ||
	    ox < -OUTLINE_MAX_ORIGIN || ox > OUTLINE_MAX_ORIGIN || oy < -OUTLINE_MAX_ORIGIN ||
	    oy > OUTLINE_MAX_ORIGIN)
		return false;
	for (u32 k = 0, s = 0; k < o->ncontours; s = o->end[k++] + 1u)
		if (o->end[k] >= o->npoints || o->end[k] < s || !o->pt[s].on)
			return false;
	struct raster R = {acc, w, h, (s32)w + 2};

	for (u32 i = 0; i < (w + 2) * h; i++)
		acc[i] = 0;
	/* Font units to 1/256 pixel: x right, y down from the origin. Fits 32 bits: 32767
	 * units at 512 pixels per em of 16 units is 2^28 at most. */
	s64 scale = (s64)size * OUTLINE_SUB;

#define PX(p) (ox + (s32)muldiv((p).x, scale, units_per_em))
#define PY(p) (oy - (s32)muldiv((p).y, scale, units_per_em))
	for (u32 k = 0, s = 0; k < o->ncontours; s = o->end[k++] + 1u) {
		u32 e = o->end[k];
		s32 sx = PX(o->pt[s]), sy = PY(o->pt[s]), cx = sx, cy = sy;

		for (u32 i = s + 1; i <= e + 1; i++) {
			/* Past the last point the contour closes on its first. */
			const struct ttf_point *p = &o->pt[i <= e ? i : s];

			if (p->on) {
				s32 nx = PX(*p), ny = PY(*p);

				line(&R, cx, cy, nx, ny);
				cx = nx;
				cy = ny;
				continue;
			}
			const struct ttf_point *q = &o->pt[i + 1 <= e ? i + 1 : s];

			if (!q->on)
				return false; /* two control points in a row: not our form */
			s32 nx = PX(*q), ny = PY(*q);

			curve(&R, cx, cy, PX(*p), PY(*p), nx, ny);
			cx = nx;
			cy = ny;
			i++;
		}
	}
#undef PX
#undef PY
	/* Running sums along each row: the share of each pixel inside, either winding. */
	for (u32 y = 0; y < h; y++) {
		s32 sum = 0;
		const s32 *row = acc + y * R.stride;

		for (u32 x = 0; x < w; x++) {
			sum += row[x];
			s32 a = sum < 0 ? -sum : sum;

			if (a > OUTLINE_SUB * OUTLINE_SUB)
				a = OUTLINE_SUB * OUTLINE_SUB;
			alpha[y * w + x] = (u8)((a * 255 + OUTLINE_SUB * OUTLINE_SUB / 2) /
						(OUTLINE_SUB * OUTLINE_SUB));
		}
	}
	return true;
}
