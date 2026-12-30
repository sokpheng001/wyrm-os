/*
 * Project: Wyrm OS
 * Date: 2026-12-30
 * Authors: kwan, oda, sokpheng001
 *
 * Scaling a picture to cover the screen (include/lib/photo.h), in 16.16 fixed point:
 * no floating point, as in the rest of the system.
 */

#include "lib/photo.h"

#define ONE  0x10000ll /* 1.0 in 16.16 */
#define HALF 0x8000ll

/* Where dst's pixel i (of n) samples the source (of size s, cut from off, step apart),
 * as a whole pixel and the 16.16 fraction toward the next, kept inside the source. */
static void place(s64 off, s64 step, u32 i, u32 s, u32 *at, u32 *frac)
{
	s64 c = off + step * i + step / 2 - HALF; /* the centre of pixel i, in source pixels */

	if (c < 0)
		c = 0;
	if (c > ((s64)s - 1) * ONE)
		c = ((s64)s - 1) * ONE;
	*at = (u32)(c >> 16);
	*frac = (u32)(c & (ONE - 1));
	if (*at + 1 >= s)
		*frac = 0; /* the last pixel has no next one */
}

/* a and b mixed, f/65536 of the way to b, per channel. */
static u32 mix(u32 a, u32 b, u32 f)
{
	u32 out = 0;

	for (int k = 0; k < 24; k += 8) {
		u32 x = a >> k & 0xffu, y = b >> k & 0xffu;

		out |= ((x * (u32)(ONE - f) + y * f + (u32)HALF) >> 16) << k;
	}
	return out;
}

void photo_cover(const u32 *src, u32 sw, u32 sh, u32 *dst, u32 dw, u32 dh)
{
	/* Source pixels per screen pixel: the smaller ratio covers both sides. With sides
	 * of at most PHOTO_MAX_SIDE it is never 0, and the cut (ox, oy) never negative. */
	s64 sx = ((s64)sw << 16) / dw, sy = ((s64)sh << 16) / dh;
	s64 step = sx < sy ? sx : sy;
	s64 ox = (((s64)sw << 16) - step * dw) / 2, oy = (((s64)sh << 16) - step * dh) / 2;
	for (u32 y = 0; y < dh; y++) {
		u32 ry, fy;

		place(oy, step, y, sh, &ry, &fy);
		const u32 *r0 = src + (usize)ry * sw, *r1 = fy ? r0 + sw : r0;

		for (u32 x = 0; x < dw; x++) {
			u32 rx, fx;

			place(ox, step, x, sw, &rx, &fx);
			u32 x1 = fx ? rx + 1 : rx;

			dst[(usize)y * dw + x] =
			    mix(mix(r0[rx], r0[x1], fx), mix(r1[rx], r1[x1], fx), fy);
		}
	}
}
