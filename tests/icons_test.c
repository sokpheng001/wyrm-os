/*
 * Project: Wyrm OS
 * Date: 2026-12-28
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the icons (lib/icons.c), run by tests/icons_test.sh. For every icon at
 * every size: the corners outside the rounded square keep the picture under it, the
 * sides are the body's colour, lighter at the top than at the bottom, with a light top
 * edge, the symbol is white, the edges are smoothed, and nothing is drawn outside the
 * icon's square, the clip or the surface. Bad icons and sizes are refused, drawing
 * nothing. Each icon's picture at 64 pixels has a fingerprint, so a change shows.
 * Usage: icons_test [icons.ppm] (all icons at 96 pixels, to look at), or icons_test --pixel
 * ICON SIZE X Y BG (one pixel over colour BG, rrggbb, for the boot test).
 */

#include "lib/icons.h"

#include <stdio.h>
#include <stdlib.h>

#define BG    0x204060u
#define GUARD 0x00abcdefu
#define PAD   4
#define MAXS  (ICON_SIZE_MAX + 2 * PAD)

/* Each icon's fingerprint at 64 pixels over BG (FNV-1a over the pixels). */
static const u32 hashes[ICON_COUNT] = {0x259f2583u, 0xc6e5e470u, 0x0344cc38u,
				       0x81568ca8u, 0xd6f0b51fu, 0x4ce99468u};

static int failures;
static u32 pix[MAXS * MAXS];

static void check(bool ok, const char *what, u32 icon, u32 size)
{
	if (!ok) {
		printf("icons_test: icon %u at %u: %s\n", icon, size, what);
		failures++;
	}
}

static u32 lum(u32 c)
{
	return ((c >> 16) & 0xff) * 3 + ((c >> 8) & 0xff) * 6 + (c & 0xff);
}

/* The icon at size on BG, PAD pixels in from the surface's edges; the guard ring kept. */
static struct gfx_surface draw(u32 icon, u32 size)
{
	u32 side = size + 2 * PAD;
	struct gfx_surface s = {pix, side, side, side};

	for (u32 i = 0; i < side * side; i++)
		pix[i] = BG;
	for (u32 i = 0; i < side; i++)
		pix[i] = pix[(side - 1) * side + i] = pix[i * side] = pix[i * side + side - 1] =
		    GUARD;
	check(icon_draw(&s, gfx_surface_rect(&s), PAD, PAD, size, icon), "a good icon refused",
	      icon, size);
	return s;
}

static u32 at(const struct gfx_surface *s, u32 x, u32 y)
{
	return s->pixels[(PAD + y) * s->stride + PAD + x];
}

static void test_every_size(void)
{
	for (u32 icon = 0; icon < ICON_COUNT; icon++) {
		for (u32 size = ICON_SIZE_MIN; size <= ICON_SIZE_MAX && !failures; size++) {
			struct gfx_surface s = draw(icon, size);
			u32 side = size + 2 * PAD, white = 0, between = 0, guard = 1;

			for (u32 i = 0; i < side; i++)
				guard &= pix[i] == GUARD && pix[(side - 1) * side + i] == GUARD &&
					 pix[i * side] == GUARD &&
					 pix[i * side + side - 1] == GUARD;
			check(guard, "drawn outside its square", icon, size);
			check(at(&s, 0, 0) == BG && at(&s, size - 1, 0) == BG &&
				  at(&s, 0, size - 1) == BG && at(&s, size - 1, size - 1) == BG,
			      "a corner covers the picture under it", icon, size);
			/* The sides, clear of the symbol: the fade runs lighter to darker. */
			u32 up = at(&s, 1, size * 3 / 10), down = at(&s, 1, size * 7 / 10);

			check(up != BG && down != BG && lum(up) > lum(down),
			      "the body does not fade from light to dark", icon, size);
			/* The light top edge: the first row lighter than the third, 30 % across
			 * (past the corner, clear of every symbol). */
			check(lum(at(&s, size * 3 / 10, 0)) > lum(at(&s, size * 3 / 10, 2)),
			      "no light top edge", icon, size);
			for (u32 y = 0; y < size; y++)
				for (u32 x = 0; x < size; x++) {
					u32 c = at(&s, x, y);

					white += lum(c) >= lum(0xffffffu) * 9 / 10; /* near white */
					/* A smoothed corner: neither the picture nor the body. */
					between += y < size / 4 && x < size / 4 && c != BG &&
						   lum(c) != lum(at(&s, size / 2 - 1, y));
				}
			check(white >= size * size / 40, "no white symbol", icon, size);
			check(between >= 2, "the corners are not smoothed", icon, size);
		}
	}
}

static u32 fnv(const struct gfx_surface *s, u32 size)
{
	u32 h = 2166136261u;

	for (u32 y = 0; y < size; y++)
		for (u32 x = 0; x < size; x++) {
			u32 c = at(s, x, y);

			for (u32 k = 0; k < 24; k += 8) {
				h ^= (c >> k) & 0xff;
				h *= 16777619u;
			}
		}
	return h;
}

static void test_fingerprints(void)
{
	for (u32 icon = 0; icon < ICON_COUNT; icon++) {
		struct gfx_surface s = draw(icon, 64);
		u32 h = fnv(&s, 64);

		if (h != hashes[icon])
			printf("icons_test: icon %u's fingerprint is 0x%08x\n", icon, h);
		check(h == hashes[icon], "the picture changed", icon, 64);
	}
	/* The gear has a hole: its middle is the body, not white; its teeth are white. */
	struct gfx_surface g = draw(ICON_SETTINGS, 64);

	check(lum(at(&g, 32, 32)) < lum(0xffffffu) * 3 / 4 && at(&g, 32, 14) == 0xffffffu,
	      "the gear has no hole or no teeth", ICON_SETTINGS, 64);
	/* Two different icons are two different pictures. */
	struct gfx_surface s = draw(ICON_FILES, 64);
	u32 a = fnv(&s, 64);

	s = draw(ICON_TERMINAL, 64);
	check(a != fnv(&s, 64), "two icons look the same", ICON_TERMINAL, 64);
}

/* Refused calls draw nothing; a clip and the surface's edges cut the icon, and the part
 * drawn is exactly the same as in the whole icon. */
static void test_limits(void)
{
	static u32 whole[96 * 96];
	struct gfx_surface s = draw(ICON_TEXT, 96);

	for (u32 y = 0; y < 96; y++)
		for (u32 x = 0; x < 96; x++)
			whole[y * 96 + x] = at(&s, x, y);

	struct gfx_surface t = {pix, 64, 64, 64};
	struct gfx_rect all = {0, 0, 64, 64};
	bool same = true;

	for (u32 i = 0; i < 64 * 64; i++)
		pix[i] = BG;
	check(!icon_draw(&t, all, 0, 0, 64, ICON_COUNT), "an unknown icon drawn", ICON_COUNT, 64);
	check(!icon_draw(&t, all, 0, 0, ICON_SIZE_MIN - 1, 0), "too small drawn", 0,
	      ICON_SIZE_MIN - 1);
	check(!icon_draw(&t, all, 0, 0, ICON_SIZE_MAX + 1, 0), "too large drawn", 0,
	      ICON_SIZE_MAX + 1);
	check(!icon_draw(NULL, all, 0, 0, 64, 0), "no surface drawn", 0, 64);
	for (u32 i = 0; i < 64 * 64; i++)
		same &= pix[i] == BG;
	check(same, "a refused call drew", 0, 64);

	/* Hanging off the top-left of a 64 x 64 surface, clipped to its middle. */
	struct gfx_rect clip = {8, 8, 40, 40};

	check(icon_draw(&t, clip, -30, -20, 96, ICON_TEXT), "a clipped icon refused", ICON_TEXT,
	      96);
	same = true;
	for (s32 y = 0; y < 64; y++)
		for (s32 x = 0; x < 64; x++) {
			bool in = x >= 8 && x < 48 && y >= 8 && y < 48;
			u32 want = in ? whole[(y + 20) * 96 + x + 30] : BG;

			same &= pix[y * 64 + x] == want;
		}
	check(same, "the clipped part differs from the whole icon", ICON_TEXT, 96);
}

/* All icons at 96 pixels side by side, to look at. */
static void write_ppm(const char *path)
{
	enum { S = 96, GAP = 16 };
	static u32 sheet[(S + 2 * GAP) * ((S + GAP) * ICON_COUNT + GAP)];
	u32 w = (S + GAP) * ICON_COUNT + GAP, h = S + 2 * GAP;
	struct gfx_surface s = {sheet, w, h, w};
	FILE *f = fopen(path, "wb");

	for (u32 i = 0; i < w * h; i++)
		sheet[i] = 0x8a9bc0u - (i / w) * 0x010101u;
	for (u32 k = 0; k < ICON_COUNT; k++)
		icon_draw(&s, gfx_surface_rect(&s), (s32)(GAP + k * (S + GAP)), GAP, S, k);
	if (!f)
		return;
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	for (u32 i = 0; i < w * h; i++) {
		unsigned char rgb[3] = {sheet[i] >> 16 & 0xff, sheet[i] >> 8 & 0xff,
					sheet[i] & 0xff};

		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

int main(int argc, char **argv)
{
	/* --pixel ICON SIZE X Y BG: one pixel of the icon drawn over colour BG, as rrggbb. */
	if (argc == 7 && argv[1][0] == '-') {
		u32 icon = (u32)strtoul(argv[2], NULL, 10), size = (u32)strtoul(argv[3], NULL, 10);
		u32 x = (u32)strtoul(argv[4], NULL, 10), y = (u32)strtoul(argv[5], NULL, 10);
		u32 bg = (u32)strtoul(argv[6], NULL, 16);
		struct gfx_surface s = {pix, size, size, size};

		if (size > ICON_SIZE_MAX || x >= size || y >= size)
			return 1;
		for (u32 i = 0; i < size * size; i++)
			pix[i] = bg;
		if (!icon_draw(&s, gfx_surface_rect(&s), 0, 0, size, icon))
			return 1;
		printf("%06x\n", pix[y * size + x]);
		return 0;
	}
	test_every_size();
	test_fingerprints();
	test_limits();
	if (argc == 2)
		write_ppm(argv[1]);
	if (failures) {
		printf("icons_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("icons_test: all passed");
	return 0;
}
