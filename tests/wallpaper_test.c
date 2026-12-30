/*
 * Project: Wyrm OS
 * Date: 2026-12-25
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the wallpaper (lib/wallpaper.c), run by tests/wallpaper_test.sh: the
 * whole picture must equal wallpaper_pixel at many sizes (the two work it out in a
 * different order) and stay inside the surface; the sky must run from its top colour
 * towards the horizon, the near hills must cover the bottom row, the sun and moon must sit
 * where they belong with smooth edges, the night must be darker and have stars; bad sizes
 * are refused. Usage: wallpaper_test [day.ppm night.ppm] (pictures to look at), or
 * wallpaper_test --pixel W H light|dark X Y (prints one pixel as rrggbb, for the boot test),
 * or wallpaper_test --glass W H light|dark X Y fill|edge [CLEAR] (the same for the desktop's
 * glass, at a clearness, by default the default).
 */

#include "lib/glass.h"
#include "lib/wallpaper.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GUARD 0x00abcdefu
#define MAXW  1282
#define MAXH  802

/* The pictures' fingerprints (see test_scene). */
#define DAY_HASH   0xa5547a44u
#define NIGHT_HASH 0x7c97bf6fu

static int failures;
static u32 pix[(MAXW + 3) * (MAXH + 2)];

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("wallpaper_test: %s\n", what);
		failures++;
	}
}

static u32 lum(u32 c)
{
	return ((c >> 16) & 0xff) * 3 + ((c >> 8) & 0xff) * 6 + (c & 0xff);
}

/* Draw w x h with stride w + 3 and a guard row below; check against wallpaper_pixel. */
static void whole(u32 w, u32 h, bool dark)
{
	u32 stride = w + 3;

	for (usize i = 0; i < (usize)stride * (h + 1); i++)
		pix[i] = GUARD;
	struct gfx_surface s = {pix, w, h, stride};

	check(wallpaper_draw(&s, dark), "a good size refused");
	bool same = true, guard = true;
	for (u32 y = 0; y <= h; y++)
		for (u32 x = 0; x < stride; x++) {
			u32 p = pix[(usize)y * stride + x];

			if (y < h && x < w)
				same &= p == wallpaper_pixel(w, h, dark, x, y) && (p >> 24) == 0;
			else
				guard &= p == GUARD;
		}
	if (!same || !guard)
		printf("wallpaper_test: %ux%u %s: %s\n", w, h, dark ? "dark" : "light",
		       !same ? "differs from wallpaper_pixel" : "wrote outside the surface");
	failures += !same + !guard;
}

static void test_sizes(void)
{
	static const u32 sizes[][2] = {{1, 1},	   {2, 1},	{1, 3},	      {7, 5},	{160, 90},
				       {641, 479}, {1280, 800}, {MAXW, MAXH}, {3, 800}, {1280, 2}};

	for (usize i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		whole(sizes[i][0], sizes[i][1], false);
		whole(sizes[i][0], sizes[i][1], true);
	}
}

static void test_scene(void)
{
	const u32 w = 1280, h = 800;

	for (int d = 0; d < 2; d++) {
		bool dark = d;
		u32 top = wallpaper_pixel(w, h, dark, 5, 0);
		u32 want_top = dark ? 0x070b18u : 0x3f5f9au;

		/* The first row is within a step of the top colour. */
		check(lum(top) >= lum(want_top) && lum(top) <= lum(want_top) + 40,
		      "the sky does not start at its top colour");
		/* The bottom row is the near hills' colour everywhere. */
		bool ground = true;
		for (u32 x = 0; x < w; x++)
			ground &=
			    wallpaper_pixel(w, h, dark, x, h - 1) == (dark ? 0x0e1426u : 0x3b4470u);
		check(ground, "the near hills do not cover the bottom row");
		/* The sky brightens down towards the horizon at a column clear of the light. */
		bool brightens = true;
		u32 x = dark ? 1100 : 100;
		for (u32 y = 1; y < h * 40 / 100; y++)
			brightens &= lum(wallpaper_pixel(w, h, dark, x, y)) + 3 >=
					 lum(wallpaper_pixel(w, h, dark, x, y - 1)) ||
				     !dark; /* stars may sit in the way at night */
		check(brightens, "the sky does not brighten towards the horizon");
	}

	/* The sun (day) and moon (night) at their centres, round and smooth at the edge. */
	u32 sx = w * 700 / 1000, sy = h * 560 / 1000 - h * 45 / 1000 / 2;
	check(wallpaper_pixel(w, h, false, sx, sy) == 0xfff1d6u, "no sun at its place");
	u32 mx = w * 230 / 1000, my = h * 200 / 1000;
	check(wallpaper_pixel(w, h, true, mx, my) == 0xe6eaf5u, "no moon at its place");
	check(wallpaper_pixel(w, h, true, mx - 1, my) == wallpaper_pixel(w, h, true, mx, my - 1),
	      "the moon is not round");
	s32 r = (s32)(h * 30 / 1000);
	/* Round the edge, pixels between the moon and its glow (the glow stays far darker). */
	u32 between = 0;
	for (s32 dy = -r - 3; dy <= r + 3; dy++)
		for (s32 dx = -r - 3; dx <= r + 3; dx++) {
			u32 p = lum(
			    wallpaper_pixel(w, h, true, (u32)((s32)mx + dx), (u32)((s32)my + dy)));

			between += p > 600 && p < lum(0xe6eaf5u) - 50;
		}
	bool smooth = between > (u32)r * 3;
	check(smooth, "the moon's edge is not blended");

	/* Night: darker overall, with stars only in the upper sky. */
	u64 lday = 0, lnight = 0;
	u32 stars = 0, low_stars = 0;
	for (u32 y = 0; y < h; y++)
		for (u32 x = 0; x < w; x++) {
			u32 n = wallpaper_pixel(w, h, true, x, y);

			lday += lum(wallpaper_pixel(w, h, false, x, y));
			lnight += lum(n);
			if (y > 0 && x > 0 && x + 1 < w && y < h * 70 / 100) {
				u32 around = lum(wallpaper_pixel(w, h, true, x - 1, y)) +
					     lum(wallpaper_pixel(w, h, true, x + 1, y));

				if (lum(n) * 2 > around + 400) {
					stars++;
					low_stars += y * 1000 >= h * 560;
				}
			}
		}
	check(lnight * 3 < lday, "the night is not darker than the day");
	check(stars > 100 && stars < 400, "the night has too few or too many stars");
	check(low_stars == 0, "a star below the star line");

	/* The hills' edges are blended: just above the near hills' solid colour, most columns
	 * show a pixel that is neither it nor the middle hills' colour. */
	u32 blended = 0;
	for (u32 x = 0; x < w; x++) {
		u32 y = h - 1;

		while (y > 0 && wallpaper_pixel(w, h, false, x, y) == 0x3b4470u)
			y--;
		u32 p = wallpaper_pixel(w, h, false, x, y);

		blended += p != 0x6a6f9eu;
	}
	check(blended > w * 3 / 4, "the hill edges are not blended");

	/* The exact picture (FNV-1a over a small picture of each look): a change to the
	 * scene must be meant, and these numbers updated with it. */
	for (int d = 0; d < 2; d++) {
		u32 hash = 2166136261u;

		for (u32 y = 0; y < 90; y++)
			for (u32 x = 0; x < 160; x++) {
				hash ^= wallpaper_pixel(160, 90, d, x, y);
				hash *= 16777619u;
			}
		if (hash != (d ? NIGHT_HASH : DAY_HASH)) {
			printf("wallpaper_test: the %s picture changed (hash %08x)\n",
			       d ? "night" : "day", hash);
			failures++;
		}
	}
}

static void test_refusals(void)
{
	struct gfx_surface s = {pix, 0, 10, 10};

	pix[0] = GUARD;
	check(!wallpaper_draw(&s, false), "width 0 taken");
	s = (struct gfx_surface){pix, 10, 0, 10};
	check(!wallpaper_draw(&s, false), "height 0 taken");
	s = (struct gfx_surface){pix, 10, 10, 9};
	check(!wallpaper_draw(&s, false), "stride below width taken");
	s = (struct gfx_surface){pix, WALLPAPER_MAX_SIDE + 1, 1, WALLPAPER_MAX_SIDE + 1};
	check(!wallpaper_draw(&s, false), "too wide taken");
	s = (struct gfx_surface){NULL, 10, 10, 10};
	check(!wallpaper_draw(&s, false), "no pixels taken");
	check(!wallpaper_draw(NULL, false), "no surface taken");
	check(pix[0] == GUARD, "a refused draw wrote");
	check(wallpaper_pixel(10, 10, false, 10, 0) == 0 &&
		  wallpaper_pixel(10, 10, false, 0, 10) == 0,
	      "a pixel outside the picture");
	check(wallpaper_pixel(0, 10, false, 0, 0) == 0 &&
		  wallpaper_pixel(WALLPAPER_MAX_SIDE + 1, 10, false, 0, 0) == 0,
	      "a pixel of a refused size");
	/* The largest size works out without overflow (the sanitizer watches). */
	(void)wallpaper_pixel(WALLPAPER_MAX_SIDE, WALLPAPER_MAX_SIDE, true, WALLPAPER_MAX_SIDE - 1,
			      WALLPAPER_MAX_SIDE - 1);
	(void)wallpaper_pixel(WALLPAPER_MAX_SIDE, WALLPAPER_MAX_SIDE, false, WALLPAPER_MAX_SIDE / 2,
			      WALLPAPER_MAX_SIDE / 3);
}

/* The twinkling stars: each draws only inside its square, in the night sky's upper part,
 * apart from the others; unseen at the cycle's ends it leaves the still picture there,
 * and brightest in its middle it lights its centre; the cycle repeats; the day look and
 * stars past the last draw nothing. */
static u32 still[(MAXW + 3) * (MAXH + 2)];

static void twinkles_at(u32 w, u32 h)
{
	u32 stride = w + 3;
	struct gfx_surface s = {pix, w, h, stride};
	bool inside = true, apart = true, sky = true, unseen = true, lit = true, repeat = true;

	for (usize i = 0; i < (usize)stride * (h + 1); i++)
		pix[i] = GUARD;
	(void)wallpaper_draw(&s, true);
	for (usize i = 0; i < (usize)stride * (h + 1); i++)
		still[i] = pix[i];
	for (u32 k = 0; k < WALLPAPER_TWINKLES; k++) {
		struct gfx_rect r = wallpaper_twinkle_rect(w, h, k);

		sky &= w < 64 || ((u64)(r.y + r.h) * 1000 < (u64)h * 450 && r.w == 7 && r.h == 7);
		for (u32 j = 0; j < k; j++)
			apart &=
			    w < 64 ||
			    gfx_rect_empty(gfx_rect_intersect(r, wallpaper_twinkle_rect(w, h, j)));
		for (u32 f = 0; f < WALLPAPER_TWINKLE_FRAMES; f++) {
			/* The ring around the square is marked: drawing the still picture's own
			 * colours there would otherwise go unseen. */
			for (s32 y = r.y - 1; y <= r.y + r.h; y++)
				for (s32 x = r.x - 1; x <= r.x + r.w; x++)
					if (x >= 0 && y >= 0 && (u32)x < w && (u32)y < h &&
					    (x < r.x || y < r.y || x >= r.x + r.w ||
					     y >= r.y + r.h))
						pix[(usize)y * stride + (u32)x] = GUARD;
			check(wallpaper_twinkle(&s, true, k, f), "a twinkle refused");
			for (s32 y = r.y - 1; y <= r.y + r.h; y++)
				for (s32 x = r.x - 1; x <= r.x + r.w; x++)
					if (x >= 0 && y >= 0 && (u32)x < w && (u32)y < h &&
					    (x < r.x || y < r.y || x >= r.x + r.w ||
					     y >= r.y + r.h)) {
						usize i = (usize)y * stride + (u32)x;

						inside &= pix[i] == GUARD;
						pix[i] = still[i];
					}
			u32 mid_x = (u32)(r.x + r.w / 2), mid_y = (u32)(r.y + r.h / 2);
			u32 c = pix[(usize)mid_y * stride + mid_x];
			u32 t = (f + k * 11u) % WALLPAPER_TWINKLE_FRAMES;

			for (u32 y = 0; y <= h; y++)
				for (u32 x = 0; x < stride; x++) {
					usize i = (usize)y * stride + x;
					bool in = (s32)x >= r.x && (s32)x < r.x + r.w &&
						  (s32)y >= r.y && (s32)y < r.y + r.h;

					if (!in)
						inside &= pix[i] == still[i];
					else if (t == 0)
						unseen &= pix[i] == still[i];
				}
			if (t == WALLPAPER_TWINKLE_FRAMES / 2 && w >= 64)
				lit &= lum(c) > lum(still[(usize)mid_y * stride + mid_x]) + 1500;
			u32 keep = c;

			(void)wallpaper_twinkle(&s, true, k, f + WALLPAPER_TWINKLE_FRAMES * 1000u);
			repeat &= pix[(usize)mid_y * stride + mid_x] == keep;
		}
		(void)wallpaper_twinkle(&s, true, k, 0xffffffffu); /* no overflow */
		for (usize i = 0; i < (usize)stride * (h + 1); i++)
			pix[i] = still[i]; /* the next star is checked against the still picture */
	}
	if (!inside || !apart || !sky || !unseen || !lit || !repeat)
		printf("wallpaper_test: %ux%u twinkles:%s%s%s%s%s%s\n", w, h,
		       inside ? "" : " drew outside their squares", apart ? "" : " overlap",
		       sky ? "" : " not in the upper sky", unseen ? "" : " not still when unseen",
		       lit ? "" : " not bright at their brightest", repeat ? "" : " do not repeat");
	failures += !inside + !apart + !sky + !unseen + !lit + !repeat;
}

/* Part of the picture drawn again: exactly wallpaper_pixel inside the part (clipped to
 * the picture), nothing outside it. */
static void test_rect(void)
{
	const struct gfx_rect parts[] = {{0, 0, 1, 1},	     {10, 20, 30, 7},  {-5, -5, 12, 9},
					 {600, 380, 99, 99}, {0, 0, 640, 400}, {700, 10, 5, 5},
					 {5, 5, 0, 3}};
	const u32 w = 640, h = 400, stride = w + 3;
	struct gfx_surface s = {pix, w, h, stride};
	bool exact = true;

	for (usize p = 0; p < sizeof(parts) / sizeof(parts[0]); p++)
		for (int dark = 0; dark < 2; dark++) {
			struct gfx_rect r = parts[p];

			for (usize i = 0; i < (usize)stride * (h + 1); i++)
				pix[i] = GUARD;
			check(wallpaper_draw_rect(&s, dark, r), "a part refused");
			for (u32 y = 0; y <= h; y++)
				for (u32 x = 0; x < stride; x++) {
					bool in = x < w && y < h && (s32)x >= r.x &&
						  (s32)x < r.x + r.w && (s32)y >= r.y &&
						  (s32)y < r.y + r.h;
					u32 want = in ? wallpaper_pixel(w, h, dark, x, y) : GUARD;

					exact &= pix[(usize)y * stride + x] == want;
				}
		}
	check(exact, "a part drawn again differs or reached outside it");
	s.stride = w - 1;
	check(!wallpaper_draw_rect(&s, false, parts[1]), "a part of a bad surface drawn");
	check(!wallpaper_draw_rect(NULL, false, parts[1]), "a part of no surface drawn");
}

static void test_twinkles(void)
{
	twinkles_at(1280, 800);
	twinkles_at(1024, 768);
	twinkles_at(641, 399);
	twinkles_at(7, 5);
	twinkles_at(1, 1);

	struct gfx_surface s = {pix, 320, 200, 320};

	(void)wallpaper_draw(&s, false);
	u32 keep = pix[0];

	check(!wallpaper_twinkle(&s, false, 0, 16), "the day look twinkled");
	check(!wallpaper_twinkle(&s, true, WALLPAPER_TWINKLES, 16),
	      "a star past the last twinkled");
	check(!wallpaper_twinkle(NULL, true, 0, 16), "no surface taken");
	check(gfx_rect_empty(wallpaper_twinkle_rect(320, 200, WALLPAPER_TWINKLES)),
	      "a square for a star past the last");
	check(gfx_rect_empty(wallpaper_twinkle_rect(0, 200, 0)), "a square for a refused size");
	for (u32 k = 0; k < WALLPAPER_TWINKLES; k++) {
		struct gfx_rect r = wallpaper_twinkle_rect(320, 200, k);

		check(pix[(usize)r.y * 320 + (u32)r.x] ==
			  wallpaper_pixel(320, 200, false, (u32)r.x, (u32)r.y),
		      "the day look changed");
	}
	check(pix[0] == keep, "a refused twinkle wrote");
}

static void picture(const char *path, bool dark)
{
	const u32 w = 640, h = 400;
	FILE *f = fopen(path, "wb");

	if (!f) {
		check(false, "cannot write a picture");
		return;
	}
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	for (u32 y = 0; y < h; y++)
		for (u32 x = 0; x < w; x++) {
			u32 p = wallpaper_pixel(w, h, dark, x, y);
			unsigned char rgb[3] = {(unsigned char)(p >> 16), (unsigned char)(p >> 8),
						(unsigned char)p};

			fwrite(rgb, 1, 3, f);
		}
	fclose(f);
}

/* The desktop's glass at pixel x, y of a w x h screen (kernel/console.c: the wallpaper
 * blurred with radius 16; kernel/wm.c: the look's tint, and for "edge" the frame line). */
#define DESKTOP_BLUR 16
static int glass_pixel(char **argv)
{
	u32 w = (u32)atoi(argv[2]), h = (u32)atoi(argv[3]), x = (u32)atoi(argv[5]),
	    y = (u32)atoi(argv[6]);
	bool dark = strcmp(argv[4], "dark") == 0;

	if (w > MAXW || h > MAXH || x >= w || y >= h)
		return 1;

	static u32 work[GLASS_BLUR_WORK(MAXW, MAXH)];
	struct gfx_surface s = {pix, w, h, w};
	struct glass_look l;

	if (!wallpaper_draw(&s, dark) ||
	    !glass_blur(&s, DESKTOP_BLUR, work, sizeof(work) / sizeof(work[0])))
		return 1;
	glass_look_for(dark, argv[8] ? (u32)atoi(argv[8]) : GLASS_CLEAR_DEFAULT, &l);
	u32 c = glass_mix(pix[(usize)y * w + x], l.tint, l.tint_alpha);

	if (strcmp(argv[7], "edge") == 0)
		c = glass_mix(c, l.edge, l.edge_alpha);
	printf("%06x\n", c);
	return 0;
}

int main(int argc, char **argv)
{
	if ((argc == 8 || argc == 9) && strcmp(argv[1], "--glass") == 0)
		return glass_pixel(argv);
	if (argc == 7 && strcmp(argv[1], "--pixel") == 0) {
		printf("%06x\n", wallpaper_pixel((u32)atoi(argv[2]), (u32)atoi(argv[3]),
						 strcmp(argv[4], "dark") == 0, (u32)atoi(argv[5]),
						 (u32)atoi(argv[6])));
		return 0;
	}
	test_sizes();
	test_scene();
	test_refusals();
	test_twinkles();
	test_rect();
	if (argc == 3) {
		picture(argv[1], false);
		picture(argv[2], true);
	}
	if (failures) {
		printf("wallpaper_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("wallpaper_test: all passed\n");
	return 0;
}
