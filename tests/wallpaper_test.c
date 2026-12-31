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
 * wallpaper_test --pixel W H light|dark X Y [SCENE] (prints one pixel as rrggbb, for the
 * boot test; the hills unless a scene's name, aurora or sea, is given),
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
#define DAY_HASH	  0xa5547a44u
#define NIGHT_HASH	  0x7c97bf6fu
#define AURORA_DAY_HASH	  0x2e0a649fu
#define AURORA_NIGHT_HASH 0x2248c77du
#define SEA_DAY_HASH	  0x5ae65c07u
#define SEA_NIGHT_HASH	  0xb9b78c7eu
#define CITY_DAY_HASH	  0x2c987f40u
#define CITY_NIGHT_HASH	  0x2c750119u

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
static void whole(u32 w, u32 h, u32 look)
{
	u32 stride = w + 3;

	for (usize i = 0; i < (usize)stride * (h + 1); i++)
		pix[i] = GUARD;
	struct gfx_surface s = {pix, w, h, stride};

	check(wallpaper_draw(&s, look), "a good size refused");
	bool same = true, guard = true;
	for (u32 y = 0; y <= h; y++)
		for (u32 x = 0; x < stride; x++) {
			u32 p = pix[(usize)y * stride + x];

			if (y < h && x < w)
				same &= p == wallpaper_pixel(w, h, look, x, y) && (p >> 24) == 0;
			else
				guard &= p == GUARD;
		}
	if (!same || !guard)
		printf("wallpaper_test: %ux%u look %u: %s\n", w, h, look,
		       !same ? "differs from wallpaper_pixel" : "wrote outside the surface");
	failures += !same + !guard;
}

static void test_sizes(void)
{
	static const u32 sizes[][2] = {{1, 1},	   {2, 1},	{1, 3},	      {7, 5},	{160, 90},
				       {641, 479}, {1280, 800}, {MAXW, MAXH}, {3, 800}, {1280, 2}};

	for (usize i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
		for (u32 look = 0; look < WALLPAPER_SCENES * 2; look++)
			whole(sizes[i][0], sizes[i][1], look);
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
	static const u32 hashes[WALLPAPER_SCENES * 2] = {
	    DAY_HASH,	  NIGHT_HASH,	  AURORA_DAY_HASH, AURORA_NIGHT_HASH,
	    SEA_DAY_HASH, SEA_NIGHT_HASH, CITY_DAY_HASH,   CITY_NIGHT_HASH};

	for (u32 look = 0; look < WALLPAPER_SCENES * 2; look++) {
		u32 hash = 2166136261u;

		for (u32 y = 0; y < 90; y++)
			for (u32 x = 0; x < 160; x++) {
				hash ^= wallpaper_pixel(160, 90, look, x, y);
				hash *= 16777619u;
			}
		if (hash != hashes[look]) {
			printf("wallpaper_test: the picture of look %u changed (hash %08x)\n", look,
			       hash);
			failures++;
		}
	}

	/* The northern lights: at night green curtains over the sky (a pixel where green
	 * leads by far, above the mountains), none in the hills' night or by day; the
	 * scene's own mountains cover the bottom row. */
	u32 green[WALLPAPER_SCENES * 2] = {0};

	for (u32 look = 0; look < WALLPAPER_SCENES * 2; look++)
		for (u32 y = 0; y < h * 55 / 100; y++)
			for (u32 x = 0; x < w; x += 4) {
				u32 c = wallpaper_pixel(w, h, look, x, y);
				u32 r = c >> 16, g = c >> 8 & 0xffu, b = c & 0xffu;

				green[look] += g > r + 40 && g > b;
			}
	check(green[WALLPAPER_LOOK(WALLPAPER_AURORA, true)] > 2000, "no northern lights at night");
	check(green[0] == 0 && green[1] == 0 &&
		  green[WALLPAPER_LOOK(WALLPAPER_AURORA, false)] == 0 &&
		  green[WALLPAPER_LOOK(WALLPAPER_SEA, false)] == 0 &&
		  green[WALLPAPER_LOOK(WALLPAPER_SEA, true)] == 0 &&
		  green[WALLPAPER_LOOK(WALLPAPER_CITY, false)] == 0 &&
		  green[WALLPAPER_LOOK(WALLPAPER_CITY, true)] == 0,
	      "green curtains where there should be none");
	check(wallpaper_pixel(w, h, WALLPAPER_LOOK(WALLPAPER_AURORA, true), 9, h - 1) ==
		      0x080e1cu &&
		  wallpaper_pixel(w, h, WALLPAPER_LOOK(WALLPAPER_AURORA, false), 9, h - 1) ==
		      0x3c5575u,
	      "the mountains do not cover the bottom row");
	check(wallpaper_scene_name(WALLPAPER_HILLS) && wallpaper_scene_name(WALLPAPER_AURORA) &&
		  wallpaper_scene_name(WALLPAPER_SEA) && wallpaper_scene_name(WALLPAPER_CITY) &&
		  !wallpaper_scene_name(WALLPAPER_SCENES),
	      "the scenes' names");

	/* The slow sea: blue water from the horizon (at 60% of the height) to the bottom,
	 * a warm sky just above it by day; a path of light below the sun (by day, x at 70%) and the
	 * moon (by night, x at 25%), brighter than the water away from it; and no moire
	 * near the horizon, where the crests come closer than a pixel (rows next to each
	 * other differ little there). */
	u32 hz = h * 600 / 1000;
	bool water = true, edge = true;
	u32 jumps = 0;

	for (int dark = 0; dark < 2; dark++) {
		u32 look = WALLPAPER_LOOK(WALLPAPER_SEA, dark),
		    path_x = w * (dark ? 250 : 700) / 1000;
		u32 away = w * (dark ? 800 : 200) / 1000, in = 0, out = 0;

		for (u32 y = hz + 1; y < h; y++) {
			u32 c = wallpaper_pixel(w, h, look, 9, y);

			water &= (c & 0xffu) > (c >> 16) && (c & 0xffu) > (c >> 8 & 0xffu);
			if (y >= h * 80 / 100) {
				in += lum(wallpaper_pixel(w, h, look, path_x, y));
				out += lum(wallpaper_pixel(w, h, look, away, y));
			}
		}
		if (!dark) {
			/* By day a warm haze just above the horizon, blue water just below. */
			u32 sky_c = wallpaper_pixel(w, h, look, 9, hz - 2);
			u32 sea_c = wallpaper_pixel(w, h, look, 9, hz + 1);

			edge = (sky_c >> 16) > (sky_c & 0xffu) && (sea_c & 0xffu) > (sea_c >> 16);
		}
		check(in > out + out / 4,
		      dark ? "no moon's path on the sea" : "no sun's path on the sea");
		for (u32 y = hz + 1; y < h * 680 / 1000; y++)
			for (u32 x = 0; x < w; x += 7) {
				s32 a = (s32)lum(wallpaper_pixel(w, h, look, x, y));
				s32 b = (s32)lum(wallpaper_pixel(w, h, look, x, y + 1));

				jumps += a - b > 120 || b - a > 120;
			}
	}
	check(water, "the sea is not blue below the horizon");
	check(edge, "the sea's horizon is not where it should be");

	/* Its edge is smooth: 399 high, the horizon cuts row 239 (at 239.4), which is a blend
	 * of the warm sky above and the water below (its red between theirs). */
	u32 sea_day = WALLPAPER_LOOK(WALLPAPER_SEA, false);
	u32 r238 = wallpaper_pixel(641, 399, sea_day, 9, 238) >> 16;
	u32 r239 = wallpaper_pixel(641, 399, sea_day, 9, 239) >> 16;
	u32 r240 = wallpaper_pixel(641, 399, sea_day, 9, 240) >> 16;

	check(r238 > r239 && r239 > r240, "the sea's horizon is not blended");

	/* The city: by night many warm lit windows in the lower half, none by day; the near
	 * towers stand on the bottom row; and no tower reaches above 46% of the height (the
	 * day sky's row at 45.5% is one colour right of the sun's glow). */
	u32 city_day = WALLPAPER_LOOK(WALLPAPER_CITY, false), city_night = city_day + 1;
	u32 warm_night = 0, warm_day = 0, on_ground = 0;
	bool clear = true;

	for (u32 y = h / 2; y < h; y++)
		for (u32 x = 0; x < w; x++) {
			u32 n = wallpaper_pixel(w, h, city_night, x, y);
			u32 d = wallpaper_pixel(w, h, city_day, x, y);

			warm_night += (n >> 16) > (n & 0xffu) + 80;
			warm_day += (d >> 16) > (d & 0xffu) + 80;
		}
	for (u32 x = 0; x < w; x++) {
		on_ground += wallpaper_pixel(w, h, city_night, x, h - 1) == 0x0b0f1eu;
		if (x >= w / 2)
			clear &= wallpaper_pixel(w, h, city_day, x, h * 455 / 1000) ==
				 wallpaper_pixel(w, h, city_day, w - 1, h * 455 / 1000);
	}
	check(warm_night > 1500 && warm_day == 0, "the city's lit windows");
	check(on_ground > w / 4, "the city's towers do not stand on the ground");
	check(clear, "a tower above 46% of the height");
	check(jumps == 0, "moire on the sea near the horizon");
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

/*
 * The living wallpaper (stars by night, clouds by day). Over frames one after another,
 * the wrap from the last frame to 0 included: the parts wallpaper_changes names lie
 * inside the picture, and drawing them at the new frame over the last frame's picture
 * changes nothing outside them and gives exactly the whole new frame. Stars stay in
 * their squares in the upper sky, clouds in their band; a star is unseen at its cycle's
 * ends and bright in its middle; clouds only lighten the sky.
 */
static u32 still[(MAXW + 3) * (MAXH + 2)], full[(MAXW + 3) * (MAXH + 2)];

static void draw_whole(u32 *to, u32 w, u32 h, u32 look, u32 frame)
{
	struct gfx_surface s = {to, w, h, w + 3};

	(void)wallpaper_draw_frame(&s, look, (struct gfx_rect){0, 0, (s32)w, (s32)h}, frame);
}

static void living_at(u32 w, u32 h, u32 look)
{
	bool dark = look & 1u;
	static const u32 frames[] = {4798, 4799, 0,   1,    2,	  31,	32,  33,
				     479,  480,	 481, 1199, 1200, 2400, 3600};
	bool lights = look == WALLPAPER_LOOK(WALLPAPER_AURORA, true);
	bool sea = look / 2 == WALLPAPER_SEA; /* the last two parts: the light's path */
	u32 paths = sea && w >= 64 ? 2 : 0;
	bool city = look == WALLPAPER_LOOK(WALLPAPER_CITY, true); /* parts past 12: windows */
	const u32 stride = w + 3;
	struct gfx_surface s = {pix, w, h, stride};
	struct gfx_surface st = {still, w, h, stride};
	bool inside = true, mends = true, kept = true, band = true, lighter = true;

	(void)wallpaper_draw(&st, look);
	for (usize i = 0; i < (usize)stride * (h + 1); i++)
		pix[i] = full[i] = GUARD;
	draw_whole(pix, w, h, look, frames[0]);
	for (usize f = 1; f < sizeof(frames) / sizeof(frames[0]); f++) {
		struct gfx_rect parts[WALLPAPER_CHANGES_MAX];
		u32 frame = frames[f];

		if (frame != frames[f - 1] + 1 && !(frame == 0 && frames[f - 1] == 4799))
			draw_whole(pix, w, h, look, frame - 1); /* a jump: start from frame - 1 */

		u32 n = wallpaper_changes(w, h, look, frame, parts);

		kept &= n <= WALLPAPER_CHANGES_MAX &&
			(w < 64 || (n == (dark ? 12u : 3u) && !sea) || (!dark && n >= 1) ||
			 (lights && (n == 13 || n == 14)) || (sea && dark && n == 14) ||
			 (city && n >= 12 && n <= 14));
		for (usize i = 0; i < (usize)stride * (h + 1); i++)
			full[i] = pix[i]; /* the last frame, for "nothing outside" */
		for (u32 k = 0; k < n; k++) {
			struct gfx_rect r = parts[k];

			inside &= !gfx_rect_empty(r) && r.x >= 0 && r.y >= 0 &&
				  (u32)(r.x + r.w) <= w && (u32)(r.y + r.h) <= h;
			if (k >= n - paths) {
				/* The sea's path: the rows below the horizon, its width at most
				 * the path's widest (26% of the height) and a margin. */
				band &= (u64)r.y * 1000 >= (u64)h * 595 && (u32)(r.y + r.h) <= h &&
					(u64)r.w * 1000 <= (u64)h * 260 + 8000;
				(void)wallpaper_draw_frame(&s, look, r, frame);
				continue;
			}
			if (w >= 64 && city && k >= 12) {
				/* A window: small, in the near towers (below 54%). */
				band &= (u64)r.w * 1000 <= (u64)h * 6 + 1000 &&
					(u64)r.h * 1000 <= (u64)h * 8 + 1000 &&
					(u64)r.y * 1000 >= (u64)h * 540;
				(void)wallpaper_draw_frame(&s, look, r, frame);
				continue;
			}
			if (w >= 64 && dark && k < 12)
				band &=
				    r.w == 7 && r.h == 7 && (u64)(r.y + r.h) * 1000 < (u64)h * 450;
			/* The surge: a narrow strip over the curtains' rows. */
			if (w >= 64 && dark && k >= 12)
				band &= lights && (u64)r.w * 1000 <= (u64)w * 130 + 8000 &&
					(u64)r.y * 1000 >= (u64)h * 85 &&
					(u64)(r.y + r.h) * 1000 <= (u64)h * 510;
			if (w >= 64 && !dark)
				band &= (u64)r.y * 1000 >= (u64)h * 195 &&
					(u64)(r.y + r.h) * 1000 <= (u64)h * 445;
			(void)wallpaper_draw_frame(&s, look, r, frame);
		}
		for (u32 y = 0; y <= h; y++)
			for (u32 x = 0; x < stride; x++) {
				usize i = (usize)y * stride + x;
				bool in = false;

				for (u32 k = 0; k < n; k++)
					in |= (s32)x >= parts[k].x &&
					      (s32)x < parts[k].x + parts[k].w &&
					      (s32)y >= parts[k].y &&
					      (s32)y < parts[k].y + parts[k].h;
				if (!in)
					inside &= pix[i] == full[i];
			}
		/* A cloud's box is not too small: its top and bottom rows are still sky (a
		 * box that cut a cloud off would show it there). */
		for (u32 k = 0; k < n - paths && !dark && w >= 64; k++)
			for (s32 x = parts[k].x; x < parts[k].x + parts[k].w; x++) {
				usize top = (usize)parts[k].y * stride + (u32)x;
				usize bottom =
				    (usize)(parts[k].y + parts[k].h - 1) * stride + (u32)x;

				band &= pix[top] == still[top] && pix[bottom] == still[bottom];
			}
		draw_whole(full, w, h, look, frame);
		for (usize i = 0; i < (usize)stride * (h + 1); i++) {
			mends &= pix[i] == full[i];
			/* (The sea's glints, below its horizon, move both ways.) */
			if (!dark && full[i] != still[i] && full[i] != GUARD &&
			    (!sea || (u64)(i / stride) * 1000 < (u64)h * 595))
				lighter &= lum(full[i]) >= lum(still[i]);
		}
	}
	if (!inside || !mends || !kept || !band || !lighter)
		printf("wallpaper_test: %ux%u %s living:%s%s%s%s%s\n", w, h,
		       dark ? "dark" : "light", inside ? "" : " drew outside its parts",
		       mends ? "" : " parts do not mend", kept ? "" : " wrong number of parts",
		       band ? "" : " parts out of place", lighter ? "" : " clouds darken");
	failures += !inside + !mends + !kept + !band + !lighter;
}

/* One pixel of the living wallpaper in look at frame. */
static u32 living_look(u32 w, u32 h, u32 look, u32 x, u32 y, u32 frame)
{
	struct gfx_surface s = {pix, w, h, w};

	(void)wallpaper_draw_frame(&s, look, (struct gfx_rect){(s32)x, (s32)y, 1, 1}, frame);
	return pix[(usize)y * w + x];
}

/* One pixel of the dusk hills' living wallpaper at frame. */
static u32 living_pixel(u32 w, u32 h, bool dark, u32 x, u32 y, u32 frame)
{
	return living_look(w, h, dark, x, y, frame);
}

static void test_living(void)
{
	for (u32 look = 0; look < WALLPAPER_SCENES * 2; look++) {
		living_at(1280, 800, look);
		living_at(641, 399, look);
	}
	living_at(7, 5, 0);
	living_at(1, 1, 1);
	living_at(1, 1, 0);

	/* Stars: star k (centre at its thousandths) unseen at the ends of its cycle, bright in
	 * the middle; frames repeat after WALLPAPER_FRAMES. */
	static const u32 at[3][2] = {{760, 140}, {880, 100}, {840, 330}}; /* stars 4, 5, 9 */
	static const u32 k_of[3] = {4, 5, 9};
	bool unseen = true, bright = true, repeat = true, boot_stars = true, boot_clouds = true;

	for (u32 i = 0; i < 3; i++) {
		u32 x = 1280 * at[i][0] / 1000, y = 800 * at[i][1] / 1000;
		u32 base = wallpaper_pixel(1280, 800, true, x, y);

		for (u32 f = 0; f < 32; f++) {
			u32 t = (f + k_of[i] * 11) % 32, c = living_pixel(1280, 800, true, x, y, f);

			if (t == 0)
				unseen &= c == base;
			if (t == 16)
				bright &= lum(c) > lum(base) + 1500;
			repeat &=
			    living_pixel(1280, 800, true, x, y, f + WALLPAPER_FRAMES * 3) == c;
		}
	}
	/* The boot runs' promises: at any frame one of stars 4, 5 and 9 is lit (pc-scene),
	 * and one of the points right of the console's window on the clouds' rows differs
	 * from the still sky (pc-clouds: x 840 to 1270 every 20, rows 250, 320, 390). */
	for (u32 f = 0; f < 32; f++) {
		bool lit = false;

		for (u32 i = 0; i < 3; i++) {
			u32 x = 1280 * at[i][0] / 1000, y = 800 * at[i][1] / 1000;

			lit |= living_pixel(1280, 800, true, x, y, f) !=
			       wallpaper_pixel(1280, 800, true, x, y);
		}
		boot_stars &= lit;
	}
	for (u32 f = 0; f < 1200 && boot_clouds; f++) {
		bool seen = false;

		for (u32 y = 200; y <= 312 && !seen; y += 56)
			for (u32 x = 840; x <= 1270 && !seen; x += 20)
				seen = living_pixel(1280, 800, false, x, y, f) !=
				       wallpaper_pixel(1280, 800, false, x, y);
		boot_clouds &= seen;
	}
	check(unseen, "a star not unseen at the ends of its cycle");
	check(bright, "a star not bright in the middle of its cycle");
	check(repeat, "the living wallpaper does not repeat");
	check(boot_stars, "a frame with none of the boot run's stars lit");
	check(boot_clouds, "a frame with no cloud on the boot run's points");

	/* The northern lights' surge: at frame 240 its middle is column 640 of 1280, where
	 * the curtains are brighter than in the still picture; far from it (column 100 and
	 * 1200) they are as still. */
	const u32 lights = WALLPAPER_LOOK(WALLPAPER_AURORA, true);
	u32 brighter = 0, moved = 0;

	for (u32 y = 0; y < 800; y++) {
		u32 still_c = wallpaper_pixel(1280, 800, lights, 640, y);
		u32 c = living_look(1280, 800, lights, 640, y, 240);

		brighter += lum(c) > lum(still_c) + 20;
		moved += living_look(1280, 800, lights, 100, y, 240) !=
			     wallpaper_pixel(1280, 800, lights, 100, y) ||
			 living_look(1280, 800, lights, 1200, y, 240) !=
			     wallpaper_pixel(1280, 800, lights, 1200, y);
	}
	check(brighter > 60, "the surge does not brighten the curtains");
	check(moved == 0, "the curtains change away from the surge");

	/* The city's windows by night: most turns change a window (a frame that starts a turn
	 * has more parts than the stars), none by day; and some time after the start, many
	 * windows differ from the still picture (about 24 are changed at a time): only
	 * windows' pixels, each now lit if it was dark or dark if it was lit. */
	{
		struct gfx_rect parts[WALLPAPER_CHANGES_MAX];
		u32 night = WALLPAPER_LOOK(WALLPAPER_CITY, true), turns = 0, day_parts = 0;
		struct gfx_surface s = {pix, 1280, 800, 1280}, st = {still, 1280, 800, 1280};
		u32 differ = 0, high = 0, went_dark = 0;

		bool windows_only = true;

		/* Every turn's window is wholly a window of the still picture, at three sizes
		 * (480 high: a tower beside a wide gap is narrower than its windows' grid). */
		static const u32 sizes[3][2] = {{1280, 800}, {641, 399}, {768, 480}};

		for (u32 z = 0; z < 3; z++) {
			u32 zw = sizes[z][0], zh = sizes[z][1];
			struct gfx_surface zs = {still, zw, zh, zw};

			(void)wallpaper_draw(&zs, night);
			for (u32 f = 0; f < WALLPAPER_FRAMES; f += 8) {
				u32 n = wallpaper_changes(zw, zh, night, f, parts);

				for (u32 k = 12; k < n; k++)
					for (s32 y = parts[k].y; y < parts[k].y + parts[k].h; y++)
						for (s32 x = parts[k].x;
						     x < parts[k].x + parts[k].w; x++) {
							u32 c = still[(u32)y * zw + (u32)x];

							windows_only &=
							    c == 0xffd48au || c == 0x161c30u;
						}
			}
		}
		(void)wallpaper_draw(&st, night);
		for (u32 f = 0; f < WALLPAPER_FRAMES; f += 8) {
			turns += wallpaper_changes(1280, 800, night, f, parts) > 12;
			day_parts += wallpaper_changes(1280, 800, night - 1, f, parts) > 3;
		}
		check(turns > 300 && day_parts == 0, "the city's windows do not change by night");
		check(windows_only, "a turn changes pixels that are not a window");
		(void)wallpaper_draw_frame(&s, night, (struct gfx_rect){0, 0, 1280, 800}, 400);
		for (u32 i = 0; i < 1280u * 800u; i++)
			if (pix[i] != still[i] && i / 1280 >= 432) {
				/* A changed pixel was a window's (lit or dark), and is the other.
				 */
				differ++;
				went_dark += still[i] == 0xffd48au;
				high += i / 1280 < 440 ||
					!((still[i] == 0xffd48au && pix[i] == 0x161c30u) ||
					  (still[i] == 0x161c30u && pix[i] == 0xffd48au));
			}
		check(differ > 200 && high == 0, "too few windows changed, or in the wrong place");
		check(went_dark > 20 && went_dark < differ,
		      "windows only light up or only go dark");
	}

	/* The sea's shimmer: by day and by night, glints in the light's path change from one
	 * frame to the next, and the sea away from the path stays still (x 100 of 1280 by
	 * day, 1100 by night, every row below the horizon). */
	for (int dark = 0; dark < 2; dark++) {
		u32 look = WALLPAPER_LOOK(WALLPAPER_SEA, dark), px = dark ? 320 : 896;
		u32 shimmer = 0, still_sea = 0;

		for (u32 y = 481; y < 800; y++)
			for (u32 x = px - 40; x <= px + 40; x += 8)
				shimmer += living_look(1280, 800, look, x, y, 5) !=
					   living_look(1280, 800, look, x, y, 6);
		for (u32 y = 481; y < 800; y++)
			still_sea += living_look(1280, 800, look, dark ? 1100 : 100, y, 7) !=
				     wallpaper_pixel(1280, 800, look, dark ? 1100 : 100, y);
		check(shimmer > 200, "the sea's path of light does not shimmer");
		check(still_sea == 0, "the sea moves away from its path");
	}

	/* Refusals. */
	struct gfx_rect parts[WALLPAPER_CHANGES_MAX];
	struct gfx_surface s = {pix, 10, 10, 9};

	check(wallpaper_changes(0, 10, true, 0, parts) == 0 &&
		  wallpaper_changes(WALLPAPER_MAX_SIDE + 1, 10, false, 0, parts) == 0 &&
		  wallpaper_changes(100, 100, true, 0, NULL) == 0,
	      "parts for a refused size");
	check(!wallpaper_draw_frame(&s, true, (struct gfx_rect){0, 0, 1, 1}, 0) &&
		  !wallpaper_draw_frame(NULL, true, (struct gfx_rect){0, 0, 1, 1}, 0),
	      "a frame of a bad surface drawn");
	(void)living_pixel(1280, 800, false, 640, 250, 0xffffffffu); /* no overflow */
	(void)living_pixel(1280, 800, true, 640, 250, 0xffffffffu);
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
	if ((argc == 7 || argc == 8) && strcmp(argv[1], "--pixel") == 0) {
		u32 scene = WALLPAPER_HILLS;

		for (u32 k = 0; argc == 8 && wallpaper_scene_name(k); k++)
			if (strcmp(argv[7], wallpaper_scene_name(k)) == 0)
				scene = k;

		printf("%06x\n",
		       wallpaper_pixel((u32)atoi(argv[2]), (u32)atoi(argv[3]),
				       WALLPAPER_LOOK(scene, strcmp(argv[4], "dark") == 0),
				       (u32)atoi(argv[5]), (u32)atoi(argv[6])));
		return 0;
	}
	test_sizes();
	test_scene();
	test_refusals();
	test_living();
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
