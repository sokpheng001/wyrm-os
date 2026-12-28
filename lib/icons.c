/*
 * Project: Wyrm OS
 * Date: 2026-12-28
 * Authors: kwan, oda, sokpheng001
 *
 * The icons (include/lib/icons.h). Each icon is described once on a canvas of
 * CANVAS x CANVAS units: the rounded square, a top and a bottom colour, and its symbol as
 * a few filled shapes (rounded rectangles and thick strokes with round ends). A pixel is
 * the average of 4 x 4 samples, each one either the picture under the icon (outside the
 * rounded square), white (on the symbol), or the body's colour at its height (the fade,
 * lightened along the top edge). The shapes are our own, drawn for Wyrm OS.
 */

#include "lib/icons.h"

#define CANVAS	 1024
#define SUB	 4 /* samples across a pixel, and down */
#define SAMPLES	 (SUB * SUB)
#define CORNER	 230 /* the square's corner radius, in canvas units */
#define EDGE_MIX 96  /* the top edge: white over the body, of 256 */
#define WHITE	 0xffffffu

/*
 * A filled shape of a symbol, in canvas units. The symbol is every shape but the holes,
 * less the holes.
 */
enum { RECT, STROKE, TRI, DISC, HOLE };

struct shape {
	u8 kind;
	/* RECT: the corners (x1, y1 not included); STROKE: the ends; TRI: two corners (the
	 * third is x2, y2); DISC, HOLE: the centre (x0, y0). */
	s16 x0, y0, x1, y1;
	s16 r; /* RECT: the corner radius; STROKE: half its width; DISC, HOLE: the radius */
	s16 x2, y2;
};

#define MAX_SHAPES 10u

struct icon {
	u32 top, bottom; /* the body's colours at the top and the bottom */
	u32 shapes;
	struct shape shape[MAX_SHAPES];
};

static const struct icon icons[ICON_COUNT] = {
    /* Files: a folder, its tab on the left above the body. */
    [ICON_FILES] = {0x6cc4ffu,
		    0x2378e8u,
		    2,
		    {{RECT, 200, 290, 500, 420, 40, 0, 0}, {RECT, 200, 360, 824, 750, 56, 0, 0}}},
    /* Terminal: a prompt, a chevron and the cursor's bar. */
    [ICON_TERMINAL] = {0x5b6478u,
		       0x1e2330u,
		       3,
		       {{STROKE, 300, 380, 460, 512, 54, 0, 0},
			{STROKE, 460, 512, 300, 644, 54, 0, 0},
			{RECT, 540, 596, 740, 686, 36, 0, 0}}},
    /* Text editor: four lines of text, the last one shorter. */
    [ICON_TEXT] = {0x62d9c4u,
		   0x1f9e8au,
		   4,
		   {{RECT, 250, 300, 774, 364, 32, 0, 0},
		    {RECT, 250, 420, 774, 484, 32, 0, 0},
		    {RECT, 250, 540, 774, 604, 32, 0, 0},
		    {RECT, 250, 660, 620, 724, 32, 0, 0}}},
    /* Notes: a pencil from its tip at the bottom left, a small gap behind the tip. */
    [ICON_NOTES] = {0xffd166u,
		    0xf29e2eu,
		    3,
		    {{TRI, 280, 744, 430, 694, 0, 330, 594},
		     {TRI, 348, 576, 448, 676, 0, 770, 354},
		     {TRI, 348, 576, 770, 354, 0, 670, 254}}},
    /* Ask the AI: a sparkle, a large four-pointed star and a small one (two diamonds
     * each, made of two triangles). */
    [ICON_ASK] = {0xb388ffu,
		  0x6a3de8u,
		  8,
		  {{TRI, 480, 284, 562, 544, 0, 398, 544},
		   {TRI, 480, 804, 398, 544, 0, 562, 544},
		   {TRI, 220, 544, 480, 462, 0, 480, 626},
		   {TRI, 740, 544, 480, 626, 0, 480, 462},
		   {TRI, 730, 190, 764, 290, 0, 696, 290},
		   {TRI, 730, 390, 696, 290, 0, 764, 290},
		   {TRI, 630, 290, 730, 256, 0, 730, 324},
		   {TRI, 830, 290, 730, 324, 0, 730, 256}}},
    /* Settings: a gear, a disc with eight teeth (at every 45 degrees, 200 to 300 units out)
     * and a hole in the middle. */
    [ICON_SETTINGS] = {0xa0aab8u,
		       0x5c6675u,
		       10,
		       {{DISC, 512, 512, 0, 0, 230, 0, 0},
			{STROKE, 712, 512, 812, 512, 58, 0, 0},
			{STROKE, 653, 653, 724, 724, 58, 0, 0},
			{STROKE, 512, 712, 512, 812, 58, 0, 0},
			{STROKE, 371, 653, 300, 724, 58, 0, 0},
			{STROKE, 312, 512, 212, 512, 58, 0, 0},
			{STROKE, 371, 371, 300, 300, 58, 0, 0},
			{STROKE, 512, 312, 512, 212, 58, 0, 0},
			{STROKE, 653, 371, 724, 300, 58, 0, 0},
			{HOLE, 512, 512, 0, 0, 95, 0, 0}}},
};

/* True if u, v lies in the rectangle x0..x1, y0..y1 with its corners rounded by r. */
static bool in_round(s32 u, s32 v, s32 x0, s32 y0, s32 x1, s32 y1, s32 r)
{
	if (u < x0 || v < y0 || u >= x1 || v >= y1)
		return false;
	s32 dx = u < x0 + r ? x0 + r - u : u >= x1 - r ? u - (x1 - r - 1) : 0;
	s32 dy = v < y0 + r ? y0 + r - v : v >= y1 - r ? v - (y1 - r - 1) : 0;

	return (s64)dx * dx + (s64)dy * dy <= (s64)r * r;
}

/* True if u, v lies within r of the segment x0, y0 to x1, y1 (a stroke with round ends). */
static bool in_stroke(s32 u, s32 v, const struct shape *s)
{
	s64 ax = s->x1 - s->x0, ay = s->y1 - s->y0;
	s64 px = u - s->x0, py = v - s->y0;
	s64 along = px * ax + py * ay, len2 = ax * ax + ay * ay, r2 = (s64)s->r * s->r;

	if (along <= 0 || len2 == 0)
		return px * px + py * py <= r2;
	if (along >= len2) {
		s64 qx = u - s->x1, qy = v - s->y1;

		return qx * qx + qy * qy <= r2;
	}
	/* Across the segment: (p x a)^2 / |a|^2 <= r^2, kept in integers. */
	s64 cross = px * ay - py * ax;

	return cross * cross <= r2 * len2;
}

/* (b - a) x (p - a): which side of the line a to b the point p lies on. */
static s64 side(s32 ax, s32 ay, s32 bx, s32 by, s32 px, s32 py)
{
	return (s64)(bx - ax) * (py - ay) - (s64)(by - ay) * (px - ax);
}

/* True if u, v lies in the triangle (on the same side of all three edges, or on one). */
static bool in_tri(s32 u, s32 v, const struct shape *s)
{
	s64 a = side(s->x0, s->y0, s->x1, s->y1, u, v);
	s64 b = side(s->x1, s->y1, s->x2, s->y2, u, v);
	s64 c = side(s->x2, s->y2, s->x0, s->y0, u, v);

	return (a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0);
}

static bool in_disc(s32 u, s32 v, const struct shape *s)
{
	s64 dx = u - s->x0, dy = v - s->y0;

	return dx * dx + dy * dy <= (s64)s->r * s->r;
}

static bool in_shape(s32 u, s32 v, const struct shape *s)
{
	switch (s->kind) {
	case RECT:
		return in_round(u, v, s->x0, s->y0, s->x1, s->y1, s->r);
	case STROKE:
		return in_stroke(u, v, s);
	case TRI:
		return in_tri(u, v, s);
	default: /* DISC, HOLE */
		return in_disc(u, v, s);
	}
}

static bool on_symbol(const struct icon *ic, s32 u, s32 v)
{
	bool on = false;

	for (u32 i = 0; i < ic->shapes; i++) {
		const struct shape *s = &ic->shape[i];

		if (s->kind == HOLE) {
			if (in_shape(u, v, s))
				return false;
		} else if (!on) {
			on = in_shape(u, v, s);
		}
	}
	return on;
}

/* Channel by channel, a + (b - a) * k / n, rounded down. */
static u32 between(u32 a, u32 b, u32 k, u32 n)
{
	u32 out = 0;

	for (u32 sh = 0; sh < 24; sh += 8) {
		s32 ca = (s32)(a >> sh & 0xff), cb = (s32)(b >> sh & 0xff);

		out |= (u32)(ca + (cb - ca) * (s32)k / (s32)n) << sh;
	}
	return out;
}

bool icon_draw(struct gfx_surface *s, struct gfx_rect clip, s32 x, s32 y, u32 size, u32 which)
{
	if (which >= ICON_COUNT || size < ICON_SIZE_MIN || size > ICON_SIZE_MAX || !s || !s->pixels)
		return false;
	const struct icon *ic = &icons[which];
	struct gfx_rect box = {x, y, (s32)size, (s32)size};
	struct gfx_rect r = gfx_rect_intersect(gfx_rect_intersect(clip, gfx_surface_rect(s)), box);
	/* The light top edge: about one and a half pixels of the body. */
	s32 edge = 3 * CANVAS / (2 * (s32)size);

	for (s32 py = r.y; py < r.y + r.h; py++) {
		for (s32 px = r.x; px < r.x + r.w; px++) {
			u32 *dst = &s->pixels[(usize)py * s->stride + (usize)px];
			u32 sum[3] = {0, 0, 0};

			for (s32 j = 0; j < SUB; j++) {
				/* The sample's centre in canvas units. */
				s32 v = (s32)(((s64)(py - y) * 2 * SUB + 2 * j + 1) * CANVAS /
					      (2 * SUB * (s64)size));

				for (s32 i = 0; i < SUB; i++) {
					s32 u = (s32)(((s64)(px - x) * 2 * SUB + 2 * i + 1) *
						      CANVAS / (2 * SUB * (s64)size));
					u32 c = *dst;

					if (in_round(u, v, 0, 0, CANVAS, CANVAS, CORNER)) {
						if (on_symbol(ic, u, v)) {
							c = WHITE;
						} else {
							c = between(ic->top, ic->bottom, (u32)v,
								    CANVAS - 1);
							if (v < edge)
								c = between(c, WHITE, EDGE_MIX,
									    256);
						}
					}
					sum[0] += c & 0xff;
					sum[1] += c >> 8 & 0xff;
					sum[2] += c >> 16 & 0xff;
				}
			}
			*dst = (sum[0] + SAMPLES / 2) / SAMPLES |
			       ((sum[1] + SAMPLES / 2) / SAMPLES) << 8 |
			       ((sum[2] + SAMPLES / 2) / SAMPLES) << 16;
		}
	}
	return true;
}
