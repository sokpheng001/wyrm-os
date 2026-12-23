/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for text in an added font (lib/fonttext.c), run by tests/fonttext_test.sh
 * with Wyrm Sans from tools/mkfont.c: text drawn from the font reader's checked answer
 * must match a reference that fills each glyph straight from the font file (lib/ttf.c)
 * over the whole surface and blends it, at several sizes and sub-pixel pen positions;
 * drawing inside a clip must change only the clip and match there; text off the surface
 * must leave it unchanged; widths must be the sum of the scaled advances; bytes outside
 * the answer are skipped; bad sizes refused. Usage: fonttext_test SANS.ttf
 */

#include "lib/fonttext.h"
#include "lib/stroke.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W  420
#define H  140
#define BG 0x00101820u
#define FG 0x00f0e0d0u

static int failures;
static u32 pix[W * H], want[W * H], keep[W * H];
static u8 big_alpha[W * H];
static s32 big_acc[(W + 2) * H];
static u8 answer[1 << 20];
static struct fonttext_font font;
static struct fonttext_work work;
static struct ttf_outline o;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("fonttext_test: %s\n", what);
		failures++;
	}
}

static void clear(u32 *p)
{
	for (int i = 0; i < W * H; i++)
		p[i] = BG;
}

static s64 sub_of(s64 v, u32 size, u32 upem)
{
	s64 p = v * size * 256;

	return p >= 0 ? p / upem : -((-p + upem - 1) / upem);
}

/* The reference: each glyph read from the file and filled over the whole surface. */
static void reference(const struct ttf_font *f, s32 x, s32 y, u32 size, const char *s)
{
	s64 pen = x;

	clear(want);
	for (const char *c = s; *c; c++) {
		if (!ttf_glyph(f, ttf_glyph_index(f, (u8)*c), &o))
			continue;
		if (o.npoints && outline_fill(&o, f->units_per_em, size, (s32)pen, y * 256,
					      big_alpha, big_acc, W, H))
			for (int i = 0; i < W * H; i++)
				if (big_alpha[i])
					want[i] = stroke_blend(want[i], FG, big_alpha[i]);
		pen += sub_of(o.advance, size, f->units_per_em);
	}
}

static int differing(const u32 *a, const u32 *b)
{
	int n = 0;

	for (int i = 0; i < W * H; i++)
		n += a[i] != b[i];
	return n;
}

int main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "--sample")) {
		/* For the boot runs: how many pixels the sample of the font argv[2], named
		 * argv[3], inks (fonttext_sample), as the kernel draws it. */
		FILE *sp = fopen(argv[2], "rb");
		static unsigned char sfile[1 << 20];
		static u32 spix[FONTTEXT_SAMPLE_W * FONTTEXT_SAMPLE_H];
		size_t slen = sp ? fread(sfile, 1, sizeof(sfile), sp) : 0;
		struct ttf_font sf;
		struct fontout_header sh;
		struct gfx_surface ss = {spix, FONTTEXT_SAMPLE_W, FONTTEXT_SAMPLE_H,
					 FONTTEXT_SAMPLE_W};

		if (sp)
			fclose(sp);
		long sn = slen && ttf_open(&sf, sfile, slen)
			      ? fontout_write(&sf, 0x20, 0x5f, &o, answer, sizeof(answer))
			      : -1;

		if (sn <= 0 || !fontout_check(answer, (usize)sn, 0x20, 0x5f, &sh, &o) ||
		    !fonttext_open(&font, answer, &sh, 0x20, 0x5f, &work))
			return 1;
		printf("%u\n", fonttext_sample(&ss, &font, argv[3], &work));
		return 0;
	}
	if (argc != 2) {
		puts("usage: fonttext_test SANS.ttf | --sample FONT.ttf NAME");
		return 2;
	}
	FILE *fp = fopen(argv[1], "rb");
	static unsigned char file[1 << 20];
	size_t len = fp ? fread(file, 1, sizeof(file), fp) : 0;
	struct ttf_font f;
	struct fontout_header h;
	struct gfx_surface surf = {pix, W, H, W};
	struct gfx_rect all = {0, 0, W, H};
	char what[120];

	if (fp)
		fclose(fp);
	check(len > 0 && ttf_open(&f, file, len), "font opens");
	long n = fontout_write(&f, 0x20, 95, &o, answer, sizeof(answer));

	check(n > 0 && fontout_check(answer, (usize)n, 0x20, 95, &h, &o), "answer checked");
	check(fonttext_open(&font, answer, &h, 0x20, 95, &work), "answer indexed");

	/* Several sizes and sub-pixel starts: exactly the reference. */
	static const u32 sizes[] = {9, 13, 24, 48, 96, 128};
	const char *text = "Wyrm OS: fonts, glyphs & 42%!";

	for (u32 k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
		s32 x = 5 * 256 + (s32)(k * 53 % 256), y = sizes[k] < 100 ? 100 : 125;

		clear(pix);
		check(
		    fonttext_draw(&surf, all, &font, x, y, sizes[k], text, strlen(text), FG, &work),
		    "text drawn");
		reference(&f, x, y, sizes[k], text);
		snprintf(what, sizeof(what), "size %u: %d pixels differ from the reference",
			 sizes[k], differing(pix, want));
		check(!differing(pix, want), what);
	}
	/* Width: the sum of the advances at this size. */
	s64 sum = 0;

	for (const char *c = text; *c; c++)
		if (ttf_glyph(&f, ttf_glyph_index(&f, (u8)*c), &o))
			sum += sub_of(o.advance, 24, f.units_per_em);
	check(fonttext_width(&font, text, strlen(text), 24) == sum, "width is the advances' sum");

	/* A clip: only it changes, and it matches the whole drawing there. */
	clear(pix);
	fonttext_draw(&surf, all, &font, 7 * 256 + 100, 100, 48, text, strlen(text), FG, &work);
	memcpy(keep, pix, sizeof(keep));
	clear(pix);
	struct gfx_rect clip = {61, 47, 133, 40};

	fonttext_draw(&surf, clip, &font, 7 * 256 + 100, 100, 48, text, strlen(text), FG, &work);
	bool ok = true;

	for (int yy = 0; yy < H; yy++)
		for (int xx = 0; xx < W; xx++) {
			bool in = xx >= clip.x && xx < clip.x + clip.w && yy >= clip.y &&
				  yy < clip.y + clip.h;

			ok = ok && pix[yy * W + xx] == (in ? keep[yy * W + xx] : BG);
		}
	check(ok, "a clip changes only itself and matches the whole drawing there");
	/* Off the surface: nothing changes (and nothing is written outside: sanitizers). */
	clear(pix);
	fonttext_draw(&surf, all, &font, -5000 * 256, 100, 96, text, strlen(text), FG, &work);
	fonttext_draw(&surf, all, &font, 10 * 256, 400, 96, text, strlen(text), FG, &work);
	fonttext_draw(&surf, all, &font, 10 * 256, -200, 96, text, strlen(text), FG, &work);
	clear(want);
	check(!differing(pix, want), "text off the surface leaves it unchanged");
	/* Half off the left and the bottom edges: the visible part matches the reference. */
	clear(pix);
	fonttext_draw(&surf, all, &font, -37 * 256 - 11, 150, 96, text, strlen(text), FG, &work);
	reference(&f, -37 * 256 - 11, 150, 96, text);
	check(!differing(pix, want), "text cut by the surface's edges matches the reference");
	/* Bytes outside the answer's characters: skipped, no width. */
	clear(pix);
	check(fonttext_draw(&surf, all, &font, 0, 100, 24, "\x01\x7f\xff", 3, FG, &work) &&
		  fonttext_width(&font, "\x01\x7f\xff", 3, 24) == 0,
	      "bytes outside the answer skipped");
	clear(want);
	check(!differing(pix, want), "skipped bytes draw nothing");
	check(
	    !fonttext_draw(&surf, all, &font, 0, 100, 0, "A", 1, FG, &work) &&
		!fonttext_draw(&surf, all, &font, 0, 100, FONTTEXT_MAX_SIZE + 1, "A", 1, FG, &work),
	    "bad sizes refused");
	/* The sample: inks something, refuses a picture too small. */
	static u32 sample[FONTTEXT_SAMPLE_W * FONTTEXT_SAMPLE_H];
	struct gfx_surface ss = {sample, FONTTEXT_SAMPLE_W, FONTTEXT_SAMPLE_H, FONTTEXT_SAMPLE_W};
	struct gfx_surface small = {sample, FONTTEXT_SAMPLE_W - 1, FONTTEXT_SAMPLE_H,
				    FONTTEXT_SAMPLE_W};
	u32 inked = fonttext_sample(&ss, &font, "SANS.TTF", &work);

	check(inked > 5000 && inked < FONTTEXT_SAMPLE_W * FONTTEXT_SAMPLE_H / 2, "sample inked");
	check(fonttext_sample(&small, &font, "SANS.TTF", &work) == 0, "small sample refused");
	if (failures) {
		printf("fonttext_test: %d failures\n", failures);
		return 1;
	}
	puts("fonttext_test: all passed");
	return 0;
}
