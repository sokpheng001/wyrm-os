/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the stroke font (lib/stroke.c, lib/stroke_font.c), run by
 * tests/stroke_test.sh: the font data is well formed, every glyph at every scale matches
 * a floating-point model of the same geometry to within a few steps of 255, and drawing
 * keeps to its clip rectangle, its surface and the rules for bad arguments.
 */

#include "lib/stroke.h"

int puts(const char *s);
int printf(const char *fmt, ...);
void *calloc(unsigned long n, unsigned long size);
void free(void *p);
double sqrt(double x);
double floor(double x);

#define GUARD 0xdeadbeefu
#define PAD   8
#define TOL   6 /* largest allowed difference from the model, in steps of 255 */

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		puts(what);
		failures++;
	}
}

struct test_surface {
	struct gfx_surface s;
	u32 *buf;
	u32 bw, bh;
};

static struct test_surface make(u32 w, u32 h, u32 fill)
{
	struct test_surface t;

	t.bw = w + 3 * PAD;
	t.bh = h + 2 * PAD;
	t.buf = calloc((unsigned long)t.bw * t.bh, sizeof(u32));
	for (u32 i = 0; i < t.bw * t.bh; i++)
		t.buf[i] = GUARD;
	t.s.pixels = t.buf + PAD * t.bw + PAD;
	t.s.width = w;
	t.s.height = h;
	t.s.stride = t.bw;
	for (u32 y = 0; y < h; y++)
		for (u32 x = 0; x < w; x++)
			t.s.pixels[y * t.bw + x] = fill;
	return t;
}

static u32 at(const struct test_surface *t, s32 x, s32 y)
{
	return t->s.pixels[(s64)y * t->bw + x];
}

static bool guards_intact(const struct test_surface *t)
{
	for (u32 y = 0; y < t->bh; y++)
		for (u32 x = 0; x < t->bw; x++) {
			s64 sx = (s64)x - PAD, sy = (s64)y - PAD;

			if (sx >= 0 && sy >= 0 && sx < t->s.width && sy < t->s.height)
				continue;
			if (t->buf[y * t->bw + x] != GUARD)
				return false;
		}
	return true;
}

static struct gfx_rect R(s32 x, s32 y, s32 w, s32 h) {
	struct gfx_rect r = {x, y, w, h};

	return r;
}

static const u8 *
glyph(unsigned char c)
{
	return stroke_font_data + stroke_font_start[c - STROKE_FIRST];
}

/* The data: offsets in order, every glyph ended, every point inside the design area. */
static void test_data(void)
{
	usize size = sizeof(u8) * 0;

	for (unsigned c = STROKE_FIRST; c <= STROKE_LAST; c++) {
		const u8 *p = glyph((unsigned char)c);
		usize strokes = 0;

		while (*p != STROKE_END_GLYPH) {
			usize n = 0;

			while (*p != STROKE_END_LINE) {
				check(p[0] <= 100 && p[1] >= 20 && p[1] <= 220,
				      "point outside the area");
				p += 2;
				n++;
			}
			check(n >= 2, "stroke with fewer than two points");
			p++;
			strokes++;
		}
		check((c == ' ') == (strokes == 0), "glyph without strokes (or space with some)");
		if (c < STROKE_LAST)
			check(p + 1 == glyph((unsigned char)(c + 1)),
			      "glyph does not end where next starts");
		size = (usize)(p + 1 - stroke_font_data);
	}
	check(size > 1000, "font data too small");
}

/* The model: the same geometry as lib/stroke.c, in floating point. */
static double clampd(double v, double lo, double hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static double seg_cov(double ax, double ay, double bx, double by, bool fa, bool fb, double px,
		      double py, double hw)
{
	double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
	double qx = px - ax, qy = py - ay;

	if (l2 == 0)
		return clampd(hw + 0.5 - sqrt(qx * qx + qy * qy), 0, 1);
	double len = sqrt(l2), t = (qx * dx + qy * dy) / l2;
	double perp = (qx * dy - qy * dx) / len;
	double side = clampd(hw + 0.5 - (perp < 0 ? -perp : perp), 0, 1);

	if ((t < 0 && !fa) || (t > 1 && !fb)) {
		double ex = t < 0 ? qx : px - bx, ey = t < 0 ? qy : py - by;

		return clampd(hw + 0.5 - sqrt(ex * ex + ey * ey), 0, 1);
	}
	if (fa)
		side = clampd(0.5 + t * len, 0, side);
	if (fb)
		side = clampd(0.5 + (1 - t) * len, 0, side);
	return side;
}

/* Coverage (0..255) of pixel px, py by the glyph whose data is p, design x 0 at pixel x0,
 * its strokes width / 100 units wide. */
static int model_at(const u8 *p, double x0, u32 scale, u32 width, bool round_ends, s32 px, s32 py)
{
	double u = scale * STROKE_UNIT_PX / 1000.0; /* pixels per tenth of a unit */
	double hw = scale * width * STROKE_UNIT_PX / 20000.0;
	double best = 0;

	while (*p != STROKE_END_GLYPH) {
		usize n = 0;
		double w = hw;

		if (*p == STROKE_HAIR) { /* a hairline: half as wide */
			w = hw / 2;
			p++;
		}

		while (p[2 * n] != STROKE_END_LINE)
			n++;
		bool closed = n > 2 && p[0] == p[2 * n - 2] && p[1] == p[2 * n - 1];

		for (usize i = 0; i + 1 < n; i++) {
			double ax = p[2 * i] * u + x0;
			double ay = (p[2 * i + 1] - STROKE_TOP) * u;
			double bx = p[2 * i + 2] * u + x0;
			double by = (p[2 * i + 3] - STROKE_TOP) * u;
			double v =
			    seg_cov(ax, ay, bx, by, i == 0 && !closed && !round_ends,
				    i + 2 == n && !closed && !round_ends, px + 0.5, py + 0.5, w);

			if (v > best)
				best = v;
		}
		p += 2 * n + 1;
	}
	double s = floor(best * 256);

	return s > 255 ? 255 : (int)s;
}

static int model(unsigned char c, u32 scale, s32 px, s32 py)
{
	return model_at(glyph(c), STROKE_LEFT * scale / 10.0, scale, STROKE_WIDTH, false, px, py);
}

/* Every glyph at every scale, white on black (so a pixel's blue is its coverage). */
static void test_model(void)
{
	static u8 scratch[STROKE_SCRATCH(STROKE_SCALE_MAX)];
	int worst = 0;

	for (u32 scale = 1; scale <= STROKE_SCALE_MAX; scale++) {
		s32 cw = (s32)STROKE_CELL_W(scale), ch = (s32)STROKE_CELL_H(scale);

		for (unsigned c = STROKE_FIRST; c <= STROKE_LAST; c++) {
			struct test_surface t = make((u32)cw + 10, (u32)ch + 10, 0);
			char s = (char)c;
			u32 ink = 0;

			check(stroke_text(&t.s, R(0, 0, cw + 10, ch + 10), 5, 5, &s, 1, scale,
					  0xffffff, scratch),
			      "stroke_text refused a good call");
			for (s32 y = 0; y < ch + 10; y++)
				for (s32 x = 0; x < cw + 10; x++) {
					u32 v = at(&t, x, y);
					bool inside = x >= 5 && y >= 5 && x < 5 + cw && y < 5 + ch;

					if (!inside) {
						check(v == 0, "ink outside the cell");
						continue;
					}
					int m = model((unsigned char)c, scale, x - 5, y - 5);
					int b = (int)(v & 0xff), d = b > m ? b - m : m - b;

					check(v == (u32)b * 0x010101u, "pixel not grey");
					if (d > TOL && d > worst)
						printf("c=%c s=%u x=%d y=%d got %d model %d\n", c,
						       scale, x - 5, y - 5, b, m);
					if (d > worst)
						worst = d;
					ink += (u32)b;
				}
			check(guards_intact(&t), "write outside the surface");
			check((c == ' ') == (ink == 0), "glyph drew nothing (or space drew)");
			free(t.buf);
		}
	}
	if (worst > TOL)
		printf("largest difference from the model: %d\n", worst);
	check(worst <= TOL, "glyph differs from the model");
}

/* Blending onto colours: a covered pixel's colour lies between background and ink. */
static void test_blend(void)
{
	static u8 scratch[STROKE_SCRATCH(4)];
	struct test_surface t = make(200, 60, 0x204080);
	struct test_surface w = make(200, 60, 0);

	stroke_text(&t.s, R(0, 0, 200, 60), 3, 7, "Wyrm g0!", 8, 4, 0xe0c020, scratch);
	stroke_text(&w.s, R(0, 0, 200, 60), 3, 7, "Wyrm g0!", 8, 4, 0xffffff, scratch);
	for (s32 y = 0; y < 60; y++)
		for (s32 x = 0; x < 200; x++) {
			u32 a = at(&w, x, y) & 0xff, v = at(&t, x, y);
			u32 want = 0;

			for (u32 sh = 0; sh < 24; sh += 8) {
				u32 b = (0x204080u >> sh) & 0xff, f = (0xe0c020u >> sh) & 0xff;

				want |= ((f * a + b * (255 - a) + 127) / 255) << sh;
			}
			check(v == want, "blend wrong");
		}
	free(t.buf);
	free(w.buf);
}

/* Clipping: drawing inside a clip equals drawing everything, then keeping the clip. */
/* The family under test, and what the design says it is (docs/DESIGN.md, Typography). */
static const struct family_spec {
	const struct stroke_family *fam;
	const char *name;
	u32 bear, width, bold_width, bold_bear; /* tenths, hundredths, hundredths, tenths */
	bool round_ends, serifs;		/* serifs: drawn as hairlines */
} specs[] = {
    {&stroke_wyrm_sans, "sans", 12, 145, 232, 4, false, false},
    {&stroke_wyrm_rounded, "rounded", 14, 165, 264, 5, true, false},
    {&stroke_wyrm_serif, "serif", 12, 125, 200, 4, false, true},
    {&stroke_wyrm_simple, "simple", 11, 115, 184, 3, false, false},
};
static const struct family_spec *spec = &specs[0];

typedef bool (*draw_fn)(struct gfx_surface *dst, struct gfx_rect clip, s32 x, s32 y, const char *s,
			usize len, u32 scale, u32 color, u8 *scratch);

static bool sans_regular(struct gfx_surface *dst, struct gfx_rect clip, s32 x, s32 y, const char *s,
			 usize len, u32 scale, u32 color, u8 *scratch)
{
	return stroke_prop_text(dst, clip, x, y, spec->fam, s, len, scale, STROKE_REGULAR, color,
				scratch);
}

static bool sans_bold(struct gfx_surface *dst, struct gfx_rect clip, s32 x, s32 y, const char *s,
		      usize len, u32 scale, u32 color, u8 *scratch)
{
	return stroke_prop_text(dst, clip, x, y, spec->fam, s, len, scale, STROKE_BOLD, color,
				scratch);
}

static void test_clip(draw_fn draw)
{
	static u8 scratch[STROKE_PROP_SCRATCH(3)];
	const char *s = "Hello, Wyrm OS {~}";
	usize len = 18;
	u32 seed = 7;

	for (int i = 0; i < 300; i++) {
		struct test_surface full = make(160, 50, 0x101010);
		struct test_surface part = make(160, 50, 0x101010);
		s32 v[6];

		for (int k = 0; k < 6; k++) {
			seed = seed * 1103515245u + 12345u;
			v[k] = (s32)((seed >> 8) % 240) - 40;
		}
		struct gfx_rect clip = R(v[0], v[1] / 3, v[2] / 2 + 20, v[3] / 4 + 10);
		s32 x = v[4], y = v[5] / 4;

		draw(&full.s, R(0, 0, 160, 50), x, y, s, len, 3, 0xf0f0f0, scratch);
		draw(&part.s, clip, x, y, s, len, 3, 0xf0f0f0, scratch);
		for (s32 py = 0; py < 50; py++)
			for (s32 px = 0; px < 160; px++) {
				bool in = px >= clip.x && py >= clip.y && px < clip.x + clip.w &&
					  py < clip.y + clip.h;

				check(at(&part, px, py) == (in ? at(&full, px, py) : 0x101010u),
				      "clip wrong");
			}
		check(guards_intact(&part) && guards_intact(&full), "write outside the surface");
		free(full.buf);
		free(part.buf);
	}
}

static void test_guards(void)
{
	static u8 scratch[STROKE_SCRATCH(STROKE_SCALE_MAX)];
	struct test_surface t = make(100, 100, 0x123456);
	struct test_surface q = make(100, 100, 0x123456);
	char odd[3] = {(char)0x80, (char)0xff, '\t'};
	bool same = true;

	check(!stroke_text(&t.s, R(0, 0, 100, 100), 0, 0, "A", 1, 0, 0xffffff, scratch),
	      "scale 0 accepted");
	check(!stroke_text(&t.s, R(0, 0, 100, 100), 0, 0, "A", 1, STROKE_SCALE_MAX + 1, 0xffffff,
			   scratch),
	      "too large a scale accepted");
	for (s32 y = 0; y < 100; y++)
		for (s32 x = 0; x < 100; x++)
			same = same && at(&t, x, y) == 0x123456u;
	check(same, "a refused call drew");

	/* Characters without a glyph are drawn as '?'. */
	stroke_text(&t.s, R(0, 0, 100, 100), 0, 0, odd, 3, 2, 0xffffff, scratch);
	stroke_text(&q.s, R(0, 0, 100, 100), 0, 0, "???", 3, 2, 0xffffff, scratch);
	same = true;
	for (s32 y = 0; y < 100; y++)
		for (s32 x = 0; x < 100; x++)
			same = same && at(&t, x, y) == at(&q, x, y);
	check(same, "unknown character not drawn as '?'");

	/* Far off the surface, and an empty clip: nothing drawn, nothing outside written. */
	stroke_text(&t.s, R(0, 0, 100, 100), -2000000000, 5, "ABCDEF", 6, 8, 0, scratch);
	stroke_text(&t.s, R(0, 0, 100, 100), 2000000000, 5, "ABCDEF", 6, 8, 0, scratch);
	stroke_text(&t.s, R(0, 0, 100, 100), 5, -2000000000, "ABCDEF", 6, 8, 0, scratch);
	stroke_text(&t.s, R(0, 0, 100, 100), 5, 2000000000, "ABCDEF", 6, 8, 0, scratch);
	stroke_text(&t.s, R(500, 500, 10, 10), 0, 0, "ABCDEF", 6, 8, 0, scratch);
	stroke_text(&t.s, R(-50, -50, 400, 400), -30, -40, "ABCDEFGH", 8, 8, 0, scratch);
	check(guards_intact(&t), "write outside the surface");
	free(t.buf);
	free(q.buf);
}

/* The proportional data: each glyph's ink 1.2 units in from either side of its advance. */
static void test_sans_data(void)
{
	const struct stroke_family *g = spec->fam;

	check(g->width == spec->width && g->bold_width == spec->bold_width &&
		  g->bold_bear == spec->bold_bear && g->bold_bear <= STROKE_BOLD_BEAR_MAX &&
		  g->round_ends == spec->round_ends,
	      "sans: family's strokes not as designed");
	u32 hairs = 0;

	for (unsigned c = STROKE_FIRST; c <= STROKE_LAST; c++) {
		const struct stroke_family *f = spec->fam;
		const u8 *p = f->data + f->start[c - STROKE_FIRST];
		u32 adv = f->advance[c - STROKE_FIRST];
		int lo = 255, hi = -1;

		while (*p != STROKE_END_GLYPH) {
			if (*p == STROKE_HAIR)
				hairs++;
			if (*p == STROKE_END_LINE || *p == STROKE_HAIR) {
				p++;
				continue;
			}
			lo = p[0] < lo ? p[0] : lo;
			hi = p[0] > hi ? p[0] : hi;
			p += 2;
		}
		check(adv <= STROKE_PROP_ADV_MAX, "sans: advance too large");
		if (c == ' ') {
			check(hi < 0 && adv == 40, "sans: space wrong");
			continue;
		}
		if (c < STROKE_LAST)
			check(p + 1 == f->data + f->start[c - STROKE_FIRST + 1],
			      "sans: glyph does not end where next starts");
		check(lo == (int)spec->bear && (u32)hi + spec->bear == adv,
		      "sans: ink not its bear from the sides");
	}
	/* Serifs only in a serif family; narrow letters are narrow and wide ones wide (an l
	 * without serifs is only its stroke and its bears). */
	check(spec->serifs ? hairs >= 100 : hairs == 0, "sans: serifs wrong");
	check(spec->fam->advance['i' - STROKE_FIRST] < spec->fam->advance['n' - STROKE_FIRST] &&
		  spec->fam->advance['n' - STROKE_FIRST] < spec->fam->advance['m' - STROKE_FIRST] &&
		  (spec->serifs || spec->fam->advance['l' - STROKE_FIRST] == 2 * spec->bear),
	      "sans: widths not proportional");
}

/* All the characters in lines of proportional text at every scale, against the model with
 * the same pen positions, each glyph blended over the ones before. */
static void test_sans_model(u32 weight)
{
	static u8 scratch[STROKE_PROP_SCRATCH(STROKE_SCALE_MAX)];
	char line[32];
	int worst = 0;
	bool bold = weight == STROKE_BOLD;
	u32 width = bold ? spec->bold_width : spec->width; /* the stroke */
	u32 bear = bold ? spec->bold_bear : 0;		   /* extra on each side */

	for (u32 scale = 1; scale <= STROKE_SCALE_MAX; scale++)
		for (unsigned from = STROKE_FIRST; from <= STROKE_LAST; from += 24) {
			usize len = 0;

			for (unsigned c = from; c <= STROKE_LAST && len < 24; c++)
				line[len++] = (char)c;
			line[len++] = (char)0x90; /* no glyph: '?' */
			u32 w = stroke_prop_width(spec->fam, line, len, scale, weight);
			s32 h = (s32)STROKE_CELL_H(scale), sw = (s32)w + 12, x = 5;
			struct test_surface t = make((u32)sw, (u32)h, 0);
			static int want[1400 * 80];

			check(stroke_prop_text(&t.s, R(0, 0, sw, h), x, 0, spec->fam, line, len,
					       scale, weight, 0xffffff, scratch),
			      "sans: refused a good call");
			for (s32 i = 0; i < sw * h; i++)
				want[i] = 0;
			s64 pen = (s64)x * 256, sum = 0;

			for (usize i = 0; i < len; i++) {
				unsigned char u = (unsigned char)line[i];
				u32 k = (u >= STROKE_FIRST && u <= STROKE_LAST ? u : '?') -
					STROKE_FIRST;
				const u8 *g = spec->fam->data + spec->fam->start[k];
				u32 tenths = spec->fam->advance[k] + (u == ' ' ? 0 : 2 * bear);
				s64 adv = (s64)tenths * scale * STROKE_UNIT_PX * 256 / 1000;
				double x0 = pen / 256.0 + bear * scale * STROKE_UNIT_PX / 1000.0;

				for (s32 py = 0; py < h; py++)
					for (s32 px = 0; px < sw; px++) {
						int a = model_at(g, x0, scale, width,
								 spec->round_ends, px, py);
						int *o = &want[py * sw + px];

						if (a)
							*o = (255 * a + *o * (255 - a) + 127) / 255;
					}
				pen += adv;
				sum += adv;
			}
			check(w == (u32)((sum + 255) / 256), "sans: width not the advances' sum");
			for (s32 py = 0; py < h; py++)
				for (s32 px = 0; px < sw; px++) {
					int b = (int)(at(&t, px, py) & 0xff),
					    m = want[py * sw + px];
					int d = b > m ? b - m : m - b;

					if (d > worst)
						worst = d;
					/* The ink keeps within a pixel of the width given. */
					if (px < x - 1 || px > x + (s32)w)
						check(b == 0, "sans: ink outside the width");
				}
			check(guards_intact(&t), "sans: write outside the surface");
			free(t.buf);
		}
	if (worst > TOL)
		printf("sans: largest difference from the model: %d\n", worst);
	check(worst <= TOL, "sans: text differs from the model");
}

static void test_sans_guards(void)
{
	static u8 scratch[STROKE_PROP_SCRATCH(STROKE_SCALE_MAX)];
	struct test_surface t = make(100, 100, 0x123456);
	bool same = true;

	u32 rg = STROKE_REGULAR, bd = STROKE_BOLD, ll = spec->fam->advance['l' - STROKE_FIRST];
	u32 ll5 = (u32)((2 * ll * 5 * STROKE_UNIT_PX * 256 / 1000 + 255) / 256);
	u32 llb = 2 * (ll + 2 * spec->bold_bear);
	u32 ll5b = (u32)((llb * 5 * STROKE_UNIT_PX * 256 / 1000 + 255) / 256);

	check(stroke_prop_width(spec->fam, "", 0, 3, rg) == 0 &&
		  stroke_prop_width(spec->fam, "A", 1, 0, rg) == 0 &&
		  stroke_prop_width(spec->fam, "A", 1, STROKE_SCALE_MAX + 1, bd) == 0 &&
		  stroke_prop_width(spec->fam, "A", 1, 3, 2) == 0 &&
		  stroke_prop_width(spec->fam, " ", 1, 1, rg) == 3 &&
		  stroke_prop_width(spec->fam, " ", 1, 1, bd) == 3 &&
		  stroke_prop_width(spec->fam, "ll", 2, 5, rg) == ll5 &&
		  stroke_prop_width(spec->fam, "ll", 2, 5, bd) == ll5b,
	      "sans: width wrong");
	check(!stroke_prop_text(&t.s, R(0, 0, 100, 100), 0, 0, spec->fam, "A", 1, 0, rg, 0,
				scratch) &&
		  !stroke_prop_text(&t.s, R(0, 0, 100, 100), 0, 0, spec->fam, "A", 1,
				    STROKE_SCALE_MAX + 1, bd, 0, scratch) &&
		  !stroke_prop_text(&t.s, R(0, 0, 100, 100), 0, 0, spec->fam, "A", 1, 3, 2, 0,
				    scratch),
	      "sans: bad scale or weight accepted");
	for (s32 y = 0; y < 100; y++)
		for (s32 x = 0; x < 100; x++)
			same = same && at(&t, x, y) == 0x123456u;
	check(same, "sans: a refused call drew");
	stroke_prop_text(&t.s, R(0, 0, 100, 100), -2000000000, 5, spec->fam, "ABCDEF", 6, 8, bd, 0,
			 scratch);
	stroke_prop_text(&t.s, R(0, 0, 100, 100), 2000000000, 5, spec->fam, "ABCDEF", 6, 8, bd, 0,
			 scratch);
	stroke_prop_text(&t.s, R(0, 0, 100, 100), 5, -2000000000, spec->fam, "ABCDEF", 6, 8, bd, 0,
			 scratch);
	stroke_prop_text(&t.s, R(0, 0, 100, 100), 5, 2000000000, spec->fam, "ABCDEF", 6, 8, bd, 0,
			 scratch);
	stroke_prop_text(&t.s, R(-50, -50, 400, 400), -30, -40, spec->fam, "WWWWWWWW", 8, 8, bd, 0,
			 scratch);
	check(guards_intact(&t), "sans: write outside the surface");
	free(t.buf);
}

int main(void)
{
	test_data();
	test_model();
	test_blend();
	test_clip(stroke_text);
	for (usize i = 0; i < sizeof(specs) / sizeof(specs[0]); i++) {
		int before = failures;

		spec = &specs[i];
		test_clip(sans_regular);
		test_clip(sans_bold);
		test_sans_data();
		test_sans_model(STROKE_REGULAR);
		test_sans_model(STROKE_BOLD);
		test_sans_guards();
		if (failures != before)
			printf("(the failures above: family %s)\n", spec->name);
	}
	check(stroke_prop_width(NULL, "A", 1, 3, STROKE_REGULAR) == 0 &&
		  !stroke_prop_text(NULL, R(0, 0, 1, 1), 0, 0, NULL, "A", 1, 3, STROKE_REGULAR, 0,
				    NULL),
	      "prop: no family accepted");
	/* Wyrm Simple's o is a circle, as wide as the x-height (8 units), and its a has one
	 * storey: that circle with a stem on its right edge, no wider. */
	const u8 *sa = stroke_wyrm_simple.advance;

	check(sa['o' - STROKE_FIRST] == 80 + 2 * 11 &&
		  sa['a' - STROKE_FIRST] == sa['o' - STROKE_FIRST],
	      "simple: o not a circle, or a not one storey");
	test_guards();
	if (failures) {
		printf("stroke_test: %d failures\n", failures);
		return 1;
	}
	puts("stroke_test: all passed");
	return 0;
}
