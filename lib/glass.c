/*
 * Project: Wyrm OS
 * Date: 2026-12-24
 * Authors: kwan, oda, sokpheng001
 *
 * Glass: the three-pass box blur and see-through panels of include/lib/glass.h.
 */

#include "lib/glass.h"

/* The looks (docs/DESIGN.md, Glass). Strengths out of GLASS_ALPHA_ONE: the tint's at the
 * clearest (26 is about 10 %, 36 about 14 %), rising by TINT_SPAN when frosted, so the
 * default clearness gives 67 (about 26 %) and 77 (about 30 %). */
#define TINT_SPAN    204u
#define LIGHT_TINT   0xffffffu
#define LIGHT_TINT_A 26u
#define LIGHT_EDGE_A 115u /* about 45 % */
#define LIGHT_HIGH_A 153u /* about 60 % */
#define DARK_TINT    0x1b2433u
#define DARK_TINT_A  36u
#define DARK_EDGE_A  51u /* about 20 % */
#define DARK_HIGH_A  64u /* about 25 % */
#define GLASS_BRIGHT 0xffffffu
#define BLUR_PASSES  3

u32 glass_mix(u32 a, u32 b, u32 alpha)
{
	if (alpha > GLASS_ALPHA_ONE)
		alpha = GLASS_ALPHA_ONE;

	u32 out = 0;

	for (u32 shift = 0; shift <= 16; shift += 8) {
		u32 ca = (a >> shift) & 0xffu, cb = (b >> shift) & 0xffu;
		u32 c = (ca * (GLASS_ALPHA_ONE - alpha) + cb * alpha + GLASS_ALPHA_ONE / 2) /
			GLASS_ALPHA_ONE;

		out |= c << shift;
	}
	return out;
}

/* One box pass over the n pixels of in into out: each output is the rounded mean of the
 * 2r + 1 pixels around it, with the edge pixels repeated past the ends. */
static void box_pass(const u32 *in, u32 *out, u32 n, u32 r)
{
	u32 d = 2 * r + 1;
	u32 sum[3] = {0, 0, 0};

	/* The window around pixel 0: positions -r..r, clamped. */
	for (s64 j = -(s64)r; j <= (s64)r; j++) {
		u32 p = in[j < 0 ? 0 : (u64)j >= n ? n - 1 : (u32)j];

		sum[0] += p & 0xffu;
		sum[1] += (p >> 8) & 0xffu;
		sum[2] += (p >> 16) & 0xffu;
	}
	for (u32 i = 0; i < n; i++) {
		out[i] = ((sum[0] + d / 2) / d) | (((sum[1] + d / 2) / d) << 8) |
			 (((sum[2] + d / 2) / d) << 16);

		/* Slide: drop position i - r, take position i + r + 1. */
		u32 gone = in[i < r ? 0 : i - r];
		u64 next = (u64)i + r + 1;
		u32 come = in[next >= n ? n - 1 : (u32)next];

		sum[0] += (come & 0xffu) - (gone & 0xffu);
		sum[1] += ((come >> 8) & 0xffu) - ((gone >> 8) & 0xffu);
		sum[2] += ((come >> 16) & 0xffu) - ((gone >> 16) & 0xffu);
	}
}

/* Blur one line of n pixels, step pixels apart, starting at line. */
static void blur_line(u32 *line, usize step, u32 n, u32 r, u32 *a, u32 *b)
{
	for (u32 i = 0; i < n; i++)
		a[i] = line[i * step] & 0xffffffu;
	box_pass(a, b, n, r);
	box_pass(b, a, n, r);
	box_pass(a, b, n, r);
	for (u32 i = 0; i < n; i++)
		line[i * step] = b[i];
}

bool glass_blur(struct gfx_surface *s, u32 radius, u32 *work, usize work_len)
{
	if (!s || !s->pixels || s->width == 0 || s->height == 0 || s->stride < s->width ||
	    radius > GLASS_BLUR_MAX || !work || work_len < GLASS_BLUR_WORK(s->width, s->height))
		return false;
	if (radius == 0)
		return true;

	u32 longest = s->width > s->height ? s->width : s->height;
	u32 *a = work, *b = work + longest;

	_Static_assert(BLUR_PASSES == 3, "blur_line runs three passes");
	for (u32 y = 0; y < s->height; y++)
		blur_line(s->pixels + (usize)y * s->stride, 1, s->width, radius, a, b);
	for (u32 x = 0; x < s->width; x++)
		blur_line(s->pixels + x, s->stride, s->height, radius, a, b);
	return true;
}

/* radius, but no more than half the frame's width or height (and not below 0). */
static s32 corner(struct gfx_rect frame, s32 radius)
{
	s32 r = radius;

	if (r > frame.w / 2)
		r = frame.w / 2;
	if (r > frame.h / 2)
		r = frame.h / 2;
	return r < 0 ? 0 : r;
}

bool glass_holds(struct gfx_rect frame, s32 radius, s32 x, s32 y)
{
	if (gfx_rect_empty(frame) || x < frame.x || y < frame.y ||
	    (s64)x >= (s64)frame.x + frame.w || (s64)y >= (s64)frame.y + frame.h)
		return false;

	s32 r = corner(frame, radius);
	s64 left = (s64)frame.x + r, right = (s64)frame.x + frame.w - r;
	s64 top = (s64)frame.y + r, bottom = (s64)frame.y + frame.h - r;
	s64 cx = x < left ? left : x >= right ? right : x;
	s64 cy = y < top ? top : y >= bottom ? bottom : y;

	if (cx == x || cy == y)
		return true; /* not in a corner square */
	/* Pixel centre against the circle, in half pixels. */
	s64 dx = 2 * (s64)x + 1 - 2 * cx, dy = 2 * (s64)y + 1 - 2 * cy;

	return dx * dx + dy * dy <= 4 * (s64)r * r;
}

/* Pixels from the frame's left (and right) edge to its rounded outline, on row y. */
static s32 inset(struct gfx_rect frame, s32 radius, s32 y)
{
	s32 r = corner(frame, radius), i = 0;

	while (i < r && !glass_holds(frame, radius, frame.x + i, y))
		i++;
	return i;
}

void glass_panel(struct gfx_surface *dst, struct gfx_rect clip, struct gfx_rect frame, s32 radius,
		 const struct gfx_surface *blurred, const struct glass_look *look)
{
	if (!dst || !dst->pixels || !blurred || !blurred->pixels || !look)
		return;

	struct gfx_rect area = gfx_rect_intersect(frame, clip);

	area = gfx_rect_intersect(area, gfx_surface_rect(dst));
	area = gfx_rect_intersect(area, gfx_surface_rect(blurred));
	if (gfx_rect_empty(area))
		return;

	/* The edge is the ring between the outline and the same outline one pixel in. */
	struct gfx_rect inner = {frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2};
	s32 inner_r = corner(frame, radius) - 1;

	for (s32 y = area.y; y < area.y + area.h; y++) {
		s32 in = inset(frame, radius, y);
		s32 in2 = gfx_rect_empty(inner) || y < inner.y || y >= inner.y + inner.h
			      ? -1
			      : inset(inner, inner_r, y);
		s32 x0 = area.x > frame.x + in ? area.x : frame.x + in;
		s32 x1 = frame.x + frame.w - in;

		if (x1 > area.x + area.w)
			x1 = area.x + area.w;

		u32 *row = dst->pixels + (usize)y * dst->stride;
		const u32 *under = blurred->pixels + (usize)y * blurred->stride;

		for (s32 x = x0; x < x1; x++) {
			u32 c = glass_mix(under[x], look->tint, look->tint_alpha);
			bool on_edge = in2 < 0 || x < inner.x + in2 || x >= inner.x + inner.w - in2;

			if (on_edge)
				c = glass_mix(c, look->edge, look->edge_alpha);
			else if (y == inner.y)
				c = glass_mix(c, look->highlight, look->highlight_alpha);
			row[x] = c;
		}
	}
}

void glass_look_for(bool dark, u32 clear, struct glass_look *out)
{
	if (!out)
		return;
	if (clear > GLASS_CLEAR_MAX)
		clear = GLASS_CLEAR_MAX;

	u32 frost = ((GLASS_CLEAR_MAX - clear) * TINT_SPAN + GLASS_CLEAR_MAX / 2) / GLASS_CLEAR_MAX;

	out->tint = dark ? DARK_TINT : LIGHT_TINT;
	out->tint_alpha = (dark ? DARK_TINT_A : LIGHT_TINT_A) + frost;
	out->edge = GLASS_BRIGHT;
	out->edge_alpha = dark ? DARK_EDGE_A : LIGHT_EDGE_A;
	out->highlight = GLASS_BRIGHT;
	out->highlight_alpha = dark ? DARK_HIGH_A : LIGHT_HIGH_A;
}
