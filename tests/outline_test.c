/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the outline filler (lib/outline.c), run by tests/outline_test.sh: exact
 * coverage of squares on and off the pixel grid, the area of triangles and of a circle
 * made of curves, the same coverage whichever way contours turn, holes, overlapping
 * contours counted once, cut-off edges, and every glyph of a real font (Wyrm Sans and
 * Serif Bold from tools/mkfont.c, read by lib/ttf.c) against a slow reference that tests
 * 16 x 16 points in each pixel for winding; random outlines must stay in range under the
 * sanitizers. Usage: outline_test SANS.ttf SERIF_BOLD.ttf
 */

#include "lib/outline.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W	96
#define H	96
/* pi: glibc's strict C17 mode has no M_PI. */
#define TEST_PI 3.14159265358979323846

static int failures;
static u8 alpha[W * H], ref[W * H];
static s32 acc[(W + 2) * H];
static struct ttf_outline o;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("outline_test: %s\n", what);
		failures++;
	}
}

static void start(void)
{
	o.npoints = o.ncontours = 0;
}

static void pt(s32 x, s32 y, bool on)
{
	o.pt[o.npoints++] = (struct ttf_point){(s16)x, (s16)y, on};
}

static void close_contour(void)
{
	o.end[o.ncontours++] = (u16)(o.npoints - 1);
}

/* Axis-aligned box, turning one way or the other. */
static void box(s32 x0, s32 y0, s32 x1, s32 y1, bool cw)
{
	if (cw) {
		pt(x0, y0, 1), pt(x0, y1, 1), pt(x1, y1, 1), pt(x1, y0, 1);
	} else {
		pt(x0, y0, 1), pt(x1, y0, 1), pt(x1, y1, 1), pt(x0, y1, 1);
	}
	close_contour();
}

static long total(const u8 *a)
{
	long t = 0;

	for (int i = 0; i < W * H; i++)
		t += a[i];
	return t;
}

/* 1 unit = 1 pixel: 64 units per em at 64 pixels; origin at (8, 88) pixels. */
static bool fill(s32 ox_sub, s32 oy_sub)
{
	return outline_fill(&o, 64, 64, 8 * 256 + ox_sub, 88 * 256 + oy_sub, alpha, acc, W, H);
}

static void test_boxes(void)
{
	start();
	box(0, 0, 10, 10, true);
	check(fill(0, 0), "box drawn");
	/* Pixels x 8..17, y 78..87 full; everything else empty. */
	bool ok = true;

	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			ok = ok &&
			     alpha[y * W + x] == (x >= 8 && x < 18 && y >= 78 && y < 88 ? 255 : 0);
	check(ok, "box on the grid exact");
	/* Half a pixel right: the edge columns half covered. */
	check(fill(128, 0), "box drawn half a pixel over");
	check(alpha[80 * W + 8] == 128 && alpha[80 * W + 18] == 128 && alpha[80 * W + 9] == 255 &&
		  alpha[80 * W + 7] == 0,
	      "half-pixel edges half covered");
	check(total(alpha) == 10L * 255 * 9 + 2 * 10 * 128, "half-pixel box area");
	/* A quarter pixel down and right: corners a sixteenth... (1/4 x 3/4 etc.). */
	check(fill(64, 64), "box drawn a quarter over");
	check(labs(total(alpha) - 100L * 255) <= 40, "quarter-pixel box keeps its area");
	/* Reversed turning: the same. */
	u8 cw[W * H];

	memcpy(cw, alpha, sizeof(cw));
	start();
	box(0, 0, 10, 10, false);
	fill(64, 64);
	check(!memcmp(cw, alpha, sizeof(cw)), "either turning gives the same coverage");
	/* A hole (inner box turning the other way) is empty; the same turning twice
	 * (overlap) counts once. */
	start();
	box(0, 0, 20, 20, true);
	box(5, 5, 15, 15, false);
	fill(0, 0);
	check(alpha[(88 - 10) * W + 18] == 0 && alpha[(88 - 2) * W + 10] == 255, "hole empty");
	start();
	box(0, 0, 20, 20, true);
	box(5, 5, 15, 15, true);
	fill(0, 0);
	check(alpha[(88 - 10) * W + 18] == 255 && total(alpha) == 400L * 255,
	      "overlap counted once");
	/* Off the map on every side: only the part inside, no writes outside (ASan). */
	start();
	box(-20, -20, 100, 100, true);
	check(fill(0, 0), "box larger than the map drawn");
	check(total(alpha) == (long)W * H * 255, "map fully covered");
	start();
	box(-500, 0, -400, 10, true);
	fill(0, 0);
	check(total(alpha) == 0, "box left of the map leaves it empty");
}

static void test_shapes(void)
{
	/* Right triangle 40 x 40: area 800 pixels. */
	start();
	pt(0, 0, 1), pt(0, 40, 1), pt(40, 0, 1);
	close_contour();
	fill(37, 91);
	check(labs(total(alpha) - 800L * 255) <= 255, "triangle area");
	/* Circle of radius 30 from 8 quadratic arcs (control points at r / cos 22.5). */
	start();
	double r = 30, rc = r / cos(TEST_PI / 8);

	for (int k = 0; k < 8; k++) {
		double a = k * TEST_PI / 4, b = a + TEST_PI / 8;

		pt(40 + (s32)lround(r * cos(a)), 40 + (s32)lround(r * sin(a)), 1);
		pt(40 + (s32)lround(rc * cos(b)), 40 + (s32)lround(rc * sin(b)), 0);
	}
	close_contour();
	fill(0, 0);
	/* The exact area of the shape drawn (its points are whole units, so a little under
	 * pi r^2), by Green's theorem over the curves cut very fine. */
	double area = total(alpha) / 255.0, want = 0;

	for (u32 k = 0; k < 8; k++) {
		const struct ttf_point *p0 = &o.pt[2 * k], *p1 = &o.pt[2 * k + 1],
				       *p2 = &o.pt[(2 * k + 2) % 16];

		for (int t = 0; t < 1000; t++) {
			double u = t / 1000.0, v = (t + 1) / 1000.0;
			double x0 = (1 - u) * (1 - u) * p0->x + 2 * u * (1 - u) * p1->x +
				    u * u * p2->x,
			       y0 = (1 - u) * (1 - u) * p0->y + 2 * u * (1 - u) * p1->y +
				    u * u * p2->y,
			       x1 = (1 - v) * (1 - v) * p0->x + 2 * v * (1 - v) * p1->x +
				    v * v * p2->x,
			       y1 = (1 - v) * (1 - v) * p0->y + 2 * v * (1 - v) * p1->y +
				    v * v * p2->y;

			want += (x0 * y1 - x1 * y0) / 2;
		}
	}
	if (fabs(area - want) / want >= 0.01)
		printf("outline_test: circle area %.1f, exact %.1f\n", area, want);
	check(fabs(area - want) / want < 0.01 && fabs(want - TEST_PI * r * r) / want < 0.02,
	      "circle of curves within 1% of its exact area");
}

/* The reference: 16 x 16 points per pixel, each inside if its winding (crossings of a
 * ray to the right, by the curve cut into 64 pieces) is not 0. */
static void reference(const struct ttf_outline *g, u32 upem, u32 size, double ox, double oy)
{
	static double ex[8192][4];
	int ne = 0;

	for (u32 k = 0, s = 0; k < g->ncontours; s = g->end[k++] + 1u) {
		u32 e = g->end[k];
		double cx = ox + g->pt[s].x * (double)size / upem,
		       cy = oy - g->pt[s].y * (double)size / upem;

		for (u32 i = s + 1; i <= e + 1; i++) {
			const struct ttf_point *p = &g->pt[i <= e ? i : s];
			double px = ox + p->x * (double)size / upem,
			       py = oy - p->y * (double)size / upem;

			if (p->on) {
				ex[ne][0] = cx, ex[ne][1] = cy, ex[ne][2] = px, ex[ne][3] = py,
				ne++;
				cx = px, cy = py;
				continue;
			}
			const struct ttf_point *q = &g->pt[i + 1 <= e ? i + 1 : s];
			double qx = ox + q->x * (double)size / upem,
			       qy = oy - q->y * (double)size / upem;

			for (int t = 1; t <= 64; t++) {
				double u = t / 64.0,
				       nx = (1 - u) * (1 - u) * cx + 2 * u * (1 - u) * px +
					    u * u * qx,
				       ny = (1 - u) * (1 - u) * cy + 2 * u * (1 - u) * py +
					    u * u * qy;
				double lx = t == 1 ? cx : ex[ne - 1][2],
				       ly = t == 1 ? cy : ex[ne - 1][3];

				ex[ne][0] = lx, ex[ne][1] = ly, ex[ne][2] = nx, ex[ne][3] = ny,
				ne++;
			}
			cx = qx, cy = qy;
			i++;
		}
	}
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			int in = 0;

			for (int sy = 0; sy < 16; sy++)
				for (int sx = 0; sx < 16; sx++) {
					double X = x + (sx + 0.5) / 16, Y = y + (sy + 0.5) / 16;
					int wind = 0;

					for (int i = 0; i < ne; i++) {
						double y0 = ex[i][1], y1 = ex[i][3];

						if ((y0 <= Y) != (y1 <= Y)) {
							double xc =
							    ex[i][0] + (Y - y0) / (y1 - y0) *
									   (ex[i][2] - ex[i][0]);

							if (xc > X)
								wind += y1 > y0 ? 1 : -1;
						}
					}
					in += wind != 0;
				}
			ref[y * W + x] = (u8)((in * 255 + 128) / 256);
		}
}

static unsigned char *load(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	unsigned char *p;

	if (!f || fseek(f, 0, SEEK_END) || (*len = (size_t)ftell(f)) == 0 ||
	    fseek(f, 0, SEEK_SET) || !(p = malloc(*len)) || fread(p, 1, *len, f) != *len) {
		printf("outline_test: cannot read %s\n", path);
		exit(1);
	}
	fclose(f);
	return p;
}

/* Every printable glyph at 64 pixels per em, a third of a pixel off the grid: mean
 * difference from the reference under 1 level, no pixel more than 24 levels off. */
static void test_font(const char *path)
{
	size_t len;
	unsigned char *d = load(path, &len);
	struct ttf_font f;
	double worst_mean = 0;
	int worst = 0;
	char what[160];

	check(ttf_open(&f, d, len), "font opens");
	for (u32 c = 0x21; c <= 0x7e; c++) {
		if (!ttf_glyph(&f, ttf_glyph_index(&f, c), &o))
			continue;
		s32 ox = 8 * 256 + 85, oy = 76 * 256 + 85;

		check(outline_fill(&o, f.units_per_em, 64, ox, oy, alpha, acc, W, H),
		      "glyph drawn");
		reference(&o, f.units_per_em, 64, ox / 256.0, oy / 256.0);
		long diff = 0;
		int most = 0;

		for (int i = 0; i < W * H; i++) {
			int dd = abs(alpha[i] - ref[i]);

			diff += dd;
			most = dd > most ? dd : most;
		}
		double mean = (double)diff / (W * H);

		worst_mean = mean > worst_mean ? mean : worst_mean;
		worst = most > worst ? most : worst;
		snprintf(what, sizeof(what),
			 "%s U+%04X: mean %.2f, worst %d levels from the reference", path, c, mean,
			 most);
		check(mean < 1.0 && most <= 24, what);
	}
	printf("outline_test: %s: worst mean %.3f, worst pixel %d levels\n", path, worst_mean,
	       worst);
	free(d);
}

static u32 rng = 0x1234567u;

static u32 next(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

/* Random outlines in our form, anywhere in the coordinate range, at random sizes and
 * origins: they must draw (or be refused) without leaving the map or the working space,
 * and refused ones must leave alpha as it was. */
static void test_random(void)
{
	for (int r = 0; r < 3000; r++) {
		start();
		u32 nc = 1 + next() % 4;

		for (u32 k = 0; k < nc; k++) {
			u32 n = 1 + next() % 12;
			bool prev_on = false;

			for (u32 i = 0; i < n; i++) {
				bool on = i == 0 || prev_on ? (next() % 3 != 0) : true;
				s32 range = r % 3 == 0 ? 65536 : 200;

				if (i == 0)
					on = true;
				pt((s32)(next() % (u32)range) - range / 2,
				   (s32)(next() % (u32)range) - range / 2, on);
				prev_on = on;
			}
			close_contour();
		}
		u32 upem = 16 + next() % 2048, size = 1 + next() % OUTLINE_MAX_SIZE;
		s32 ox = (s32)(next() % 100000) - 50000, oy = (s32)(next() % 100000) - 50000;

		memset(alpha, 0x5a, sizeof(alpha));
		if (!outline_fill(&o, upem, size, ox, oy, alpha, acc, W, H))
			check(alpha[0] == 0x5a && alpha[W * H - 1] == 0x5a,
			      "refused outline left alpha");
	}
	start();
	pt(0, 0, 0), pt(10, 0, 1), pt(10, 10, 1);
	close_contour();
	check(!fill(0, 0), "contour starting off the curve refused");
	start();
	pt(0, 0, 1), pt(5, 0, 0), pt(10, 5, 0), pt(10, 10, 1);
	close_contour();
	check(!fill(0, 0), "two control points in a row refused");
	start();
	box(0, 0, 10, 10, true);
	check(!outline_fill(&o, 64, 0, 0, 0, alpha, acc, W, H) &&
		  !outline_fill(&o, 64, OUTLINE_MAX_SIZE + 1, 0, 0, alpha, acc, W, H) &&
		  !outline_fill(&o, 15, 64, 0, 0, alpha, acc, W, H) &&
		  !outline_fill(&o, 64, 64, OUTLINE_MAX_ORIGIN + 1, 0, alpha, acc, W, H) &&
		  !outline_fill(&o, 64, 64, 0, 0, alpha, acc, 0, H),
	      "bad sizes, origins and maps refused");
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		puts("usage: outline_test SANS.ttf SERIF_BOLD.ttf");
		return 2;
	}
	test_boxes();
	test_shapes();
	test_random();
	test_font(argv[1]);
	test_font(argv[2]);
	if (failures) {
		printf("outline_test: %d failures\n", failures);
		return 1;
	}
	puts("outline_test: all passed");
	return 0;
}
