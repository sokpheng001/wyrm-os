/*
 * Project: Wyrm OS
 * Date: 2026-12-30
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for scaling a photo to cover the screen (lib/photo.c): the same size is an
 * exact copy; whole-number scales keep flat areas exact; a picture of another shape
 * keeps its middle; and random sizes, extreme shapes included, never read or write
 * outside their buffers (the sanitizers watch) and only mix the colours they had.
 */

#include "lib/photo.h"

#include <stdio.h>
#include <stdlib.h>

static int failures;
static unsigned long seed = 2026;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("photo_test: %s\n", what);
		failures++;
	}
}

static u32 rnd(void)
{
	seed = seed * 6364136223846793005ul + 1442695040888963407ul;
	return (u32)(seed >> 33);
}

/* Exactly sized buffers, so the sanitizers see one pixel too far. */
static u32 *pixels(u32 w, u32 h)
{
	return malloc((size_t)w * h * sizeof(u32));
}

static void test_same_size(void)
{
	u32 *s = pixels(37, 23), *d = pixels(37, 23);
	bool same = true;

	for (u32 i = 0; i < 37 * 23; i++)
		s[i] = rnd() & 0xffffffu;
	photo_cover(s, 37, 23, d, 37, 23);
	for (u32 i = 0; i < 37 * 23; i++)
		same &= d[i] == s[i];
	check(same, "the same size is not an exact copy");
	free(s);
	free(d);
}

/* Four flat quadrants scaled by n: every pixel away from the middle lines is exact. */
static void test_quadrants(u32 sw, u32 sh, u32 n, bool up)
{
	const u32 colour[4] = {0xd04040u, 0x40c060u, 0x3050e0u, 0x643219u};
	u32 dw = up ? sw * n : sw / n, dh = up ? sh * n : sh / n;
	u32 *s = pixels(sw, sh), *d = pixels(dw, dh);
	bool exact = true;

	for (u32 y = 0; y < sh; y++)
		for (u32 x = 0; x < sw; x++)
			s[y * sw + x] = colour[(y >= sh / 2) * 2 + (x >= sw / 2)];
	photo_cover(s, sw, sh, d, dw, dh);
	for (u32 y = 0; y < dh; y++)
		for (u32 x = 0; x < dw; x++) {
			u32 ex = x < dw / 2 ? dw / 2 - x : x - dw / 2 + 1;
			u32 ey = y < dh / 2 ? dh / 2 - y : y - dh / 2 + 1;

			if (ex > n && ey > n)
				exact &= d[y * dw + x] == colour[(y >= dh / 2) * 2 + (x >= dw / 2)];
		}
	check(exact,
	      up ? "flat areas scaled up are not exact" : "flat areas scaled down are not exact");
	free(s);
	free(d);
}

/* A wide picture into a square keeps its middle columns; a tall one its middle rows. */
static void test_cut(bool wide)
{
	u32 sw = wide ? 40 : 10, sh = wide ? 10 : 40;
	u32 *s = pixels(sw, sh), *d = pixels(10, 10);
	bool middle = true;

	for (u32 y = 0; y < sh; y++)
		for (u32 x = 0; x < sw; x++)
			s[y * sw + x] = (wide ? x : y) * 0x010203u;
	photo_cover(s, sw, sh, d, 10, 10);
	for (u32 y = 0; y < 10; y++)
		for (u32 x = 0; x < 10; x++)
			middle &= d[y * 10 + x] == ((wide ? x : y) + 15) * 0x010203u;
	check(middle, wide ? "a wide picture loses its middle" : "a tall picture loses its middle");
	free(s);
	free(d);
}

/* Halfway between two pixels is their mean, rounded to nearest. */
static void test_mix(void)
{
	u32 s[2] = {0x000000u, 0xff0001u}, d[8];

	photo_cover(s, 2, 1, d, 4, 2);
	check(d[0] == 0x000000u && d[3] == 0xff0001u, "the ends of a scaled pair moved");
	check(d[1] == 0x400000u && d[2] == 0xbf0001u, "a quarter of the way between two pixels");
}

/* Random sizes: only the source's two colours mixed, each channel between them. */
static void test_random(u32 sw, u32 sh, u32 dw, u32 dh)
{
	u32 *s = pixels(sw, sh), *d = pixels(dw, dh);
	bool inside = true;

	for (u32 i = 0; i < sw * sh; i++)
		s[i] = rnd() & 1 ? 0xf0e0d0u : 0x102030u;
	photo_cover(s, sw, sh, d, dw, dh);
	for (u32 i = 0; i < dw * dh; i++) {
		u32 r = d[i] >> 16, g = d[i] >> 8 & 0xffu, b = d[i] & 0xffu;

		inside &= d[i] <= 0xffffffu && r >= 0x10 && r <= 0xf0 && g >= 0x20 && g <= 0xe0 &&
			  b >= 0x30 && b <= 0xd0;
	}
	check(inside, "a scaled pixel is not a mix of the source's colours");
	free(s);
	free(d);
}

int main(void)
{
	test_same_size();
	test_quadrants(320, 200, 4, true); /* the boot test's photo on a 1280x800 screen */
	test_quadrants(64, 48, 3, true);
	test_quadrants(400, 240, 4, false);
	test_cut(true);
	test_cut(false);
	test_mix();
	test_random(1, 1, 300, 200);
	test_random(1, 5000, 3, 7);
	test_random(5000, 1, 7, 3);
	test_random(3, 7, 1, 1);
	test_random(1, 1, PHOTO_MAX_SIDE, 1);
	for (int i = 0; i < 300; i++)
		test_random(rnd() % 300 + 1, rnd() % 300 + 1, rnd() % 300 + 1, rnd() % 300 + 1);
	if (failures)
		return 1;
	printf("photo_test: all passed\n");
	return 0;
}
