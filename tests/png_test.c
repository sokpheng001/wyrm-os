/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for PNG decoding (lib/png.c): the files from tests/png_test.sh decode to
 * their pixels or give their result; room one byte or pixel short is refused; every file
 * cut short is refused; and random damage never makes it read or write outside its
 * buffers (the sanitizers watch). Run by tests/png_test.sh: png_test CASES.
 */

#include "lib/png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BG 0x203040u

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("png_test: %s\n", what);
		failures++;
	}
}

static u32 get32(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

/* Write every chunk's CRC again, so damage reaches the decoder and not only the CRC
 * check (lengths are left as they are; a chunk past the end stops it). */
static void fix_crcs(u8 *g, usize n)
{
	for (usize at = 8; n - at >= 12;) {
		u32 len = (u32)g[at] << 24 | (u32)g[at + 1] << 16 | (u32)g[at + 2] << 8 | g[at + 3];

		if (len > n - at - 12)
			return;
		u32 c = png_crc32(0, g + at + 4, (usize)len + 4);

		for (int k = 0; k < 4; k++)
			g[at + 8 + len + (usize)k] = (u8)(c >> (24 - 8 * k));
		at += 12 + (usize)len;
	}
}

/* Decode f with exactly the room png_info asks for (or one short). The work room starts
 * at a different byte offset each call, so the decoder's tables must align themselves. */
static int decode(const u8 *f, usize n, u32 **px, struct png_info *info, int short_work,
		  int short_px)
{
	static usize calls;
	int r = png_info(f, n, info);

	if (r != PNG_OK)
		return r;
	usize np = (usize)info->width * info->height;

	*px = malloc(np * 4 + 4);
	u8 *work = malloc(info->work + 8);

	r = png_decode(f, n, BG, *px, np - (usize)short_px, work + calls++ % 8,
		       info->work - (usize)short_work, info);
	free(work);
	return r;
}

static void test_cases(const char *path)
{
	FILE *fp = fopen(path, "rb");
	static u8 file[1 << 22];
	usize size = fp ? fread(file, 1, sizeof(file), fp) : 0;
	u32 cases = 0, fuzzed = 0, taken = 0, seed = 7;

	if (fp)
		fclose(fp);
	check(size > 0 && size < sizeof(file), "cannot read the cases");
	for (usize at = 0; at + 16 <= size; cases++) {
		int want = (int)get32(file + at);
		u32 w = get32(file + at + 4), h = get32(file + at + 8), n = get32(file + at + 12);
		u8 *f = malloc(n);
		struct png_info info;
		u32 *px = NULL;
		char what[64];

		memcpy(f, file + at + 16, n);
		at += 16 + (usize)n;
		snprintf(what, sizeof(what), "case %u: wrong result", cases);
		int r = decode(f, n, &px, &info, 0, 0);

		check(r == want, what);
		if (want == PNG_OK) {
			snprintf(what, sizeof(what), "case %u: wrong pixels", cases);
			check(r == PNG_OK && info.width == w && info.height == h &&
				  memcmp(px, file + at, (usize)w * h * 4) == 0,
			      what);
			at += (usize)w * h * 4;
			free(px);
			px = NULL;
			/* Each call allocates its own pixels: freed before the next. */
			int short_work = decode(f, n, &px, &info, 1, 0);

			free(px);
			px = NULL;
			int short_px = decode(f, n, &px, &info, 0, 1);

			free(px);
			px = NULL;
			check(short_work == PNG_TOO_BIG && short_px == PNG_TOO_BIG,
			      "room one short not refused");
			for (u32 cut = 0; cut < n; cut += n / 30 + 1) {
				check(decode(f, cut, &px, &info, 0, 0) != PNG_OK,
				      "a file cut short taken");
				free(px);
				px = NULL;
			}
			/* Damage: a few flipped bits, the CRCs fixed or not. */
			for (u32 round = 0; round < 3000; round++, fuzzed++) {
				u8 *g = malloc(n);

				memcpy(g, f, n);
				for (u32 k = 1 + round % 3; k--;) {
					seed = seed * 1103515245u + 12345u;
					g[(seed >> 16) % n] ^= (u8)(1u << ((seed >> 8) % 8));
				}
				if (round & 1)
					fix_crcs(g, n);
				if (decode(g, n, &px, &info, 0, 0) == PNG_OK)
					taken++;
				free(px);
				px = NULL;
				free(g);
			}
		}
		free(px);
		free(f);
	}
	check(cases == 23, "not every case read");
	printf("png_test: %u of %u damaged files still taken (half had their CRCs fixed)\n", taken,
	       fuzzed);
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		puts("usage: png_test CASES");
		return 2;
	}
	check(png_crc32(0, (const u8 *)"123456789", 9) == 0xcbf43926u, "CRC-32 wrong");
	check(png_info(NULL, 0, &(struct png_info){0}) == PNG_BAD, "no file taken");
	test_cases(argv[1]);
	if (failures) {
		printf("png_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("png_test: all passed");
	return 0;
}
