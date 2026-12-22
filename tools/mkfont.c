/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Builds a Wyrm OS font as a TrueType file (.ttf) for other systems, from the same
 * stroke data the kernel draws with (lib/stroke_font.c, lib/stroke.c): each glyph's
 * outline is traced around the ink the kernel's strokes cover, as contours that never
 * overlap (see build). Layout from the OpenType
 * specification 1.9 (Microsoft), tables head, hhea, maxp, OS/2, hmtx, cmap (format 4),
 * loca, glyf, name and post.
 *
 * Usage: mkfont sans|rounded|serif|simple regular|bold OUT.ttf
 */

#include "lib/stroke.h"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

/* Design units: a tenth of a stroke-font unit is UNIT font units; the baseline lies at
 * stroke y = BASELINE (tenths). */
#define UNITS_PER_EM 1800
#define UNIT	     10
#define BASELINE     180
#define ASCENT	     1300 /* stroke y = 5: the tops of b, d, f, h, k, l */
#define DESCENT	     400  /* stroke y = 22: the bottoms of g, j, p, q, y */
#define LINE_GAP     200
#define CAP_HEIGHT   1200
#define X_HEIGHT     800
#define VERSION	     "1.000"
#define FONT_DATE    3880569600UL /* 2026-12-21 00:00 UTC, from 1904-01-01 */

#define NGLYPHS	 (STROKE_LAST - STROKE_FIRST + 2) /* .notdef, then space to '~' */
#define MAX_PTS	 8192
#define MAX_CONT 512

static const struct {
	const char *key, *name, *ps;
	const struct stroke_family *fam;
} families[] = {
    {"sans", "Wyrm Sans", "WyrmSans", &stroke_wyrm_sans},
    {"rounded", "Wyrm Rounded", "WyrmRounded", &stroke_wyrm_rounded},
    {"serif", "Wyrm Serif", "WyrmSerif", &stroke_wyrm_serif},
    {"simple", "Wyrm Simple", "WyrmSimple", &stroke_wyrm_simple},
};

/* ---- output buffer, big-endian ---- */

struct buf {
	unsigned char *p;
	size_t n, cap;
};

static void put8(struct buf *b, unsigned v)
{
	if (b->n == b->cap) {
		b->cap = b->cap ? 2 * b->cap : 4096;
		b->p = realloc(b->p, b->cap);
		if (!b->p) {
			fprintf(stderr, "mkfont: out of memory\n");
			exit(1);
		}
	}
	b->p[b->n++] = (unsigned char)v;
}

static void put16(struct buf *b, unsigned v)
{
	put8(b, v >> 8 & 0xff);
	put8(b, v & 0xff);
}

static void put32(struct buf *b, unsigned long v)
{
	put16(b, (unsigned)(v >> 16 & 0xffff));
	put16(b, (unsigned)(v & 0xffff));
}

static void set16(struct buf *b, size_t at, unsigned v)
{
	b->p[at] = (unsigned char)(v >> 8);
	b->p[at + 1] = (unsigned char)v;
}

static void set32(struct buf *b, size_t at, unsigned long v)
{
	set16(b, at, (unsigned)(v >> 16 & 0xffff));
	set16(b, at + 2, (unsigned)(v & 0xffff));
}

static void pad4(struct buf *b)
{
	while (b->n % 4)
		put8(b, 0);
}

static unsigned long checksum(const unsigned char *p, size_t n)
{
	unsigned long sum = 0;

	for (size_t i = 0; i < n; i += 4) {
		unsigned long w = 0;

		for (size_t k = 0; k < 4; k++)
			w = w << 8 | (i + k < n ? p[i + k] : 0);
		sum = (sum + w) & 0xffffffffu;
	}
	return sum;
}

/* ---- outlines ---- */

struct glyph {
	int x[MAX_PTS], y[MAX_PTS];
	int end[MAX_CONT];
	int npts, ncont;
	int adv;
};

static void *alloc(size_t n)
{
	void *p = calloc(n, 1);

	if (!p) {
		fprintf(stderr, "mkfont: out of memory\n");
		exit(1);
	}
	return p;
}

static void point(struct glyph *g, double x, double y)
{
	if (g->npts == MAX_PTS) {
		fprintf(stderr, "mkfont: too many points in a glyph\n");
		exit(1);
	}
	g->x[g->npts] = (int)(x < 0 ? x - 0.5 : x + 0.5);
	g->y[g->npts] = (int)(y < 0 ? y - 0.5 : y + 0.5);
	g->npts++;
}

static void close_contour(struct glyph *g)
{
	if (g->ncont == MAX_CONT) {
		fprintf(stderr, "mkfont: too many contours in a glyph\n");
		exit(1);
	}
	g->end[g->ncont++] = g->npts - 1;
}

/*
 * The glyph's ink is the union of its stroke segments, each as lib/stroke.c covers it:
 * every point within half the stroke width of the segment, a joined end round and a free
 * end of a family with flat ends cut square. Its outline is traced on a grid
 * GRID font units apart (marching squares, the crossings placed by linear interpolation
 * of a function negative inside the ink and zero on its edge: W. E. Lorensen and H. E.
 * Cline, "Marching cubes: a high resolution 3D surface construction algorithm",
 * SIGGRAPH 1987, in two dimensions) and simplified to straight lines at most TOLERANCE
 * from it (D. H. Douglas and T. K. Peucker, "Algorithms for the reduction of the number
 * of points required to represent a digitized line or its caricature", Cartographica
 * 10(2), 1973). So each glyph is one set of contours that never overlap: the outer ones
 * clockwise, the holes counter-clockwise, as TrueType's rasterizers all expect.
 */
#define GRID	  2.0
#define TOLERANCE 0.75
#define GRID_DX	  0.371 /* the grid kept off whole units, so no sample lies on an edge */
#define GRID_DY	  0.293
#define MAX_SEGS  512
#define FAR	  1e9

struct seg {
	double ax, ay, bx, by, w;
	bool flat_a, flat_b;
};

static double hyp(double x, double y)
{
	return sqrt(x * x + y * y);
}

/* Negative inside the segment's ink, zero on its edge, positive outside. */
static double seg_dist(const struct seg *s, double px, double py)
{
	double dx = s->bx - s->ax, dy = s->by - s->ay, len = hyp(dx, dy);
	double qx = px - s->ax, qy = py - s->ay;

	if (len == 0)
		return hyp(qx, qy) - s->w; /* a dot */
	double u = (qx * dx + qy * dy) / len, v = (qx * dy - qy * dx) / len;

	v = v < 0 ? -v : v;
	if (u < 0)
		return s->flat_a ? (v - s->w > -u ? v - s->w : -u) : hyp(qx, qy) - s->w;
	if (u > len)
		return s->flat_b ? (v - s->w > u - len ? v - s->w : u - len)
				 : hyp(px - s->bx, py - s->by) - s->w;
	return v - s->w;
}

struct field {
	double x0, y0;
	int nx, ny;
	double *v; /* nx * ny samples, row by row from the bottom */
	int *next; /* per grid edge: the edge the outline goes on to, or -1 */
};

static double fx(const struct field *f, int i)
{
	return f->x0 + i * GRID;
}

static double fy(const struct field *f, int j)
{
	return f->y0 + j * GRID;
}

/* Edge key: 2 (j nx + i) for the one from sample (i, j) to (i + 1, j), plus 1 for the one
 * to (i, j + 1). Where the outline crosses it: */
static void crossing(const struct field *f, int key, double *x, double *y)
{
	int k = key / 2, i = k % f->nx, j = k / f->nx, up = key % 2;
	double a = f->v[k], b = f->v[k + (up ? f->nx : 1)], t = a / (a - b);

	*x = fx(f, i) + (up ? 0 : t * GRID);
	*y = fy(f, j) + (up ? t * GRID : 0);
}

/* Link each grid cell's piece of outline, from the edge where it enters the ink to the
 * one where it leaves (walking the cell's corners counter-clockwise), so the ink lies on
 * its right. */
static void link_cell(struct field *f, int i, int j)
{
	int c[4] = {j * f->nx + i, j * f->nx + i + 1, (j + 1) * f->nx + i + 1, (j + 1) * f->nx + i};
	int e[4] = {2 * c[0], 2 * c[1] + 1, 2 * c[3], 2 * c[0] + 1};
	bool in[4];
	int cross[4], n = 0;

	for (int m = 0; m < 4; m++)
		in[m] = f->v[c[m]] < 0;
	for (int m = 0; m < 4; m++)
		if (in[m] != in[(m + 1) % 4])
			cross[n++] = m;
	if (n == 2) {
		int from = in[(cross[0] + 1) % 4] ? cross[0] : cross[1];
		int to = from == cross[0] ? cross[1] : cross[0];

		f->next[e[from]] = e[to];
	} else if (n == 4) {
		/* A saddle: the cell's centre decides whether the ink corners join. */
		bool joined = f->v[c[0]] + f->v[c[1]] + f->v[c[2]] + f->v[c[3]] < 0;

		for (int m = 0; m < 4; m++)
			if (!in[m])
				f->next[e[m]] = e[joined ? (m + 3) % 4 : (m + 1) % 4];
	}
}

/* Douglas-Peucker: keep the point of x[a + 1 .. b - 1] farthest from the line a-b if it is
 * more than TOLERANCE from it, and do the same on either side of it. */
static void simplify(const double *x, const double *y, bool *keep, int a, int b)
{
	double dx = x[b] - x[a], dy = y[b] - y[a], len = hyp(dx, dy), best = 0;
	int far = -1;

	for (int k = a + 1; k < b; k++) {
		double d = len > 0 ? ((x[k] - x[a]) * dy - (y[k] - y[a]) * dx) / len
				   : hyp(x[k] - x[a], y[k] - y[a]);

		d = d < 0 ? -d : d;
		if (d > best) {
			best = d;
			far = k;
		}
	}
	if (far < 0 || best <= TOLERANCE)
		return;
	keep[far] = true;
	simplify(x, y, keep, a, far);
	simplify(x, y, keep, far, b);
}

/* Follow one outline from edge key start, simplify it and add it to the glyph. */
static void trace(struct glyph *g, struct field *f, int start, double *x, double *y, bool *keep,
		  int cap)
{
	int n = 0, far = 0;

	for (int key = start;;) {
		int to = f->next[key];

		if (to < 0 || n + 1 >= cap) {
			fprintf(stderr, "mkfont: broken outline\n");
			exit(1);
		}
		crossing(f, key, &x[n], &y[n]);
		keep[n++] = false;
		f->next[key] = -1;
		key = to;
		if (key == start)
			break;
	}
	/* Split at the point farthest from the first, so both halves are open lines. */
	for (int k = 1; k < n; k++)
		if (hyp(x[k] - x[0], y[k] - y[0]) > hyp(x[far] - x[0], y[far] - y[0]))
			far = k;
	x[n] = x[0];
	y[n] = y[0];
	keep[0] = keep[far] = true;
	simplify(x, y, keep, 0, far);
	simplify(x, y, keep, far, n);

	int first = g->npts;

	for (int k = 0; k < n; k++) {
		if (!keep[k])
			continue;
		point(g, x[k], y[k]);
		int m = g->npts - 1;

		/* Rounded to whole units, neighbours may meet: keep one. */
		if (m > first && g->x[m] == g->x[m - 1] && g->y[m] == g->y[m - 1])
			g->npts--;
	}
	while (g->npts - first > 1 && g->x[g->npts - 1] == g->x[first] &&
	       g->y[g->npts - 1] == g->y[first])
		g->npts--;
	if (g->npts - first < 3)
		g->npts = first; /* nothing left of it */
	else
		close_contour(g);
}

/* Glyph c's outlines from the family's strokes, half width hw (font units), its ink
 * moved shift tenths right. */
static void build(struct glyph *g, const struct stroke_family *fam, unsigned c, double hw,
		  int shift)
{
	static struct seg segs[MAX_SEGS];
	const unsigned char *p = fam->data + fam->start[c - STROKE_FIRST];
	int ns = 0;

	g->npts = g->ncont = 0;
	while (*p != STROKE_END_GLYPH) {
		double w = hw;

		if (*p == STROKE_HAIR) {
			w = hw / 2;
			p++;
		}
		const unsigned char *first = p;
		size_t n = 0;

		while (p[2 * n] != STROKE_END_LINE)
			n++;
		bool closed = n > 2 && first[0] == first[2 * n - 2] && first[1] == first[2 * n - 1];

		for (size_t i = 0; i + 1 < n; i++) {
			if (ns == MAX_SEGS) {
				fprintf(stderr, "mkfont: too many segments in a glyph\n");
				exit(1);
			}
			segs[ns++] = (struct seg){(first[2 * i] + shift) * UNIT,
						  (BASELINE - first[2 * i + 1]) * UNIT,
						  (first[2 * i + 2] + shift) * UNIT,
						  (BASELINE - first[2 * i + 3]) * UNIT,
						  w,
						  i == 0 && !closed && !fam->round_ends,
						  i + 2 == n && !closed && !fam->round_ends};
		}
		p = first + 2 * n + 1;
	}
	if (!ns)
		return;

	/* The grid: the segments' bounds, two samples beyond. */
	double x0 = FAR, y0 = FAR, x1 = -FAR, y1 = -FAR;

	for (int k = 0; k < ns; k++) {
		const struct seg *s = &segs[k];

		x0 = fmin(x0, fmin(s->ax, s->bx) - s->w);
		x1 = fmax(x1, fmax(s->ax, s->bx) + s->w);
		y0 = fmin(y0, fmin(s->ay, s->by) - s->w);
		y1 = fmax(y1, fmax(s->ay, s->by) + s->w);
	}
	struct field f;

	f.x0 = floor(x0) - 2 * GRID + GRID_DX;
	f.y0 = floor(y0) - 2 * GRID + GRID_DY;
	f.nx = (int)((x1 - f.x0) / GRID) + 3;
	f.ny = (int)((y1 - f.y0) / GRID) + 3;
	f.v = alloc((size_t)f.nx * (size_t)f.ny * sizeof(double));
	f.next = alloc(2 * (size_t)f.nx * (size_t)f.ny * sizeof(int));
	for (int k = 0; k < f.nx * f.ny; k++)
		f.v[k] = FAR;
	/* Each segment sets the samples near it: the ink's sign is right everywhere, and its
	 * edge's position exact, as only samples next to the edge are interpolated. */
	for (int k = 0; k < ns; k++) {
		const struct seg *s = &segs[k];
		double m = s->w + 2 * GRID;
		int i0 = (int)((fmin(s->ax, s->bx) - m - f.x0) / GRID);
		int i1 = (int)((fmax(s->ax, s->bx) + m - f.x0) / GRID) + 1;
		int j0 = (int)((fmin(s->ay, s->by) - m - f.y0) / GRID);
		int j1 = (int)((fmax(s->ay, s->by) + m - f.y0) / GRID) + 1;

		for (int j = j0 < 0 ? 0 : j0; j <= j1 && j < f.ny; j++)
			for (int i = i0 < 0 ? 0 : i0; i <= i1 && i < f.nx; i++) {
				double d = seg_dist(s, fx(&f, i), fy(&f, j));

				if (d < f.v[j * f.nx + i])
					f.v[j * f.nx + i] = d;
			}
	}
	for (int k = 0; k < 2 * f.nx * f.ny; k++)
		f.next[k] = -1;
	for (int j = 0; j + 1 < f.ny; j++)
		for (int i = 0; i + 1 < f.nx; i++)
			link_cell(&f, i, j);

	int cap = 2 * f.nx * f.ny + 1;
	double *x = alloc((size_t)cap * sizeof(double)), *y = alloc((size_t)cap * sizeof(double));
	bool *keep = alloc((size_t)cap);

	for (int k = 0; k < 2 * f.nx * f.ny; k++)
		if (f.next[k] >= 0)
			trace(g, &f, k, x, y, keep, cap);
	free(x);
	free(y);
	free(keep);
	free(f.v);
	free(f.next);
}

/* .notdef: an empty box, the usual sign of a missing character. */
static void notdef(struct glyph *g)
{
	int l = 100, r = 700, b = 0, t = CAP_HEIGHT, s = 80;

	g->npts = g->ncont = 0;
	point(g, l, b);
	point(g, l, t);
	point(g, r, t);
	point(g, r, b);
	close_contour(g);
	point(g, l + s, b + s); /* the inner square, the other way: a hole */
	point(g, r - s, b + s);
	point(g, r - s, t - s);
	point(g, l + s, t - s);
	close_contour(g);
	g->adv = 800;
}

/* ---- the font ---- */

struct table {
	const char *tag;
	struct buf b;
};

enum { T_OS2, T_CMAP, T_GLYF, T_HEAD, T_HHEA, T_HMTX, T_LOCA, T_MAXP, T_NAME, T_POST, NT };

static void name_record(struct buf *recs, struct buf *strs, unsigned id, const char *s)
{
	size_t len = strlen(s);

	put16(recs, 3);	    /* Windows */
	put16(recs, 1);	    /* Unicode BMP */
	put16(recs, 0x409); /* English (United States) */
	put16(recs, id);
	put16(recs, (unsigned)(2 * len));
	put16(recs, (unsigned)strs->n);
	for (size_t i = 0; i < len; i++)
		put16(strs, (unsigned char)s[i]); /* ASCII as UTF-16BE */
}

int main(int argc, char **argv)
{
	static struct glyph glyphs[NGLYPHS];
	static struct table t[NT] = {{"OS/2", {0}}, {"cmap", {0}}, {"glyf", {0}}, {"head", {0}},
				     {"hhea", {0}}, {"hmtx", {0}}, {"loca", {0}}, {"maxp", {0}},
				     {"name", {0}}, {"post", {0}}};
	const struct stroke_family *f = NULL;
	const char *name = NULL, *ps = NULL;
	size_t fi;

	if (argc != 4) {
		fprintf(stderr, "usage: mkfont sans|rounded|serif|simple regular|bold OUT.ttf\n");
		return 2;
	}
	for (fi = 0; fi < sizeof(families) / sizeof(families[0]); fi++)
		if (!strcmp(argv[1], families[fi].key)) {
			f = families[fi].fam;
			name = families[fi].name;
			ps = families[fi].ps;
			break;
		}
	bool bold = !strcmp(argv[2], "bold");

	if (!f || (!bold && strcmp(argv[2], "regular"))) {
		fprintf(stderr, "mkfont: unknown family or weight\n");
		return 2;
	}
	const char *style = bold ? "Bold" : "Regular";
	double hw = (bold ? f->bold_width : f->width) * (UNIT * 10.0 / 100.0) / 2;
	int shift = bold ? f->bold_bear : 0;

	/* Glyphs and their bounds. */
	int xmin = 0x7fff, ymin = 0x7fff, xmax = -0x8000, ymax = -0x8000, maxpts = 0, maxcont = 0;
	int advmax = 0, minlsb = 0x7fff, minrsb = 0x7fff, maxext = -0x8000;
	long advsum = 0;

	notdef(&glyphs[0]);
	for (unsigned c = STROKE_FIRST; c <= STROKE_LAST; c++) {
		struct glyph *g = &glyphs[c - STROKE_FIRST + 1];
		unsigned tenths = f->advance[c - STROKE_FIRST];

		if (bold && c != ' ')
			tenths += 2u * f->bold_bear;
		build(g, f, c, hw, shift);
		g->adv = (int)tenths * UNIT;
	}

	/* glyf, loca, hmtx. */
	struct buf *glyf = &t[T_GLYF].b, *loca = &t[T_LOCA].b, *hmtx = &t[T_HMTX].b;

	for (int i = 0; i < NGLYPHS; i++) {
		struct glyph *g = &glyphs[i];
		int gx0 = 0x7fff, gy0 = 0x7fff, gx1 = -0x8000, gy1 = -0x8000;

		put32(loca, glyf->n);
		for (int k = 0; k < g->npts; k++) {
			gx0 = g->x[k] < gx0 ? g->x[k] : gx0;
			gx1 = g->x[k] > gx1 ? g->x[k] : gx1;
			gy0 = g->y[k] < gy0 ? g->y[k] : gy0;
			gy1 = g->y[k] > gy1 ? g->y[k] : gy1;
		}
		advmax = g->adv > advmax ? g->adv : advmax;
		advsum += g->adv;
		put16(hmtx, (unsigned)g->adv);
		put16(hmtx, (unsigned)(g->npts ? gx0 : 0) & 0xffff);
		if (!g->npts)
			continue; /* an empty glyph: nothing in glyf */
		xmin = gx0 < xmin ? gx0 : xmin;
		ymin = gy0 < ymin ? gy0 : ymin;
		xmax = gx1 > xmax ? gx1 : xmax;
		ymax = gy1 > ymax ? gy1 : ymax;
		minlsb = gx0 < minlsb ? gx0 : minlsb;
		minrsb = g->adv - gx1 < minrsb ? g->adv - gx1 : minrsb;
		maxext = gx1 > maxext ? gx1 : maxext;
		maxpts = g->npts > maxpts ? g->npts : maxpts;
		maxcont = g->ncont > maxcont ? g->ncont : maxcont;

		put16(glyf, (unsigned)g->ncont);
		put16(glyf, (unsigned)gx0 & 0xffff);
		put16(glyf, (unsigned)gy0 & 0xffff);
		put16(glyf, (unsigned)gx1 & 0xffff);
		put16(glyf, (unsigned)gy1 & 0xffff);
		for (int k = 0; k < g->ncont; k++)
			put16(glyf, (unsigned)g->end[k]);
		put16(glyf, 0); /* no instructions */
		/* Flags: every point on the outline, x and y as 16-bit deltas. */
		for (int k = 0; k < g->npts; k++)
			put8(glyf, 0x01);
		for (int k = 0, last = 0; k < g->npts; last = g->x[k], k++)
			put16(glyf, (unsigned)(g->x[k] - last) & 0xffff);
		for (int k = 0, last = 0; k < g->npts; last = g->y[k], k++)
			put16(glyf, (unsigned)(g->y[k] - last) & 0xffff);
		pad4(glyf);
	}
	put32(loca, glyf->n);

	/* head: the dates are fixed (2026-12-21, when the fonts were approved) so the same
	 * data always makes the same file. */
	struct buf *head = &t[T_HEAD].b;

	put32(head, 0x00010000);
	put32(head, 0x00010000); /* fontRevision 1.0 */
	put32(head, 0);		 /* checkSumAdjustment, set below */
	put32(head, 0x5f0f3cf5);
	put16(head, 0x000b); /* baseline at 0, lsb at xMin, integer scaling */
	put16(head, UNITS_PER_EM);
	put32(head, 0);
	put32(head, FONT_DATE); /* created, seconds since 1904-01-01 */
	put32(head, 0);
	put32(head, FONT_DATE); /* modified */
	put16(head, (unsigned)xmin & 0xffff);
	put16(head, (unsigned)ymin & 0xffff);
	put16(head, (unsigned)xmax & 0xffff);
	put16(head, (unsigned)ymax & 0xffff);
	put16(head, bold ? 1 : 0); /* macStyle */
	put16(head, 8);		   /* lowestRecPPEM */
	put16(head, 2);		   /* fontDirectionHint */
	put16(head, 1);		   /* long loca offsets */
	put16(head, 0);

	struct buf *hhea = &t[T_HHEA].b;

	put32(hhea, 0x00010000);
	put16(hhea, ASCENT);
	put16(hhea, (unsigned)-DESCENT & 0xffff);
	put16(hhea, LINE_GAP);
	put16(hhea, (unsigned)advmax);
	put16(hhea, (unsigned)minlsb & 0xffff);
	put16(hhea, (unsigned)minrsb & 0xffff);
	put16(hhea, (unsigned)maxext & 0xffff);
	put16(hhea, 1); /* caret: upright */
	put16(hhea, 0);
	put16(hhea, 0);
	for (int i = 0; i < 4; i++)
		put16(hhea, 0);
	put16(hhea, 0);
	put16(hhea, NGLYPHS);

	struct buf *maxp = &t[T_MAXP].b;

	put32(maxp, 0x00010000);
	put16(maxp, NGLYPHS);
	put16(maxp, (unsigned)maxpts);
	put16(maxp, (unsigned)maxcont);
	put16(maxp, 0);
	put16(maxp, 0);
	put16(maxp, 2); /* maxZones */
	for (int i = 0; i < 8; i++)
		put16(maxp, 0);

	struct buf *os2 = &t[T_OS2].b;

	put16(os2, 4);
	put16(os2, (unsigned)(advsum / NGLYPHS));
	put16(os2, bold ? 700 : 400);
	put16(os2, 5); /* normal width */
	put16(os2, 0); /* fsType 0: installable embedding */
	put16(os2, 650);
	put16(os2, 600); /* subscript size */
	put16(os2, 0);
	put16(os2, 75); /* subscript offset */
	put16(os2, 650);
	put16(os2, 600); /* superscript size */
	put16(os2, 0);
	put16(os2, 350);					 /* superscript offset */
	put16(os2, (unsigned)(hw * 2 / (bold ? 1.6 : 1) + 0.5)); /* strikeout size */
	put16(os2, 400);					 /* strikeout position */
	put16(os2, 0);						 /* sFamilyClass */
	for (int i = 0; i < 10; i++)
		put8(os2, 0); /* PANOSE: any */
	put32(os2, 1);	      /* Unicode range: Basic Latin */
	put32(os2, 0);
	put32(os2, 0);
	put32(os2, 0);
	put8(os2, 'W');
	put8(os2, 'Y');
	put8(os2, 'R');
	put8(os2, 'M');
	put16(os2, (bold ? 0x20u : 0x40u) | 0x80u); /* BOLD or REGULAR, USE_TYPO_METRICS */
	put16(os2, STROKE_FIRST);
	put16(os2, STROKE_LAST);
	put16(os2, ASCENT);
	put16(os2, (unsigned)-DESCENT & 0xffff);
	put16(os2, LINE_GAP);
	put16(os2, (unsigned)(ymax > ASCENT ? ymax : ASCENT));
	put16(os2, (unsigned)(-ymin > DESCENT ? -ymin : DESCENT));
	put32(os2, 1); /* code page: Latin 1 */
	put32(os2, 0);
	put16(os2, X_HEIGHT);
	put16(os2, CAP_HEIGHT);
	put16(os2, 0);
	put16(os2, ' ');
	put16(os2, 1);

	/* cmap: one format 4 subtable, for Unicode (platform 0) and Windows (3, 1). */
	struct buf *cmap = &t[T_CMAP].b;

	put16(cmap, 0);
	put16(cmap, 2);
	put16(cmap, 0);
	put16(cmap, 3);
	put32(cmap, 20);
	put16(cmap, 3);
	put16(cmap, 1);
	put32(cmap, 20);
	put16(cmap, 4);
	put16(cmap, 32); /* length: 14 + 2 segments * 8 + 2 */
	put16(cmap, 0);
	put16(cmap, 4); /* segCountX2 */
	put16(cmap, 4); /* searchRange */
	put16(cmap, 1); /* entrySelector */
	put16(cmap, 0); /* rangeShift */
	put16(cmap, STROKE_LAST);
	put16(cmap, 0xffff); /* ends */
	put16(cmap, 0);
	put16(cmap, STROKE_FIRST);
	put16(cmap, 0xffff); /* starts */
	put16(cmap, (unsigned)(1 - STROKE_FIRST) & 0xffff);
	put16(cmap, 1); /* deltas: glyph = c - 31; 0xffff to glyph 0 */
	put16(cmap, 0);
	put16(cmap, 0);

	struct buf *nm = &t[T_NAME].b, recs = {0}, strs = {0};
	char full[64], unique[96], psname[64];

	snprintf(full, sizeof(full), "%s %s", name, style);
	snprintf(unique, sizeof(unique), "%s %s %s", name, style, VERSION);
	snprintf(psname, sizeof(psname), "%s-%s", ps, style);
	const char *names[][2] = {
	    {"0", "Copyright 2026 kwan, oda, sokpheng001 (Wyrm OS)"},
	    {"1", name},
	    {"2", style},
	    {"3", unique},
	    {"4", full},
	    {"5", "Version " VERSION},
	    {"6", psname},
	    {"13", "This Font Software is licensed under the SIL Open Font License, Version 1.1."},
	    {"14", "https://openfontlicense.org"},
	};
	unsigned count = sizeof(names) / sizeof(names[0]);

	for (unsigned i = 0; i < count; i++)
		name_record(&recs, &strs, (unsigned)atoi(names[i][0]), names[i][1]);
	put16(nm, 0);
	put16(nm, count);
	put16(nm, 6 + 12 * count);
	for (size_t i = 0; i < recs.n; i++)
		put8(nm, recs.p[i]);
	for (size_t i = 0; i < strs.n; i++)
		put8(nm, strs.p[i]);

	struct buf *post = &t[T_POST].b;

	put32(post, 0x00030000); /* no glyph names */
	put32(post, 0);		 /* upright */
	put16(post, (unsigned)-150 & 0xffff);
	put16(post, (unsigned)(hw * 2 / (bold ? 1.6 : 1) + 0.5));
	for (int i = 0; i < 5; i++)
		put32(post, 0);

	/* The file: the table directory (tags in order), then each table, 4-byte aligned. */
	struct buf out = {0};
	size_t head_at = 0;

	put32(&out, 0x00010000);
	put16(&out, NT);
	put16(&out, 128); /* searchRange: 16 * 8, the largest power of two <= 10 */
	put16(&out, 3);
	put16(&out, NT * 16 - 128);
	size_t at = 12 + 16 * NT;

	for (int i = 0; i < NT; i++) {
		for (int k = 0; k < 4; k++)
			put8(&out, (unsigned char)t[i].tag[k]);
		put32(&out, checksum(t[i].b.p, t[i].b.n));
		put32(&out, at);
		put32(&out, t[i].b.n);
		if (i == T_HEAD)
			head_at = at;
		at += (t[i].b.n + 3) & ~(size_t)3;
	}
	for (int i = 0; i < NT; i++) {
		for (size_t k = 0; k < t[i].b.n; k++)
			put8(&out, t[i].b.p[k]);
		pad4(&out);
	}
	set32(&out, head_at + 8, (0xb1b0afbaUL - checksum(out.p, out.n)) & 0xffffffffu);

	FILE *o = fopen(argv[3], "wb");

	if (!o || fwrite(out.p, 1, out.n, o) != out.n || fclose(o) != 0) {
		perror(argv[3]);
		return 1;
	}
	return 0;
}
