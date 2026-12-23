/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the font reader's answer (lib/fontout.c), run by tests/fontout_test.sh:
 * answers written from the fixture font (tests/ttf_fixture.py, with its composite and
 * broken glyphs) and from Wyrm Serif Bold must pass the check and read back exactly as
 * the TrueType reader gives each glyph; every rule of the check must refuse an answer
 * that breaks it; and every shortened copy and thousands of randomly changed copies,
 * each in a buffer of exactly its size, must be refused or read within it under the
 * sanitizers. Usage: fontout_test FIXTURE.ttf FONT.ttf
 */

#include "lib/fontout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static struct ttf_outline want, got;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("fontout_test: %s\n", what);
		failures++;
	}
}

static unsigned char *load(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	unsigned char *p;

	if (!f || fseek(f, 0, SEEK_END) || (*len = (size_t)ftell(f)) == 0 ||
	    fseek(f, 0, SEEK_SET) || !(p = malloc(*len)) || fread(p, 1, *len, f) != *len) {
		printf("fontout_test: cannot read %s\n", path);
		exit(1);
	}
	fclose(f);
	return p;
}

static bool same(const struct ttf_outline *a, const struct ttf_outline *b)
{
	if (a->npoints != b->npoints || a->ncontours != b->ncontours || a->advance != b->advance ||
	    a->lsb != b->lsb)
		return false;
	for (u32 k = 0; k < a->ncontours; k++)
		if (a->end[k] != b->end[k])
			return false;
	for (u32 k = 0; k < a->npoints; k++)
		if (a->pt[k].x != b->pt[k].x || a->pt[k].y != b->pt[k].y ||
		    a->pt[k].on != b->pt[k].on)
			return false;
	return true;
}

/* Write count characters from first, check the answer and compare every record with the
 * reader's own glyph; returns the answer (malloc'd, exactly its size) and its length. */
static unsigned char *answer(const struct ttf_font *f, u32 first, u32 count, long *len,
			     u8 *statuses)
{
	static u8 big[1 << 20];
	struct fontout_header h;
	char what[120];

	*len = fontout_write(f, first, count, &got, big, sizeof(big));
	if (*len <= 0) {
		check(false, "answer written");
		return NULL;
	}
	unsigned char *a = malloc((size_t)*len);

	memcpy(a, big, (size_t)*len);
	check(fontout_check(a, (usize)*len, first, count, &h, &got), "answer passes the check");
	check(h.bytes == (u32)*len && h.count == count && h.units_per_em == f->units_per_em &&
		  h.ascent == f->ascent && h.descent == f->descent,
	      "header read back");
	usize at = FONTOUT_HEADER;

	for (u32 i = 0; i < count && at; i++) {
		u32 g = ttf_glyph_index(f, first + i);
		bool ok = ttf_glyph(f, g, &want);
		u8 st;

		at = fontout_glyph(a, &h, at, first + i, &got, &st);
		snprintf(what, sizeof(what), "U+%04X reads back as the reader gives it", first + i);
		check(at && (ok ? same(&want, &got) : got.npoints == 0), what);
		if (statuses)
			statuses[i] = st;
	}
	check(at == (usize)*len, "records end at the header's byte count");
	return a;
}

/* A copy of a, len bytes, changed by edit, must be refused. */
static void refused(const unsigned char *a, long len, u32 first, u32 count, usize at, u8 value,
		    const char *what)
{
	unsigned char *c = malloc((size_t)len);
	struct fontout_header h;

	memcpy(c, a, (size_t)len);
	c[at] = value;
	check(!fontout_check(c, (usize)len, first, count, &h, &got), what);
	free(c);
}

static void test_fixture(const unsigned char *d, size_t dlen)
{
	struct ttf_font f;
	u8 st[0x16];
	long len;
	static u8 small[64];

	check(ttf_open(&f, d, dlen), "fixture opens");
	unsigned char *a = answer(&f, 0x100, 0x16, &len, st);

	if (!a)
		return;
	/* comp .. bad1056: the glyph made of itself, the point matched past the glyph, the
	 * one nested too deep and the 1056 components are unreadable, the rest are read. */
	check(st[0] == FONTOUT_OK && st[1] == FONTOUT_OK && st[6] == FONTOUT_UNREADABLE &&
		  st[9] == FONTOUT_UNREADABLE && st[0x11] == FONTOUT_OK &&
		  st[0x12] == FONTOUT_UNREADABLE && st[0x14] == FONTOUT_OK &&
		  st[0x15] == FONTOUT_UNREADABLE,
	      "composite statuses");
	free(answer(&f, '@', 8, &len, st)); /* '@' and 'E'..'G' are not in the fixture */
	check(st[0] == FONTOUT_MISSING && st[1] == FONTOUT_OK && st[5] == FONTOUT_MISSING,
	      "missing characters marked");
	check(fontout_write(&f, 'A', 0, &got, small, sizeof(small)) < 0 &&
		  fontout_write(&f, 'A', FONTOUT_MAX_CHARS + 1, &got, small, sizeof(small)) < 0 &&
		  fontout_write(&f, 0xffffffffu, 2, &got, small, sizeof(small)) < 0,
	      "bad runs refused");
	long one = fontout_write(&f, 'A', 1, &got, small, sizeof(small));

	check(one > 0 && fontout_write(&f, 'A', 1, &got, small, (usize)one - 1) < 0,
	      "an answer that does not fit refused");

	/* 'A' (tri) alone: header, then record at 20: points at 20 + 14 + 2 = 36. */
	unsigned char *t = answer(&f, 'A', 1, &len, NULL);
	struct fontout_header h;

	check(len == 20 + 14 + 2 + 3 * 5, "one triangle's answer size");
	check(!fontout_check(t, (usize)len, 'B', 1, &h, &got), "wrong first character refused");
	check(!fontout_check(t, (usize)len, 'A', 2, &h, &got), "wrong count refused");
	for (long n = 0; n < len; n++)
		check(!fontout_check(t, (usize)n, 'A', 1, &h, &got), "shortened answer refused");
	refused(t, len, 'A', 1, 0, 'X', "bad magic refused");
	refused(t, len, 'A', 1, 4, (u8)(len - 1), "byte count short of the records refused");
	unsigned char *u = malloc((size_t)len);

	memcpy(u, t, (size_t)len);
	u[12] = 15; /* little-endian: 15 */
	u[13] = 0;
	check(!fontout_check(u, (usize)len, 'A', 1, &h, &got), "units per em under 16 refused");
	u[12] = 16;
	check(fontout_check(u, (usize)len, 'A', 1, &h, &got), "units per em of 16 read");
	free(u);
	refused(t, len, 'A', 1, 24, 3, "unknown status refused");
	refused(t, len, 'A', 1, 24, FONTOUT_UNREADABLE, "unreadable glyph with points refused");
	refused(t, len, 'A', 1, 25, 1, "padding not zero refused");
	refused(t, len, 'A', 1, 34, 1, "last contour not ending at the last point refused");
	refused(t, len, 'A', 1, 45, 2, "a point neither on nor off the curve refused");
	refused(t, len, 'A', 1, 40, 0, "contour starting off the curve refused");
	/* Points 1 and 2 both off: no two control points in a row. */
	unsigned char *c = malloc((size_t)len);

	memcpy(c, t, (size_t)len);
	c[45] = c[50] = 0;
	check(!fontout_check(c, (usize)len, 'A', 1, &h, &got), "two control points refused");
	c[50] = 1;
	check(fontout_check(c, (usize)len, 'A', 1, &h, &got), "one control point read");
	free(c);
	/* Four points (and the contour ending at the fourth) in a buffer holding three: the
	 * record runs past the answer and must be refused before any of it is read. */
	c = malloc((size_t)len);
	memcpy(c, t, (size_t)len);
	c[32] = 4;
	c[34] = 3;
	check(!fontout_check(c, (usize)len, 'A', 1, &h, &got), "record past the answer refused");
	free(c);
	/* One byte more than the records, counted in the header: refused. */
	c = malloc((size_t)len + 1);
	memcpy(c, t, (size_t)len);
	c[len] = 0;
	c[4] = (unsigned char)(len + 1);
	check(!fontout_check(c, (usize)len + 1, 'A', 1, &h, &got),
	      "bytes after the records refused");
	free(c);
	/* Two contours whose ends do not rise: 'D' (offstart) has ends 2 and 5. */
	unsigned char *dd = answer(&f, 'D', 1, &len, NULL);

	refused(dd, len, 'D', 1, 34, 5, "contour ends not rising refused");
	free(dd);
	free(t);
	free(a);
}

static u32 rng = 0x9e3779b9u;

static u32 next(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

/* Every shortened copy and random changes, each copy exactly its size. */
static void fuzz(const unsigned char *a, long len, u32 first, u32 count, u32 rounds)
{
	struct fontout_header h;

	for (long n = 0; n < len; n++) {
		unsigned char *c = malloc(n ? (size_t)n : 1);

		memcpy(c, a, (size_t)n);
		check(!fontout_check(c, (usize)n, first, count, &h, &got),
		      "shortened copy refused");
		free(c);
	}
	for (u32 r = 0; r < rounds; r++) {
		unsigned char *c = malloc((size_t)len);

		memcpy(c, a, (size_t)len);
		for (u32 k = 1 + next() % 6; k--;) {
			u32 at = next() % (u32)len, kind = next() % 4;

			c[at] = kind == 0   ? 0xff
				: kind == 1 ? 0
					    : (unsigned char)(c[at] ^ (1u << next() % 8));
		}
		if (fontout_check(c, (usize)len, first, count, &h, &got))
			check(h.bytes <= (u32)len, "accepted answer within its buffer");
		free(c);
	}
}

static void test_font(const unsigned char *d, size_t dlen)
{
	struct ttf_font f;
	long len;

	check(ttf_open(&f, d, dlen), "font opens");
	unsigned char *a = answer(&f, 0x20, 95, &len, NULL);

	if (a) {
		fuzz(a, len < 4000 ? len : 4000, 0x20, 95, 0); /* the refusals only */
		free(a);
	}
}

int main(int argc, char **argv)
{
	size_t flen, glen;
	long len;
	struct ttf_font f;

	if (argc != 3) {
		puts("usage: fontout_test FIXTURE.ttf FONT.ttf");
		return 2;
	}
	unsigned char *fix = load(argv[1], &flen), *font = load(argv[2], &glen);

	test_fixture(fix, flen);
	test_font(font, glen);
	if (ttf_open(&f, fix, flen)) {
		unsigned char *a = answer(&f, 0x40, 0x10, &len, NULL);

		if (a) {
			fuzz(a, len, 0x40, 0x10, 30000);
			free(a);
		}
	}
	free(fix);
	free(font);
	if (failures) {
		printf("fontout_test: %d failures\n", failures);
		return 1;
	}
	puts("fontout_test: all passed");
	return 0;
}
