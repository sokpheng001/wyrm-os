/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * Builds lib/stroke_font.c, the fixed-width Wyrm Sans the kernel draws large text with
 * (docs/DESIGN.md, Typography), from the letter skeletons below. Each letter is a few
 * strokes on a 10-unit-wide cell (baseline y = 18, x-height 10, capitals 6, descender
 * 22), written like SVG paths: M and L for lines, Q for a quadratic curve, Z to close,
 * and {E cx cy rx ry a0 a1} for an arc of a superellipse |x/rx|^n + |y/ry|^n = 1 from
 * angle a0 to a1 in degrees (n = 2.6: the slightly squared bowls of Wyrm Sans). The tool
 * flattens every curve into short lines and writes the points in tenths of a unit, so
 * the kernel needs no floating point. Usage: mkstroke OUT.c
 *
 * The output must be the same on every host (tests/stroke_test.sh compares it with the
 * committed file), and hosts' sin, cos and pow may differ in the last bit, which can move
 * a point that rounds at a half. So this file uses only +, -, *, / (correctly rounded on
 * every IEEE 754 host; built with -ffp-contract=off so none are fused) in its own series.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIRST	  32
#define LAST	  126
#define BOWL_N	  2.6 /* superellipse exponent of the bowls */
#define ARC_STEP  7.5 /* degrees per line of a flattened arc */
#define Q_STEPS	  8   /* lines per flattened quadratic curve */
#define MAX_PTS	  512
#define END_LINE  255 /* in the output: the stroke ends here */
#define END_GLYPH 254 /* the glyph ends here */

/* The skeletons, in the order of their characters from FIRST to LAST. */
static const char *const glyphs[LAST - FIRST + 1] = {
    /* ' ' */ "",
    /* '!' */ "M5 6 L5 14.5 M5 17.2 L5 18",
    /* '"' */ "M3.5 5 L3.5 8 M6.5 5 L6.5 8",
    /* '#' */ "M3.5 7 L2.5 18 M7.5 7 L6.5 18 M1.5 10.5 L8.5 10.5 M1.2 14.5 L8.2 14.5",
    /* '$' */
    "M8 9 Q7 7.5 5 7.5 Q2 7.5 2 10 Q2 12 5 12.5 Q8 13 8 15.3 Q8 17.5 5 17.5 Q2.6 17.5 1.8 16 "
    "M5 5.5 L5 19.5",
    /* '%' */ "M8.5 6 L1.5 18 {E 3 8 1.5 2 0 360} {E 7 16 1.5 2 0 360}",
    /* '&' */
    "M8.5 18 L3.5 11 Q2.5 9.5 2.5 8.5 Q2.5 6 5 6 Q7.2 6 7.2 8.2 Q7.2 10 4.5 11.8 "
    "Q1.6 13.6 1.6 15.4 Q1.6 18 4.4 18 Q6.6 18 8.6 14.5",
    /* ''' */ "M5 5 L5 8",
    /* '(' */ "M6.8 5 Q3 9.5 3 13 Q3 16.5 6.8 21",
    /* ')' */ "M3.2 5 Q7 9.5 7 13 Q7 16.5 3.2 21",
    /* '*' */ "M5 7 L5 13 M2.4 8.5 L7.6 11.5 M7.6 8.5 L2.4 11.5",
    /* '+' */ "M5 10 L5 18 M1.5 14 L8.5 14",
    /* ',' */ "M5.4 17 L4.4 20",
    /* '-' */ "M2.5 14 L7.5 14",
    /* '.' */ "M5 17.2 L5 18",
    /* '/' */ "M8 5 L2 20",
    /* '0' */ "{E 5 12 3.4 6 0 360} M7 8.4 L3 15.6",
    /* '1' */ "M2.6 8.4 L5.4 6 L5.4 18 M2.4 18 L8.2 18",
    /* '2' */ "M1.8 8.6 Q2.6 6 5 6 Q8.2 6 8.2 9 Q8.2 11.2 5.6 13.4 L1.8 18 L8.4 18",
    /* '3' */ "M2 6 L8 6 L4.6 10.8 Q8.6 10.8 8.6 14.4 Q8.6 18 5 18 Q2.6 18 1.6 16.2",
    /* '4' */ "M6.6 18 L6.6 6 L1.4 14.4 L8.8 14.4",
    /* '5' */
    "M8 6 L2.4 6 L2 11.4 Q3.2 10.6 5 10.6 Q8.6 10.6 8.6 14.3 Q8.6 18 5 18 Q2.6 18 1.6 16.4",
    /* '6' */ "M7.8 6.6 Q6.8 6 5.4 6 Q1.6 6 1.6 14.3 {E 5 14.3 3.4 3.7 180 540}",
    /* '7' */ "M1.6 6 L8.4 6 L4 18",
    /* '8' */ "{E 5 8.8 3 2.8 90 450} {E 5 14.8 3.5 3.2 -90 270}",
    /* '9' */ "{E 5 9.7 3.4 3.7 0 360} M8.4 9.7 Q8.4 18 4.6 18 Q3.2 18 2.2 17.4",
    /* ':' */ "M5 10.6 L5 11.4 M5 17.2 L5 18",
    /* ';' */ "M5 10.6 L5 11.4 M5.4 17 L4.4 20",
    /* '<' */ "M7.5 10 L2.5 14 L7.5 18",
    /* '=' */ "M2.5 12 L7.5 12 M2.5 16 L7.5 16",
    /* '>' */ "M2.5 10 L7.5 14 L2.5 18",
    /* '?' */ "M2 8.5 Q2.6 6 5 6 Q8 6 8 8.8 Q8 10.8 5.5 11.8 Q5 12.1 5 13.2 L5 14.5 M5 17.2 L5 18",
    /* '@' */
    "{E 5 13.8 1.8 2.4 0 360} M6.8 11.6 L6.8 15.4 Q6.8 16.6 7.8 16.6 Q9 16.6 9 13.5 "
    "Q9 8.5 5 8.5 Q1 8.5 1 13.8 Q1 19 5 19 Q6.6 19 7.6 18.4",
    /* 'A' */ "M1.2 18 L5 6 L8.8 18 M2.5 14 L7.5 14",
    /* 'B' */
    "M1.8 6 L1.8 18 L5.6 18 Q8.6 18 8.6 14.8 Q8.6 11.8 5.2 11.8 L1.8 11.8 M1.8 6 L5 6 "
    "Q7.9 6 7.9 8.9 Q7.9 11.8 5.2 11.8",
    /* 'C' */ "{E 5 12 3.6 6 -40 -320}",
    /* 'D' */ "M1.8 6 L1.8 18 L4.6 18 Q8.6 18 8.6 12 Q8.6 6 4.6 6 Z",
    /* 'E' */ "M8.2 6 L1.8 6 L1.8 18 L8.2 18 M1.8 12 L7 12",
    /* 'F' */ "M8.2 6 L1.8 6 L1.8 18 M1.8 12 L7 12",
    /* 'G' */ "{E 5 12 3.6 6 -40 -360} L5.5 12",
    /* 'H' */ "M1.6 6 L1.6 18 M8.4 6 L8.4 18 M1.6 12 L8.4 12",
    /* 'I' */ "M2.5 6 L7.5 6 M5 6 L5 18 M2.5 18 L7.5 18",
    /* 'J' */ "M3.5 6 L8 6 M7 6 L7 15 Q7 18 4.3 18 Q2.4 18 1.6 16.4",
    /* 'K' */ "M1.8 6 L1.8 18 M8.4 6 L1.8 13.2 M4.2 10.6 L8.6 18",
    /* 'L' */ "M1.8 6 L1.8 18 L8.2 18",
    /* 'M' */ "M1 18 L1 6 L5 14 L9 6 L9 18",
    /* 'N' */ "M1.6 18 L1.6 6 L8.4 18 L8.4 6",
    /* 'O' */ "{E 5 12 3.6 6 0 360}",
    /* 'P' */ "M1.8 18 L1.8 6 L5.2 6 Q8.4 6 8.4 9.2 Q8.4 12.4 5.2 12.4 L1.8 12.4",
    /* 'Q' */ "{E 5 12 3.6 6 0 360} M5.8 15 L8.8 19",
    /* 'R' */ "M1.8 18 L1.8 6 L5.2 6 Q8.4 6 8.4 9.2 Q8.4 12.4 5.2 12.4 L1.8 12.4 M5 12.4 L8.6 18",
    /* 'S' */
    "M8.2 8 Q7.2 6 5 6 Q1.8 6 1.8 8.9 Q1.8 11.2 5 11.9 Q8.4 12.6 8.4 15.2 Q8.4 18 5 18 "
    "Q2.4 18 1.4 16",
    /* 'T' */ "M1.2 6 L8.8 6 M5 6 L5 18",
    /* 'U' */ "M1.6 6 L1.6 14.4 Q1.6 18 5 18 Q8.4 18 8.4 14.4 L8.4 6",
    /* 'V' */ "M1.2 6 L5 18 L8.8 6",
    /* 'W' */ "M0.6 6 L2.6 18 L5 10 L7.4 18 L9.4 6",
    /* 'X' */ "M1.4 6 L8.6 18 M8.6 6 L1.4 18",
    /* 'Y' */ "M1.2 6 L5 12.4 L8.8 6 M5 12.4 L5 18",
    /* 'Z' */ "M1.8 6 L8.2 6 L1.8 18 L8.2 18",
    /* '[' */ "M6.5 5 L3.5 5 L3.5 21 L6.5 21",
    /* '\' */ "M2 5 L8 20",
    /* ']' */ "M3.5 5 L6.5 5 L6.5 21 L3.5 21",
    /* '^' */ "M2.5 9 L5 6 L7.5 9",
    /* '_' */ "M1 20 L9 20",
    /* '`' */ "M4 5 L6 7",
    /* 'a' */
    "M2 11 Q3 10 5 10 Q8.5 10 8.5 13 L8.5 18 M8.5 14.5 Q7 13.8 5 14 Q1.5 14.3 1.5 16.2 "
    "Q1.5 18 4 18 Q7 18 8.5 15.5",
    /* 'b' */ "M1.5 5 L1.5 18 {E 5 14 3.5 4 0 360}",
    /* 'c' */ "{E 5 14 3.5 4 -40 -320}",
    /* 'd' */ "M8.5 5 L8.5 18 {E 5 14 3.5 4 0 360}",
    /* 'e' */ "M1.5 14 L8.5 14 {E 5 14 3.5 4 0 -320}",
    /* 'f' */ "M8 6 Q7 5 5.8 5 Q4 5 4 7.5 L4 18 M1.5 10 L7.5 10",
    /* 'g' */ "{E 5 14 3.5 4 0 360} M8.5 10 L8.5 19 Q8.5 22 5 22 Q3 22 2 21",
    /* 'h' */ "M1.5 5 L1.5 18 M1.5 13 Q2.5 10 5 10 Q8.5 10 8.5 13.5 L8.5 18",
    /* 'i' */ "M3 10 L5 10 L5 18 M2.5 18 L7.5 18 M5 6.2 L5 7.4",
    /* 'j' */ "M3.5 10 L6 10 L6 19.5 Q6 22 3.5 22 Q2.5 22 1.8 21.4 M6 6.2 L6 7.4",
    /* 'k' */ "M2 5 L2 18 M8 10 L2 15 M4.2 13.3 L8.5 18",
    /* 'l' */ "M2.5 5 L5 5 L5 16 Q5 18 7 18 L8 18",
    /* 'm' */
    "M1 10 L1 18 M1 12.5 Q1.5 10 3 10 Q5 10 5 12.5 L5 18 M5 12.5 Q5.5 10 7 10 Q9 10 9 12.5 "
    "L9 18",
    /* 'n' */ "M1.5 10 L1.5 18 M1.5 13 Q2.5 10 5 10 Q8.5 10 8.5 13.5 L8.5 18",
    /* 'o' */ "{E 5 14 3.5 4 0 360}",
    /* 'p' */ "M1.5 10 L1.5 22 {E 5 14 3.5 4 0 360}",
    /* 'q' */ "M8.5 10 L8.5 22 {E 5 14 3.5 4 0 360}",
    /* 'r' */ "M2.5 10 L2.5 18 M2.5 13.5 Q3.5 10 6.5 10 Q7.8 10 8.5 10.8",
    /* 's' */
    "M8 11.2 Q7 10 5 10 Q2 10 2 12 Q2 13.6 5 14 Q8.2 14.4 8.2 16 Q8.2 18 5 18 Q2.6 18 1.6 16.6",
    /* 't' */ "M4 6.5 L4 15.5 Q4 18 6.5 18 Q7.7 18 8.3 17.4 M1.5 10 L8 10",
    /* 'u' */ "M1.5 10 L1.5 14.5 Q1.5 18 5 18 Q7.5 18 8.5 15 M8.5 10 L8.5 18",
    /* 'v' */ "M1.5 10 L5 18 L8.5 10",
    /* 'w' */ "M0.8 10 L2.8 18 L5 12 L7.2 18 L9.2 10",
    /* 'x' */ "M1.8 10 L8.2 18 M8.2 10 L1.8 18",
    /* 'y' */ "M1.5 10 L5 18 M8.5 10 L4.2 20.5 Q3.6 22 2 22",
    /* 'z' */ "M2 10 L8 10 L2 18 L8 18",
    /* '{' */ "M7 5 Q4.5 5 4.5 7.5 L4.5 11 Q4.5 13 3 13 Q4.5 13 4.5 15 L4.5 18.5 Q4.5 21 7 21",
    /* '|' */ "M5 4 L5 22",
    /* '}' */ "M3 5 Q5.5 5 5.5 7.5 L5.5 11 Q5.5 13 7 13 Q5.5 13 5.5 15 L5.5 18.5 Q5.5 21 3 21",
    /* '~' */ "M1.8 14.5 Q3.2 12.5 5 13.8 Q6.8 15.1 8.2 13.1",
};

/* One stroke being built: its points in design units. */
static double px[MAX_PTS], py[MAX_PTS];
static int npts;

static unsigned char out[65536];
static size_t nout;

static void emit(int b)
{
	if (nout == sizeof(out)) {
		fprintf(stderr, "mkstroke: font too large\n");
		exit(1);
	}
	out[nout++] = (unsigned char)b;
}

/* A coordinate in tenths of a unit, as one byte (never an end marker). */
static int tenths(double v, char ch)
{
	double w = v * 10.0;
	long t = (long)(w < 0 ? w - 0.5 : w + 0.5); /* nearest, halves away from 0 */

	if (t < 0 || t >= END_GLYPH) {
		fprintf(stderr, "mkstroke: '%c' has a point outside 0..25.3\n", ch);
		exit(1);
	}
	return (int)t;
}

static void flush(char ch)
{
	if (npts >= 2) {
		int last_x = -1, last_y = -1, kept = 0;

		for (int i = 0; i < npts; i++) {
			int x = tenths(px[i], ch), y = tenths(py[i], ch);

			if (x == last_x && y == last_y)
				continue; /* a repeated point adds nothing */
			emit(x);
			emit(y);
			last_x = x;
			last_y = y;
			kept++;
		}
		if (kept == 1) { /* a dot: keep it as a line of no length */
			emit(last_x);
			emit(last_y);
		}
		emit(END_LINE);
	}
	npts = 0;
}

static void add(double x, double y, char ch)
{
	if (npts == MAX_PTS) {
		fprintf(stderr, "mkstroke: '%c' has a stroke with too many points\n", ch);
		exit(1);
	}
	px[npts] = x;
	py[npts] = y;
	npts++;
}

static double number(const char **s)
{
	char *end;
	double v = strtod(*s, &end);

	if (end == *s) {
		fprintf(stderr, "mkstroke: bad number at \"%s\"\n", *s);
		exit(1);
	}
	*s = end;
	return v;
}

#define PI  3.14159265358979323846
#define LN2 0.69314718055994530942

static double absd(double v)
{
	return v < 0 ? -v : v;
}

/* sin x for |x| <= 2 pi: x brought into [-pi, pi], then the Taylor series. */
static double sin_series(double x)
{
	if (x > PI)
		x -= 2 * PI;
	if (x < -PI)
		x += 2 * PI;
	double term = x, sum = x;

	for (int k = 1; k < 20; k++) {
		term = -term * x * x / ((2 * k) * (2 * k + 1));
		sum += term;
	}
	return sum;
}

/* ln v for v > 0: v = m * 2^k with m in [1, 2), ln m = 2 atanh((m - 1) / (m + 1)). */
static double ln_series(double v)
{
	int k = 0;

	while (v >= 2) {
		v /= 2;
		k++;
	}
	while (v < 1) {
		v *= 2;
		k--;
	}
	double z = (v - 1) / (v + 1), z2 = z * z, term = z, sum = 0;

	for (int i = 1; i < 60; i += 2) {
		sum += term / i;
		term *= z2;
	}
	return 2 * sum + k * LN2;
}

/* e^y: y halved until small, the Taylor series, then squared back. */
static double exp_series(double y)
{
	int n = 0;

	while (absd(y) > 0.125) {
		y /= 2;
		n++;
	}
	double term = 1, sum = 1;

	for (int k = 1; k < 20; k++) {
		term = term * y / k;
		sum += term;
	}
	while (n--)
		sum *= sum;
	return sum;
}

/* |v|^e with the sign of v. */
static double signed_pow(double v, double e)
{
	if (v == 0)
		return 0;
	double r = exp_series(e * ln_series(absd(v)));

	return v < 0 ? -r : r;
}

/* Point at angle a (degrees) of the superellipse centred at cx, cy. */
static void super(double cx, double cy, double rx, double ry, double a, double *x, double *y)
{
	double r = a * PI / 180.0, e = 2.0 / BOWL_N;

	*x = cx + rx * signed_pow(sin_series(r + PI / 2), e);
	*y = cy + ry * signed_pow(sin_series(r), e);
}

static void glyph(char ch, const char *s)
{
	double cx = 0, cy = 0, sx = 0, sy = 0;

	npts = 0;
	while (*s) {
		char c = *s++;

		if (c == ' ')
			continue;
		if (c == 'M') {
			flush(ch);
			cx = sx = number(&s);
			cy = sy = number(&s);
			add(cx, cy, ch);
		} else if (c == 'L') {
			cx = number(&s);
			cy = number(&s);
			add(cx, cy, ch);
		} else if (c == 'Q') {
			double qx = number(&s), qy = number(&s), ex = number(&s), ey = number(&s);

			for (int i = 1; i <= Q_STEPS; i++) {
				double t = (double)i / Q_STEPS, u = 1 - t;

				add(u * u * cx + 2 * u * t * qx + t * t * ex,
				    u * u * cy + 2 * u * t * qy + t * t * ey, ch);
			}
			cx = ex;
			cy = ey;
		} else if (c == 'Z') {
			add(sx, sy, ch);
			cx = sx;
			cy = sy;
		} else if (c == '{' && *s == 'E') {
			s++;
			double ex = number(&s), ey = number(&s), rx = number(&s), ry = number(&s);
			double a0 = number(&s), a1 = number(&s);
			double span = absd(a1 - a0) / ARC_STEP;
			int steps = (int)span;

			if (steps < span)
				steps++;
			double x, y;

			while (*s == ' ')
				s++;
			if (*s++ != '}') {
				fprintf(stderr, "mkstroke: '%c': arc not closed\n", ch);
				exit(1);
			}
			flush(ch); /* an arc starts a stroke of its own */
			for (int i = 0; i <= steps; i++) {
				super(ex, ey, rx, ry, a0 + (a1 - a0) * i / steps, &x, &y);
				add(x, y, ch);
			}
			cx = x;
			cy = y;
		} else {
			fprintf(stderr, "mkstroke: '%c': unknown command %c\n", ch, c);
			exit(1);
		}
	}
	flush(ch);
	emit(END_GLYPH);
}

int main(int argc, char **argv)
{
	size_t start[LAST - FIRST + 1];

	if (argc != 2) {
		fprintf(stderr, "usage: mkstroke OUT.c\n");
		return 2;
	}
	for (int c = FIRST; c <= LAST; c++) {
		start[c - FIRST] = nout;
		glyph((char)c, glyphs[c - FIRST]);
	}

	FILE *f = fopen(argv[1], "w");

	if (!f) {
		perror(argv[1]);
		return 1;
	}
	fprintf(
	    f,
	    "/*\n * Project: Wyrm OS\n * Date: 2026-12-21\n * Authors: kwan, oda, sokpheng001\n"
	    " *\n * The fixed-width Wyrm Sans as strokes, made by tools/mkstroke.c from the\n"
	    " * letter skeletons there (do not edit: change those and run make stroke-font).\n"
	    " * Each glyph is a list of strokes, each a list of x, y points in tenths of a unit\n"
	    " * of a 10-unit-wide cell, ended by STROKE_END_LINE; STROKE_END_GLYPH ends the\n"
	    " * glyph.\n */\n\n#include \"lib/stroke.h\"\n\n/* clang-format off */\n");
	fprintf(f, "const u16 stroke_font_start[STROKE_LAST - STROKE_FIRST + 1] = {");
	for (int i = 0; i <= LAST - FIRST; i++)
		fprintf(f, "%s%zu,", i % 12 ? " " : "\n    ", start[i]);
	fprintf(f, "\n};\n\nconst u8 stroke_font_data[%zu] = {", nout);
	for (size_t i = 0; i < nout; i++)
		fprintf(f, "%s%d,", i % 16 ? " " : "\n    ", out[i]);
	fprintf(f, "\n};\n/* clang-format on */\n");
	if (fclose(f) != 0) {
		perror(argv[1]);
		return 1;
	}
	return 0;
}
