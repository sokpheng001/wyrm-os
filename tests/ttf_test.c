/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the TrueType reader (lib/ttf.c), run by tests/ttf_test.sh: the fixture
 * font from tests/ttf_fixture.py (curves with implied points, a contour of only control
 * points, one starting with a control point, an empty glyph, composite glyphs moved,
 * scaled, mirrored, turned, nested and placed by points, and broken ones; short loca), the
 * Wyrm OS fonts from tools/mkfont.c against fontTools' reading of them (long loca), and
 * fuzzing: every shortened copy of the fixture and thousands of randomly changed copies
 * of both, each read in full; under the sanitizers no read may leave the file.
 * Usage: ttf_test FIXTURE.ttf FONT.ttf FONT_POINTS.txt
 */

#include "lib/ttf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("ttf_test: %s\n", what);
		failures++;
	}
}

static unsigned char *load(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	unsigned char *p;

	if (!f || fseek(f, 0, SEEK_END) || (*len = (size_t)ftell(f)) == 0 ||
	    fseek(f, 0, SEEK_SET) || !(p = malloc(*len)) || fread(p, 1, *len, f) != *len) {
		printf("ttf_test: cannot read %s\n", path);
		exit(1);
	}
	fclose(f);
	return p;
}

static struct ttf_outline o;

/* The outline, as "x,y,on ..." with "|" between contours. */
static const char *text(const struct ttf_outline *g)
{
	static char s[65536];
	size_t n = 0;

	s[0] = 0;
	for (u32 k = 0, c = 0; k < g->npoints; k++) {
		n += (size_t)snprintf(s + n, sizeof(s) - n, "%s%d,%d,%d", k ? " " : "", g->pt[k].x,
				      g->pt[k].y, g->pt[k].on);
		if (c < g->ncontours && k == g->end[c] && k + 1 < g->npoints) {
			n += (size_t)snprintf(s + n, sizeof(s) - n, " |");
			c++;
		}
	}
	return s;
}

static void expect(const struct ttf_font *f, u32 c, const char *want, u16 adv)
{
	char what[200];
	u32 g = ttf_glyph_index(f, c);

	snprintf(what, sizeof(what), "U+%04X outline", c);
	if (!ttf_glyph(f, g, &o)) {
		check(false, what);
		return;
	}
	if (strcmp(text(&o), want)) {
		printf("ttf_test: U+%04X: got  %s\n          want %s\n", c, text(&o), want);
		failures++;
	}
	check(o.advance == adv, "advance");
}

/* The fixture's composite glyphs, from U+0100 on; advances 600 + 10 per glyph number. */
static void test_composites(const struct ttf_font *f)
{
	expect(f, 0x100, "0,0,1 500,700,1 1000,0,1", 660);
	/* tri moved by (100, -50); curve halved, then moved by (300, 0), not scaled. */
	expect(f, 0x101,
	       "100,-50,1 600,650,1 1100,-50,1 | 300,0,1 300,250,0 425,375,1 550,500,0 800,500,1",
	       670);
	/* Mirrored and moved back; USE_MY_METRICS takes tri's advance. */
	expect(f, 0x102, "1000,0,1 500,700,1 0,0,1", 620);
	/* ring 1.5 wide and half as high, its implied points worked out after scaling. */
	expect(f, 0x103, "0,25,1 0,0,0 75,0,1 150,0,0 150,25,1 150,50,0 75,50,1 0,50,0", 690);
	/* Nested: comp moved by (10, 20); "moved" halved with its offset (100, 100) halved
	 * too, the implied point between (200, 175) and (325, 300) found after it all. */
	expect(f, 0x104,
	       "10,20,1 510,720,1 1010,20,1 | 100,25,1 350,375,1 600,25,1 | 200,50,1 200,175,0 "
	       "262,237,1 325,300,0 450,300,1",
	       700);
	/* ring's point 0 put on tri's point 1, (500, 700). */
	expect(f, 0x105,
	       "0,0,1 500,700,1 1000,0,1 | 500,750,1 500,700,0 550,700,1 600,700,0 600,750,1 "
	       "600,800,0 550,800,1 500,800,0",
	       710);
	check(!ttf_glyph(f, ttf_glyph_index(f, 0x106), &o), "glyph made of itself refused");
	/* Turned a quarter: x' = -y, y' = x. */
	expect(f, 0x107, "0,0,1 -700,500,1 0,1000,1", 730);
	/* Halved, halves rounded up: -2.5 to -2, -0.5 to 0, -4.5 to -4. */
	expect(f, 0x108, "5,5,1 10,0,1 0,0,0 | -2,-2,1 0,-4,1 -4,-4,1", 740);
	check(!ttf_glyph(f, ttf_glyph_index(f, 0x109), &o),
	      "point matched past the glyph so far refused");
	/* deepK holds deep(K-1) moved by (1, 0), deep1 holds tri: 8 composites deep reads,
	 * 9 is refused. */
	expect(f, 0x111, "7,0,1 507,700,1 1007,0,1", 830);
	check(!ttf_glyph(f, ttf_glyph_index(f, 0x112), &o), "composites nested too deep refused");
	/* 31 x 32 + 31 = 1023 components read; 32 x 32 + 32 = 1056 refused. */
	check(ttf_glyph(f, ttf_glyph_index(f, 0x114), &o) && o.npoints == 0 && o.advance == 860,
	      "1023 components read");
	check(!ttf_glyph(f, ttf_glyph_index(f, 0x115), &o), "1056 components refused");
}

static void test_fixture(const unsigned char *d, size_t len)
{
	struct ttf_font f;

	check(ttf_open(&f, d, len), "fixture opens");
	check(f.num_glyphs == 28 && f.units_per_em == 1000 && !f.long_loca, "fixture header");
	check(f.ascent == 800 && f.descent == -200, "fixture line metrics");
	/* .notdef, space, tri, curve, ring, offstart, comp: advances 600 + 10 each. */
	check(ttf_glyph_index(&f, 'A') == 2 && ttf_glyph_index(&f, 'b') == 2 &&
		  ttf_glyph_index(&f, 0x4e00) == 2 && ttf_glyph_index(&f, 'a') == 4,
	      "character map");
	check(ttf_glyph_index(&f, 'Z') == 0 && ttf_glyph_index(&f, 0x10000) == 0 &&
		  ttf_glyph_index(&f, 0xffff) == 0,
	      "missing characters give glyph 0");
	expect(&f, 'A', "0,0,1 500,700,1 1000,0,1", 620);
	/* Two control points: the on-curve point between them made explicit. */
	expect(&f, 'B', "0,0,1 0,500,0 250,750,1 500,1000,0 1000,1000,1", 630);
	/* Only control points: started at the point implied between the last and first. */
	expect(&f, 'C', "0,50,1 0,0,0 50,0,1 100,0,0 100,50,1 100,100,0 50,100,1 0,100,0", 640);
	/* A contour starting with a control point starts at its first on-curve point. */
	expect(&f, 'D', "10,10,1 20,0,1 0,0,0 | -5,-5,1 -1,-9,1 -9,-9,1", 650);
	check(ttf_glyph(&f, 1, &o) && o.npoints == 0 && o.ncontours == 0 && o.advance == 610,
	      "space: no outline");
	check(!ttf_glyph(&f, 28, &o) && !ttf_glyph(&f, 0xffffffffu, &o),
	      "bad glyph numbers refused");
	test_composites(&f);
}

/* Our own font against fontTools' points: lines "code advance npoints x,y,on ... | ...". */
static void test_font(const unsigned char *d, size_t len, const char *points)
{
	struct ttf_font f;
	FILE *p = fopen(points, "r");
	static char line[65536];
	int n = 0;

	check(ttf_open(&f, d, len), "font opens");
	check(f.num_glyphs == 96 && f.units_per_em == 1800 && f.long_loca, "font header");
	while (p && fgets(line, sizeof(line), p)) {
		unsigned c, adv;
		int at = 0;

		if (sscanf(line, "%u %u %n", &c, &adv, &at) != 2)
			break;
		line[strcspn(line, "\n")] = 0;
		u32 g = ttf_glyph_index(&f, c);

		if (g != c - 31 || !ttf_glyph(&f, g, &o) || o.advance != adv ||
		    strcmp(text(&o), line + at)) {
			printf("ttf_test: font glyph U+%04X differs from fontTools\n", c);
			failures++;
		}
		n++;
	}
	check(n == 95, "font points file read");
	if (p)
		fclose(p);
}

static u32 rng = 0x2545f491u;

static u32 next(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

/* Everything the reader can be asked, on a copy exactly len bytes long. */
static void read_all(const unsigned char *src, size_t len)
{
	unsigned char *d = malloc(len ? len : 1);
	struct ttf_font f;

	memcpy(d, src, len);
	if (ttf_open(&f, d, len)) {
		for (u32 c = 0; c < 0x10000; c += 1 + (c > 0x200 ? 61 : 0))
			(void)ttf_glyph_index(&f, c);
		for (u32 g = 0; g < f.num_glyphs + 2u; g++)
			if (ttf_glyph(&f, g, &o)) {
				bool ok =
				    o.npoints <= TTF_MAX_POINTS && o.ncontours <= TTF_MAX_CONTOURS;

				for (u32 k = 0; ok && k < o.ncontours; k++)
					ok = o.end[k] < o.npoints &&
					     (k == 0 || o.end[k] > o.end[k - 1]);
				/* Our form: every contour starts on the curve, no two controls
				 * follow. */
				for (u32 k = 0, s = 0; ok && k < o.ncontours; s = o.end[k++] + 1u) {
					ok = o.pt[s].on;
					for (u32 i = s + 1; ok && i <= o.end[k]; i++)
						ok = o.pt[i].on || o.pt[i - 1].on;
				}
				check(ok, "fuzzed outline breaks the outline form");
			}
	}
	free(d);
}

/*
 * One glyph's data alone at the very end of an exactly sized copy (behind a two-entry
 * long loca and one metric), so under the sanitizers any read past the glyph is caught:
 * each glyph of f at every length from none to all of it must be refused or read within
 * it, and the whole glyph read the same as in the font.
 */
static bool read_alone(const unsigned char *g, u32 len, struct ttf_outline *out)
{
	unsigned char *d = malloc(12 + (size_t)len + 1);
	struct ttf_font f = {0};

	memset(d, 0, 12);
	d[7] = (unsigned char)len; /* loca: 0, len (long) */
	d[6] = (unsigned char)(len >> 8);
	memcpy(d + 12, g, len);
	f.data = d;
	f.len = 12 + (size_t)len;
	f.loca = 0;
	f.hmtx = 8;
	f.glyf = 12;
	f.glyf_len = len;
	f.num_glyphs = 1;
	f.num_hmetrics = 1;
	f.long_loca = true;
	bool ok = ttf_glyph(&f, 0, out);

	free(d);
	return ok;
}

static void test_alone(const unsigned char *d, size_t len)
{
	static struct ttf_outline whole;
	struct ttf_font f;
	char what[100];

	if (!ttf_open(&f, d, len))
		return;
	for (u32 g = 0; g < f.num_glyphs; g++) {
		const u8 *l = d + f.loca;
		u32 a = f.long_loca ? (u32)l[4 * g] << 24 | (u32)l[4 * g + 1] << 16 |
					  (u32)l[4 * g + 2] << 8 | l[4 * g + 3]
				    : 2u * ((u32)l[2 * g] << 8 | l[2 * g + 1]);
		u32 b = f.long_loca ? (u32)l[4 * g + 4] << 24 | (u32)l[4 * g + 5] << 16 |
					  (u32)l[4 * g + 6] << 8 | l[4 * g + 7]
				    : 2u * ((u32)l[2 * g + 2] << 8 | l[2 * g + 3]);
		bool in_font = ttf_glyph(&f, g, &whole);
		/* Alone, a composite glyph's components are itself or past the last glyph. */
		bool comp = b - a >= 2 && (d[f.glyf + a] & 0x80);

		for (u32 n = 0; n <= b - a; n++)
			(void)read_alone(d + f.glyf + a, n, &o);
		snprintf(what, sizeof(what), "glyph %u read alone differs", g);
		bool alone = read_alone(d + f.glyf + a, b - a, &o);

		check(comp ? !alone
			   : alone == in_font && (!in_font || !strcmp(text(&o), text(&whole))),
		      what);
	}
	/* Three points, on the curve, every coordinate the same as before (no bytes): with
	 * the flag repeated twice it reads; repeated past the last point, or with a reserved
	 * flag bit, it is refused. */
	unsigned char g3[] = {0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x39, 2};

	check(read_alone(g3, sizeof(g3), &o) && o.npoints == 3, "repeated flag read");
	g3[15] = 3;
	check(!read_alone(g3, sizeof(g3), &o), "flag repeated past the points refused");
	g3[15] = 2;
	g3[14] = 0xb9;
	check(!read_alone(g3, sizeof(g3), &o), "reserved flag bit refused");
}

static void fuzz(const unsigned char *d, size_t len, u32 rounds, bool every_cut)
{
	unsigned char *m = malloc(len);

	for (size_t cut = 0; cut < len; cut += every_cut ? 1 : 1 + next() % 97)
		read_all(d, cut);
	for (u32 r = 0; r < rounds; r++) {
		memcpy(m, d, len);
		for (u32 k = 1 + next() % 8; k--;) {
			size_t at = next() % len;
			/* Mostly small changes, sometimes the extremes that break sizes. */
			u32 kind = next() % 4;

			m[at] = kind == 0   ? 0xff
				: kind == 1 ? 0
					    : (unsigned char)(m[at] ^ (1u << next() % 8));
		}
		read_all(m, len);
	}
	free(m);
}

int main(int argc, char **argv)
{
	size_t flen, glen;

	if (argc != 4) {
		puts("usage: ttf_test FIXTURE.ttf FONT.ttf FONT_POINTS.txt");
		return 2;
	}
	unsigned char *fix = load(argv[1], &flen), *font = load(argv[2], &glen);

	test_fixture(fix, flen);
	test_font(font, glen, argv[3]);
	check(!ttf_open(&(struct ttf_font){0}, fix, 11), "a file shorter than its header refused");
	test_alone(fix, flen);
	test_alone(font, glen);
	fuzz(fix, flen, 20000, true);
	fuzz(font, glen, 3000, false);
	free(fix);
	free(font);
	if (failures) {
		printf("ttf_test: %d failures\n", failures);
		return 1;
	}
	puts("ttf_test: all passed");
	return 0;
}
