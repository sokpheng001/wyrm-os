/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Builds a Wyrm OS font as a TrueType file (.ttf) for other systems, from the same
 * stroke data the kernel draws with (lib/stroke_font.c, lib/stroke.c): each stroke
 * segment becomes a rectangle of the stroke's width, and each round join or round end a
 * circle of quadratic curves, so the outlines overlap exactly where the kernel's strokes
 * do and are filled as their union (the non-zero rule). Layout from the OpenType
 * specification 1.9 (Microsoft), tables head, hhea, maxp, OS/2, hmtx, cmap (format 4),
 * loca, glyf, name and post.
 *
 * Usage: mkfont sans|rounded|serif|simple regular|bold OUT.ttf
 */

#include "lib/stroke.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

double sqrt(double x);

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

#define NGLYPHS	   (STROKE_LAST - STROKE_FIRST + 2) /* .notdef, then space to '~' */
#define MAX_PTS	   4096
#define MAX_CONT   512
#define CIRCLE_N   8			  /* quadratic arcs per circle */
#define COS_HALF_N 0.92387953251128675613 /* cos(22.5 degrees) */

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
	unsigned char on[MAX_PTS];
	int end[MAX_CONT];
	int npts, ncont;
	int adv;
};

static void point(struct glyph *g, double x, double y, int on)
{
	if (g->npts == MAX_PTS) {
		fprintf(stderr, "mkfont: too many points in a glyph\n");
		exit(1);
	}
	g->x[g->npts] = (int)(x < 0 ? x - 0.5 : x + 0.5);
	g->y[g->npts] = (int)(y < 0 ? y - 0.5 : y + 0.5);
	g->on[g->npts] = (unsigned char)on;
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

/* A circle of radius r about cx, cy, clockwise (TrueType's outer direction, y up):
 * CIRCLE_N quadratic arcs, on-curve points on the circle and off-curve ones on the
 * tangents' crossings, r / cos(180 / CIRCLE_N degrees) out. */
static void circle(struct glyph *g, double cx, double cy, double r)
{
	static const double c[CIRCLE_N] = {1,  0.70710678118654752440,	0, -0.70710678118654752440,
					   -1, -0.70710678118654752440, 0, 0.70710678118654752440};
	double ro = r / COS_HALF_N;

	for (int i = 0; i < CIRCLE_N; i++) {
		/* Angle -45 i degrees, so clockwise: its cosine is c[i] and its sine
		 * -sin(45 i) = cos(45 i + 90) = c[i + 2]. */
		double ca = c[i], sa = c[(i + 2) % CIRCLE_N];
		/* The off-curve point half way to the next. */
		double cm = (ca + c[(i + 1) % CIRCLE_N]) / 2, sm = (sa + c[(i + 3) % CIRCLE_N]) / 2;
		double len = sqrt(cm * cm + sm * sm);

		point(g, cx + r * ca, cy + r * sa, 1);
		point(g, cx + ro * cm / len, cy + ro * sm / len, 0);
	}
	close_contour(g);
}

/* The rectangle around segment a-b, hw either side, clockwise. */
static void bar(struct glyph *g, double ax, double ay, double bx, double by, double hw)
{
	double dx = bx - ax, dy = by - ay, len = sqrt(dx * dx + dy * dy);
	double nx = -dy / len * hw, ny = dx / len * hw; /* left of a -> b */

	/* a+n, b+n, b-n, a-n turns clockwise when n is on the left (y up). */
	point(g, ax + nx, ay + ny, 1);
	point(g, bx + nx, by + ny, 1);
	point(g, bx - nx, by - ny, 1);
	point(g, ax - nx, ay - ny, 1);
	close_contour(g);
}

/*
 * The join at x, y between the segment from p and the one to q. A sharp bend gets the
 * round join's circle; a gentle one (under BEVEL_MAX_TURN) only the triangle that fills
 * the gap on its outer side, which differs from the circle by at most
 * w (1 - cos 22.5 degrees), 8 % of half the stroke, and keeps the files small.
 */
#define COS_BEVEL_MAX 0.70710678118654752440 /* cos(45 degrees) */

static void join(struct glyph *g, double px, double py, double x, double y, double qx, double qy,
		 double w)
{
	double ax = x - px, ay = y - py, bx = qx - x, by = qy - y;
	double la = sqrt(ax * ax + ay * ay), lb = sqrt(bx * bx + by * by);

	if (la == 0 || lb == 0 || (ax * bx + ay * by) / (la * lb) <= COS_BEVEL_MAX) {
		circle(g, x, y, w);
		return;
	}
	double cross = ax * by - ay * bx;

	if (cross == 0)
		return; /* straight on: the two rectangles meet edge to edge */
	/* The outer side is right of a left turn (y up), left of a right turn. */
	double s = cross > 0 ? 1 : -1;
	double x1 = x + s * ay / la * w, y1 = y - s * ax / la * w;
	double x2 = x + s * by / lb * w, y2 = y - s * bx / lb * w;
	/* Clockwise: the shoelace sum is negative (y up). */
	double area = (x1 - x) * (y2 - y) - (x2 - x) * (y1 - y);

	point(g, x, y, 1);
	if (area < 0) {
		point(g, x1, y1, 1);
		point(g, x2, y2, 1);
	} else {
		point(g, x2, y2, 1);
		point(g, x1, y1, 1);
	}
	/* Rounded to whole units a tiny triangle may have no area left, or turn the other
	 * way: drop it, or turn it back. */
	int k = g->npts - 3;
	long ia = (long)(g->x[k + 1] - g->x[k]) * (g->y[k + 2] - g->y[k]) -
		  (long)(g->x[k + 2] - g->x[k]) * (g->y[k + 1] - g->y[k]);

	if (ia == 0) {
		g->npts = k;
		return;
	}
	if (ia > 0) {
		int tx = g->x[k + 1], ty = g->y[k + 1];

		g->x[k + 1] = g->x[k + 2];
		g->y[k + 1] = g->y[k + 2];
		g->x[k + 2] = tx;
		g->y[k + 2] = ty;
	}
	close_contour(g);
}

/* Glyph c's outlines from the family's strokes, its ink moved shift tenths right. */
static void build(struct glyph *g, const struct stroke_family *f, unsigned c, double hw, int shift)
{
	const unsigned char *p = f->data + f->start[c - STROKE_FIRST];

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

#define PX(k) ((first[2 * (k)] + shift) * UNIT)
#define PY(k) ((BASELINE - first[2 * (k) + 1]) * UNIT)
		for (size_t i = 0; i < n; i++) {
			double x = PX(i), y = PY(i);
			bool end = !closed && (i == 0 || i + 1 == n);

			/* A join inside the stroke (every point of a closed one, whose last point
			 * is its first again); its ends are round only in a family with round
			 * ends. */
			if (end && f->round_ends) {
				circle(g, x, y, w);
			} else if (!end && !(closed && i + 1 == n)) {
				size_t a = i ? i - 1 : n - 2, b = i + 1;

				join(g, PX(a), PY(a), x, y, PX(b), PY(b), w);
			}
			if (i + 1 < n) {
				double x2 = (first[2 * i + 2] + shift) * UNIT;
				double y2 = (BASELINE - first[2 * i + 3]) * UNIT;

				if (x2 != x || y2 != y)
					bar(g, x, y, x2, y2, w);
				else if (n == 2)
					circle(g, x, y, w); /* a dot */
			}
		}
		p = first + 2 * n + 1;
	}
#undef PX
#undef PY
}

/* .notdef: an empty box, the usual sign of a missing character. */
static void notdef(struct glyph *g)
{
	int l = 100, r = 700, b = 0, t = CAP_HEIGHT, s = 80;

	g->npts = g->ncont = 0;
	point(g, l, b, 1);
	point(g, l, t, 1);
	point(g, r, t, 1);
	point(g, r, b, 1);
	close_contour(g);
	point(g, l + s, b + s, 1); /* the inner square, the other way: a hole */
	point(g, r - s, b + s, 1);
	point(g, r - s, t - s, 1);
	point(g, l + s, t - s, 1);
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
		/* Flags: on-curve, x and y as 16-bit deltas; OVERLAP_SIMPLE on the first, as
		 * the contours overlap on purpose. */
		for (int k = 0; k < g->npts; k++)
			put8(glyf, (g->on[k] ? 0x01u : 0u) | (k == 0 ? 0x40u : 0u));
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
