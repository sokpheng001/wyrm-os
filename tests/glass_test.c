/*
 * Project: Wyrm OS
 * Date: 2026-12-24
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for glass (lib/glass.c), run by tests/glass_test.sh: the blur must match a
 * slow reference that sums every box window directly, keep flat pictures flat, keep the
 * channels apart, spread a dot as a Gaussian of variance radius * (radius + 1) on each
 * axis and keep its total; panels must match a per-pixel model (tint, edge ring, top
 * highlight, rounded corners) and touch nothing outside the frame, clip, surface or
 * blurred picture; bad calls are refused. Usage: glass_test [picture.ppm] (the optional
 * file gets a picture of light and dark panels over a blurred pattern, to look at).
 */

#include "lib/glass.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W     160
#define H     120
#define GUARD 0x00abcdefu

static int failures;
static u32 pix[W * H], ref[W * H], work[GLASS_BLUR_WORK(W, H)];

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("glass_test: %s\n", what);
		failures++;
	}
}

/* A pattern with sharp edges in every channel. */
static void pattern(u32 *p, u32 seed)
{
	for (u32 y = 0; y < H; y++)
		for (u32 x = 0; x < W; x++) {
			u32 r = ((x / 9 + y / 7 + seed) & 1) ? 0xf0 : 0x10;
			u32 g = (x * 255) / (W - 1);
			u32 b = ((x - W / 2) * (x - W / 2) + (y - H / 2) * (y - H / 2) < 900)
				    ? 0xff
				    : 0x20;

			p[y * W + x] = (r << 16) | (g << 8) | b;
		}
}

/* The reference: one box pass along a line by summing each window anew. */
static void slow_pass(const u32 *in, u32 *out, u32 n, usize step, u32 r)
{
	static u32 tmp[W > H ? W : H];
	u32 d = 2 * r + 1;

	for (u32 i = 0; i < n; i++) {
		u32 s[3] = {0, 0, 0};

		for (long j = (long)i - (long)r; j <= (long)i + (long)r; j++) {
			long k = j < 0 ? 0 : j >= (long)n ? (long)n - 1 : j;
			u32 p = in[(usize)k * step];

			for (int c = 0; c < 3; c++)
				s[c] += (p >> (8 * c)) & 0xff;
		}
		tmp[i] = 0;
		for (int c = 0; c < 3; c++)
			tmp[i] |= ((s[c] + d / 2) / d) << (8 * c);
	}
	for (u32 i = 0; i < n; i++)
		out[i * step] = tmp[i];
}

static void slow_blur(u32 *p, u32 r)
{
	for (int pass = 0; pass < 3; pass++)
		for (u32 y = 0; y < H; y++)
			slow_pass(p + y * W, p + y * W, W, 1, r);
	for (int pass = 0; pass < 3; pass++)
		for (u32 x = 0; x < W; x++)
			slow_pass(p + x, p + x, H, W, r);
}

static struct gfx_surface surf(u32 *p)
{
	return (struct gfx_surface){p, W, H, W};
}

static void test_blur_reference(void)
{
	static const u32 radii[] = {1, 2, 3, 5, 8, 13, 24, 64};

	for (usize i = 0; i < sizeof(radii) / sizeof(radii[0]); i++) {
		struct gfx_surface s = surf(pix);

		pattern(pix, (u32)i);
		pattern(ref, (u32)i);
		check(glass_blur(&s, radii[i], work, sizeof(work) / sizeof(work[0])),
		      "blur refused");
		slow_blur(ref, radii[i]);
		check(memcmp(pix, ref, sizeof(pix)) == 0, "blur differs from the reference");
	}

	/* A wider stride: pixels past the width are not touched. */
	static u32 wide[(W + 7) * H];
	for (usize i = 0; i < sizeof(wide) / sizeof(wide[0]); i++)
		wide[i] = GUARD;
	pattern(ref, 3);
	for (u32 y = 0; y < H; y++)
		memcpy(wide + y * (W + 7), ref + y * W, W * sizeof(u32));
	struct gfx_surface ws = {wide, W, H, W + 7};
	check(glass_blur(&ws, 4, work, sizeof(work) / sizeof(work[0])), "wide blur refused");
	slow_blur(ref, 4);
	bool same = true, guard = true;
	for (u32 y = 0; y < H; y++) {
		same &= memcmp(wide + y * (W + 7), ref + y * W, W * sizeof(u32)) == 0;
		for (u32 x = W; x < W + 7; x++)
			guard &= wide[y * (W + 7) + x] == GUARD;
	}
	check(same, "wide blur differs");
	check(guard, "wide blur wrote past the width");
}

static void test_blur_shape(void)
{
	struct gfx_surface s = surf(pix);

	/* Flat stays flat, edges included. */
	for (u32 i = 0; i < W * H; i++)
		pix[i] = 0x00336699u;
	check(glass_blur(&s, 20, work, sizeof(work) / sizeof(work[0])), "flat refused");
	bool flat = true;
	for (u32 i = 0; i < W * H; i++)
		flat &= pix[i] == 0x00336699u;
	check(flat, "a flat picture changed");

	/* A red dot: green and blue stay 0; symmetric; total kept; variance r(r+1). */
	const u32 r = 6;
	memset(pix, 0, sizeof(pix));
	/* A 4x4 block of red (centred on W/2 - 0.5, H/2 - 0.5), bright enough that
	 * rounding matters little. */
	for (u32 y = H / 2 - 2; y < H / 2 + 2; y++)
		for (u32 x = W / 2 - 2; x < W / 2 + 2; x++)
			pix[y * W + x] = 0x00ff0000u;
	check(glass_blur(&s, r, work, sizeof(work) / sizeof(work[0])), "dot refused");
	double total = 0, mx = 0, my = 0;
	bool apart = true, mirror = true;
	for (u32 y = 0; y < H; y++)
		for (u32 x = 0; x < W; x++) {
			u32 p = pix[y * W + x];
			double v = (p >> 16) & 0xff;

			apart &= (p & 0xffffu) == 0;
			mirror &= p == pix[y * W + (W - 1 - x)] && p == pix[(H - 1 - y) * W + x];
			total += v;
			mx += v * x;
			my += v * y;
		}
	check(mirror, "the blur is not symmetric");
	check(apart, "the blur mixed channels");
	double want_total = 16.0 * 255;
	check(total > want_total * 0.97 && total < want_total * 1.03, "the blur lost brightness");
	mx /= total;
	my /= total;
	double vx = 0;
	for (u32 y = 0; y < H; y++)
		for (u32 x = 0; x < W; x++) {
			double v = (pix[y * W + x] >> 16) & 0xff;

			vx += v * (x - mx) * (x - mx);
		}
	vx /= total;
	/* The block itself has variance (16 - 1) / 12 on each axis. */
	double want_var = (double)r * (r + 1) + 15.0 / 12;
	check(vx > want_var * 0.95 && vx < want_var * 1.05,
	      "the blur is not close to the Gaussian");
	check(mx > W / 2 - 0.6 && mx < W / 2 - 0.4 && my > H / 2 - 0.6 && my < H / 2 - 0.4,
	      "the blur moved the dot");

	/* Peak at the centre, falling away along the row. */
	bool falls = true;
	for (u32 x = W / 2; x + 1 < W; x++)
		falls &= (pix[(H / 2) * W + x] >> 16) >= (pix[(H / 2) * W + x + 1] >> 16);
	check(falls, "the blur does not fall away from the dot");
}

static void test_blur_refusals(void)
{
	struct gfx_surface s = surf(pix);

	pattern(pix, 1);
	memcpy(ref, pix, sizeof(pix));
	check(glass_blur(&s, 0, work, sizeof(work) / sizeof(work[0])), "radius 0 refused");
	check(!glass_blur(&s, GLASS_BLUR_MAX + 1, work, sizeof(work) / sizeof(work[0])),
	      "radius past the limit taken");
	check(!glass_blur(&s, 3, work, GLASS_BLUR_WORK(W, H) - 1), "too little work space taken");
	check(!glass_blur(&s, 3, NULL, sizeof(work) / sizeof(work[0])), "no work space taken");
	check(!glass_blur(NULL, 3, work, sizeof(work) / sizeof(work[0])), "no surface taken");
	struct gfx_surface empty = {pix, 0, H, W}, narrow = {pix, W, H, W - 1};
	check(!glass_blur(&empty, 3, work, sizeof(work) / sizeof(work[0])), "empty surface taken");
	check(!glass_blur(&narrow, 3, work, sizeof(work) / sizeof(work[0])),
	      "stride below width taken");
	check(memcmp(pix, ref, sizeof(pix)) == 0, "a refused blur changed the picture");
}

/* The model of one panel pixel at x, y (dst holds its old value in old). */
static u32 model(struct gfx_rect frame, s32 radius, const u32 *under, const struct glass_look *l,
		 s32 x, s32 y, u32 old)
{
	if (!glass_holds(frame, radius, x, y))
		return old;

	u32 c = glass_mix(under[y * W + x], l->tint, l->tint_alpha);
	s32 r = radius > frame.w / 2 ? frame.w / 2 : radius;
	r = r > frame.h / 2 ? frame.h / 2 : r;
	struct gfx_rect inner = {frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2};

	if (!glass_holds(inner, r - 1, x, y))
		return glass_mix(c, l->edge, l->edge_alpha);
	if (y == frame.y + 1)
		return glass_mix(c, l->highlight, l->highlight_alpha);
	return c;
}

static void test_panels(void)
{
	static const struct gfx_rect frames[] = {
	    {20, 15, 100, 70}, {-30, -20, 90, 60}, {120, 90, 80, 60}, {5, 5, 3, 3},
	    {40, 40, 1, 1},    {10, 50, 140, 2},   {60, 10, 30, 100}, {0, 0, W, H},
	};
	static const s32 radii[] = {0, 1, 6, 14, 22, 34, 200};
	static const struct gfx_rect clips[] = {
	    {0, 0, W, H}, {30, 20, 50, 40}, {-10, -10, 25, 300}};
	struct glass_look looks[2];

	glass_look_for(false, GLASS_CLEAR_DEFAULT, &looks[0]);
	glass_look_for(true, GLASS_CLEAR_DEFAULT, &looks[1]);
	pattern(ref, 2); /* the blurred picture (blurred or not makes no difference here) */
	struct gfx_surface under = surf(ref);

	for (usize f = 0; f < sizeof(frames) / sizeof(frames[0]); f++)
		for (usize r = 0; r < sizeof(radii) / sizeof(radii[0]); r++)
			for (usize c = 0; c < sizeof(clips) / sizeof(clips[0]); c++)
				for (int l = 0; l < 2; l++) {
					struct gfx_surface s = surf(pix);
					bool ok = true;

					for (u32 i = 0; i < W * H; i++)
						pix[i] = GUARD ^ i;
					glass_panel(&s, clips[c], frames[f], radii[r], &under,
						    &looks[l]);
					struct gfx_rect cl = clips[c];
					for (s32 y = 0; y < H; y++)
						for (s32 x = 0; x < W; x++) {
							u32 old = GUARD ^ (u32)(y * W + x);
							bool in_clip = x >= cl.x && y >= cl.y &&
								       x < cl.x + cl.w &&
								       y < cl.y + cl.h;
							u32 want =
							    in_clip
								? model(frames[f], radii[r], ref,
									&looks[l], x, y, old)
								: old;

							ok &= pix[y * W + x] == want;
						}
					if (!ok) {
						printf("glass_test: panel %zu radius %d clip %zu "
						       "look %d\n",
						       f, radii[r], c, l);
						failures++;
					}
				}

	/* A blurred picture smaller than dst: the panel stops where it ends. */
	static u32 small[40 * 30];
	for (u32 i = 0; i < 40 * 30; i++)
		small[i] = 0x00204060u;
	struct gfx_surface sm = {small, 40, 30, 40}, s = surf(pix);
	for (u32 i = 0; i < W * H; i++)
		pix[i] = GUARD;
	glass_panel(&s, gfx_surface_rect(&s), (struct gfx_rect){10, 10, 100, 80}, 0, &sm,
		    &looks[0]);
	bool stops = true, drew = false;
	for (u32 y = 0; y < H; y++)
		for (u32 x = 0; x < W; x++) {
			if (x >= 40 || y >= 30)
				stops &= pix[y * W + x] == GUARD;
			else if (x >= 10 && y >= 10)
				drew |= pix[y * W + x] != GUARD;
		}
	check(stops, "a panel drew past the blurred picture");
	check(drew, "a panel over a small blurred picture drew nothing");

	/* Missing parts draw nothing. */
	for (u32 i = 0; i < W * H; i++)
		pix[i] = GUARD;
	glass_panel(&s, gfx_surface_rect(&s), frames[0], 10, NULL, &looks[0]);
	glass_panel(&s, gfx_surface_rect(&s), frames[0], 10, &under, NULL);
	bool none = true;
	for (u32 i = 0; i < W * H; i++)
		none &= pix[i] == GUARD;
	check(none, "a panel with missing parts drew");
}

static void test_mix_and_looks(void)
{
	check(glass_mix(0x000000u, 0xffffffu, 0) == 0x000000u, "mix 0");
	check(glass_mix(0x000000u, 0xffffffu, GLASS_ALPHA_ONE) == 0xffffffu, "mix one");
	check(glass_mix(0x000000u, 0xffffffu, GLASS_ALPHA_ONE * 9) == 0xffffffu, "mix past one");
	check(glass_mix(0x00ff0000u, 0x0000ff00u, 128) == 0x00808000u, "mix half");
	check(glass_mix(0x12345678u, 0x12345678u, 77) == 0x00345678u, "mix drops the top byte");

	struct glass_look light, dark;
	glass_look_for(false, GLASS_CLEAR_DEFAULT, &light);
	glass_look_for(true, GLASS_CLEAR_DEFAULT, &dark);
	/* About 26 % and 30 % (docs/DESIGN.md). */
	check(light.tint == 0xffffffu && light.tint_alpha * 100 / GLASS_ALPHA_ONE == 26,
	      "light tint");
	check(dark.tint_alpha * 100 / GLASS_ALPHA_ONE == 30, "dark tint");
	check(light.edge_alpha > light.tint_alpha && light.highlight_alpha > light.tint_alpha,
	      "the light edge and highlight are not brighter");
	check(dark.edge_alpha > 0 && dark.highlight_alpha > 0,
	      "the dark edge or highlight is missing");

	/* Clearness: frosted about 90 % and 94 %, clearest about 10 % and 14 %, falling steadily
	 * between, and past the clearest counts as it. */
	struct glass_look l;
	bool steady = true;
	for (int d = 0; d < 2; d++) {
		u32 last = GLASS_ALPHA_ONE;

		for (u32 c = 0; c <= GLASS_CLEAR_MAX; c++) {
			glass_look_for(d, c, &l);
			steady &=
			    (c == 0 || l.tint_alpha < last) && (c == 0 || last - l.tint_alpha <= 3);
			last = l.tint_alpha;
		}
	}
	check(steady, "the tint does not fall steadily as glass gets clearer");
	glass_look_for(false, 0, &l);
	check(l.tint_alpha == 230, "light frosted glass is not about 90 %");
	glass_look_for(true, 0, &l);
	check(l.tint_alpha == 240, "dark frosted glass is not about 94 %");
	glass_look_for(false, GLASS_CLEAR_MAX, &l);
	check(l.tint_alpha == 26, "the clearest light glass is not about 10 %");
	glass_look_for(true, GLASS_CLEAR_MAX + 50, &l);
	check(l.tint_alpha == 36, "past the clearest is not the clearest");
}

/* A picture to look at: light and dark panels over the blurred pattern. */
static void picture(const char *path)
{
	struct gfx_surface s = surf(pix), b = surf(ref);
	struct glass_look light, dark;

	pattern(pix, 0);
	pattern(ref, 0);
	glass_blur(&b, 8, work, sizeof(work) / sizeof(work[0]));
	glass_look_for(false, GLASS_CLEAR_DEFAULT, &light);
	glass_look_for(true, GLASS_CLEAR_DEFAULT, &dark);
	glass_panel(&s, gfx_surface_rect(&s), (struct gfx_rect){10, 10, 80, 60}, 14, &b, &light);
	glass_panel(&s, gfx_surface_rect(&s), (struct gfx_rect){70, 50, 80, 60}, 14, &b, &dark);

	FILE *f = fopen(path, "wb");
	if (!f) {
		check(false, "cannot write the picture");
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (u32 i = 0; i < W * H; i++) {
		unsigned char rgb[3] = {(unsigned char)(pix[i] >> 16), (unsigned char)(pix[i] >> 8),
					(unsigned char)pix[i]};
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

int main(int argc, char **argv)
{
	test_mix_and_looks();
	test_blur_reference();
	test_blur_shape();
	test_blur_refusals();
	test_panels();
	if (argc > 1)
		picture(argv[1]);
	if (failures) {
		printf("glass_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("glass_test: blur and panels OK\n");
	return 0;
}
