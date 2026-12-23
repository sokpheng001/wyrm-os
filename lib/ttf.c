/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * TrueType font reader (include/lib/ttf.h), from the OpenType specification 1.9
 * (Microsoft): the table directory, head, maxp, hhea, hmtx, cmap format 4, loca and
 * glyf outlines, simple and composite. All values are big-endian; every read is checked against the
 * file's or the table's length first, in 64-bit sums so no offset can wrap.
 */

#include "lib/ttf.h"

#define TAG(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

#define HEAD_MAGIC	0x5f0f3cf5u
#define HEAD_LEN	54
#define MAXP_LEN	6
#define HHEA_LEN	36
#define UNITS_MIN	16 /* head.unitsPerEm's range */
#define UNITS_MAX	16384
#define MAX_TABLES	64
#define CMAP_SEG_MAX	8192 /* format 4 segments: at most 65536 / 8 */
#define GLYF_ON_CURVE	0x01
#define GLYF_X_SHORT	0x02
#define GLYF_Y_SHORT	0x04
#define GLYF_REPEAT	0x08
#define GLYF_X_SAME	0x10 /* or, with X_SHORT, positive */
#define GLYF_Y_SAME	0x20
#define GLYF_FLAG_RESV	0x80 /* a reserved bit: must be 0 */
#define GLYF_HEADER	10
#define COMP_WORDS	0x0001 /* composite glyph component flags */
#define COMP_XY		0x0002 /* the arguments are an offset, not point numbers */
#define COMP_SCALE	0x0008
#define COMP_MORE	0x0020
#define COMP_XY_SCALE	0x0040
#define COMP_2X2	0x0080
#define COMP_METRICS	0x0200 /* USE_MY_METRICS: the composite takes these metrics */
#define COMP_SCALED_OFF 0x0800
#define COMP_UNSCALED	0x1000
#define COMP_RESV	0xe010 /* reserved bits: must be 0 */
#define F2DOT14_ONE	0x4000 /* 1.0 in 2.14 fixed point */

static u16 rd16(const u8 *p)
{
	return (u16)((u16)p[0] << 8 | p[1]);
}

static u32 rd32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

/* Whether n bytes at off lie inside a block of len bytes. */
static bool fits(u64 off, u64 n, u64 len)
{
	return off <= len && n <= len - off;
}

struct table {
	u32 off, len;
};

static bool find(const u8 *d, usize len, u16 ntables, u32 tag, struct table *t)
{
	for (u32 i = 0; i < ntables; i++) {
		const u8 *e = d + 12 + 16 * i;

		if (rd32(e) != tag)
			continue;
		t->off = rd32(e + 8);
		t->len = rd32(e + 12);
		return fits(t->off, t->len, len);
	}
	return false;
}

/* The Unicode BMP format 4 subtable of the cmap table at t, checked: its offset and
 * length into f. */
static bool open_cmap(struct ttf_font *f, struct table t)
{
	const u8 *c = f->data + t.off;

	if (t.len < 4 || rd16(c) != 0)
		return false;
	u32 n = rd16(c + 2);

	if (!fits(4, 8ull * n, t.len))
		return false;
	for (u32 i = 0; i < n; i++) {
		u16 platform = rd16(c + 4 + 8 * i), encoding = rd16(c + 6 + 8 * i);
		u32 off = rd32(c + 8 + 8 * i);

		/* Windows Unicode BMP (3, 1) or Unicode (0, 0..4). */
		if (!((platform == 3 && encoding == 1) || (platform == 0 && encoding <= 4)))
			continue;
		if (!fits(off, 14, t.len) || rd16(c + off) != 4)
			continue;
		u32 len = rd16(c + off + 2), segx2 = rd16(c + off + 6);

		if (len < 16 || !fits(off, len, t.len) || segx2 == 0 || segx2 % 2 ||
		    segx2 / 2 > CMAP_SEG_MAX || 16ull + 4ull * segx2 > len)
			continue;
		/* The last segment must end at 0xffff, as the specification requires. */
		if (rd16(c + off + 14 + segx2 - 2) != 0xffff)
			continue;
		f->cmap4 = t.off + off;
		f->cmap4_len = len;
		return true;
	}
	return false;
}

bool ttf_open(struct ttf_font *f, const u8 *data, usize len)
{
	struct table head, maxp, hhea, hmtx, cmap, loca, glyf;

	if (!f || !data || len < 12)
		return false;
	u32 version = rd32(data);
	u16 ntables = rd16(data + 4);

	if ((version != 0x00010000u && version != TAG('t', 'r', 'u', 'e')) || ntables == 0 ||
	    ntables > MAX_TABLES || !fits(12, 16ull * ntables, len))
		return false;
	if (!find(data, len, ntables, TAG('h', 'e', 'a', 'd'), &head) ||
	    !find(data, len, ntables, TAG('m', 'a', 'x', 'p'), &maxp) ||
	    !find(data, len, ntables, TAG('h', 'h', 'e', 'a'), &hhea) ||
	    !find(data, len, ntables, TAG('h', 'm', 't', 'x'), &hmtx) ||
	    !find(data, len, ntables, TAG('c', 'm', 'a', 'p'), &cmap) ||
	    !find(data, len, ntables, TAG('l', 'o', 'c', 'a'), &loca) ||
	    !find(data, len, ntables, TAG('g', 'l', 'y', 'f'), &glyf))
		return false;
	if (head.len < HEAD_LEN || maxp.len < MAXP_LEN || hhea.len < HHEA_LEN)
		return false;
	const u8 *h = data + head.off;
	u16 units = rd16(h + 18), loca_format = rd16(h + 50);

	if (rd32(h + 12) != HEAD_MAGIC || units < UNITS_MIN || units > UNITS_MAX || loca_format > 1)
		return false;
	u16 nglyphs = rd16(data + maxp.off + 4);
	const u8 *hh = data + hhea.off;
	u16 nhm = rd16(hh + 34);

	if (nglyphs == 0 || nhm == 0 || nhm > nglyphs)
		return false;
	if (4ull * nhm + 2ull * (nglyphs - nhm) > hmtx.len)
		return false;
	if ((u64)(nglyphs + 1) * (loca_format ? 4 : 2) > loca.len)
		return false;

	f->data = data;
	f->len = len;
	f->glyf = glyf.off;
	f->glyf_len = glyf.len;
	f->loca = loca.off;
	f->hmtx = hmtx.off;
	f->units_per_em = units;
	f->num_glyphs = nglyphs;
	f->num_hmetrics = nhm;
	f->long_loca = loca_format == 1;
	f->ascent = (s16)rd16(hh + 4);
	f->descent = (s16)rd16(hh + 6);
	f->line_gap = (s16)rd16(hh + 8);
	return open_cmap(f, cmap);
}

u32 ttf_glyph_index(const struct ttf_font *f, u32 c)
{
	if (!f || c > 0xffff)
		return 0;
	const u8 *t = f->data + f->cmap4;
	u32 segx2 = rd16(t + 6);
	const u8 *ends = t + 14, *starts = ends + segx2 + 2, *deltas = starts + segx2,
		 *ranges = deltas + segx2;

	for (u32 i = 0; i < segx2; i += 2) {
		if (c > rd16(ends + i))
			continue;
		u16 start = rd16(starts + i);

		if (c < start)
			return 0;
		u16 delta = rd16(deltas + i), range = rd16(ranges + i);

		if (range == 0)
			return (u16)(c + delta);
		/* idRangeOffset counts bytes from its own place to the glyph id array entry. */
		u64 at = (u64)(ranges + i - t) + range + 2ull * (c - start);

		if (!fits(at, 2, f->cmap4_len))
			return 0;
		u16 g = rd16(t + at);

		g = g ? (u16)(g + delta) : 0;
		return g < f->num_glyphs ? g : 0;
	}
	return 0;
}

/* Where glyph g's data lies in glyf, checked. */
static bool locate(const struct ttf_font *f, u32 g, u32 *off, u32 *len)
{
	const u8 *l = f->data + f->loca;
	u32 a, b;

	if (f->long_loca) {
		a = rd32(l + 4 * g);
		b = rd32(l + 4 * g + 4);
	} else {
		a = 2u * rd16(l + 2 * g);
		b = 2u * rd16(l + 2 * g + 2);
	}
	if (a > b || b > f->glyf_len)
		return false;
	*off = f->glyf + a;
	*len = b - a;
	return true;
}

static bool add(struct ttf_outline *o, s32 x, s32 y, bool on)
{
	if (o->npoints == TTF_MAX_POINTS)
		return false;
	o->pt[o->npoints++] = (struct ttf_point){(s16)x, (s16)y, on};
	return true;
}

/* Contour from..to of the raw points into o, starting on the curve, with the on-curve
 * point implied between two control points (their midpoint) made explicit. */
static bool convert(struct ttf_outline *o, const s16 *x, const s16 *y, const u8 *fl, u32 from,
		    u32 to)
{
	u32 n = to - from + 1, s = 0;

	/* Start at an on-curve point, or at the midpoint of the first two control points. */
	while (s < n && !(fl[from + s] & GLYF_ON_CURVE))
		s++;
	if (s == n) {
		/* Only control points: start at the one implied between the last and first. */
		u32 l = from + n - 1;

		if (!add(o, (x[l] + x[from]) / 2, (y[l] + y[from]) / 2, true))
			return false;
		s = 0;
	}
	bool prev_on = true;
	u16 first = o->npoints;

	for (u32 k = 0; k < n; k++) {
		u32 i = from + (s + k) % n;
		bool on = fl[i] & GLYF_ON_CURVE;

		if (!on && !prev_on) {
			u32 p = from + (s + k + n - 1) % n;

			if (!add(o, (x[p] + x[i]) / 2, (y[p] + y[i]) / 2, true))
				return false;
		}
		if (!add(o, x[i], y[i], on))
			return false;
		prev_on = on;
	}
	/* A control point last needs nothing more: the contour closes on its first point,
	 * which is on the curve. A contour of one or two points has no area; it is kept, as
	 * fonts use them as anchors, and draws nothing. */
	if (o->npoints == first)
		return true;
	if (o->ncontours == TTF_MAX_CONTOURS)
		return false;
	o->end[o->ncontours++] = (u16)(o->npoints - 1);
	return true;
}

/* Glyph g's advance and left side bearing from hmtx (checked in ttf_open): glyphs past
 * the last full metric share its advance and have their own bearing. */
static void hmetrics(const struct ttf_font *f, u32 g, struct ttf_outline *o)
{
	u32 m = g < f->num_hmetrics ? g : f->num_hmetrics - 1u;
	const u8 *hm = f->data + f->hmtx;

	o->advance = rd16(hm + 4 * m);
	o->lsb = g < f->num_hmetrics
		     ? (s16)rd16(hm + 4 * g + 2)
		     : (s16)rd16(hm + 4 * f->num_hmetrics + 2 * (g - f->num_hmetrics));
}

/* A glyph and its components read into the outline's working space: the points as stored
 * (no implied points yet), components already moved into place. */
struct load {
	const struct ttf_font *f;
	struct ttf_outline *o;
	u32 npts, nc;	/* points and contours so far */
	u32 components; /* components still allowed */
};

/* A simple glyph's nc contours, from p (after the header) to e, added to ld. */
static bool simple(struct load *ld, const u8 *p, const u8 *e, u32 nc)
{
	struct ttf_outline *o = ld->o;
	u32 base = ld->npts, npts = 0;

	if (nc > TTF_MAX_CONTOURS - ld->nc)
		return false;
	if ((usize)(e - p) < 2u * nc + 2u)
		return false;
	for (u32 k = 0; k < nc; k++) {
		u32 end = rd16(p + 2 * k);

		/* Each contour ends after the one before. */
		if ((k > 0 && end < npts) || base + end >= TTF_MAX_POINTS)
			return false;
		o->raw_end[ld->nc + k] = (u16)(base + end);
		npts = end + 1u;
	}
	p += 2 * nc;
	u32 ninstr = rd16(p);

	p += 2;
	if ((usize)(e - p) < ninstr)
		return false;
	p += ninstr; /* hinting instructions: not used */

	u8 *fl = o->raw_flags + base;

	/* Flags, with repeats. */
	for (u32 i = 0; i < npts;) {
		if (p >= e)
			return false;
		u8 v = *p++;
		u32 rep = 1;

		if (v & GLYF_FLAG_RESV)
			return false;
		if (v & GLYF_REPEAT) {
			if (p >= e)
				return false;
			rep += *p++;
		}
		if (rep > npts - i)
			return false;
		while (rep--)
			fl[i++] = v;
	}
	/* x, then y: each a byte (with its sign in the flags), the same as before, or a
	 * signed 16-bit change. */
	for (u32 axis = 0; axis < 2; axis++) {
		u8 shrt = axis ? GLYF_Y_SHORT : GLYF_X_SHORT,
		   same = axis ? GLYF_Y_SAME : GLYF_X_SAME;
		s16 *v = (axis ? o->raw_y : o->raw_x) + base;
		s32 at = 0;

		for (u32 i = 0; i < npts; i++) {
			if (fl[i] & shrt) {
				if (p >= e)
					return false;
				at += fl[i] & same ? *p : -(s32)*p;
				p++;
			} else if (!(fl[i] & same)) {
				if (e - p < 2)
					return false;
				at += (s16)rd16(p);
				p += 2;
			}
			if (at < -32768 || at > 32767)
				return false;
			v[i] = (s16)at;
		}
	}
	ld->npts = base + npts;
	ld->nc += nc;
	return true;
}

/* v / 2^14 rounded to the nearest whole number (halves up), for F2Dot14 products. */
static s64 f2dot14(s64 v)
{
	v += F2DOT14_ONE / 2;
	return v >= 0 ? v / F2DOT14_ONE : -((-v + F2DOT14_ONE - 1) / F2DOT14_ONE);
}

static bool in_s16(s64 v)
{
	return v >= -32768 && v <= 32767;
}

static bool load_glyph(struct load *ld, u32 g, u32 depth, bool metrics);

/*
 * A composite glyph's components, from p (after the header) to e. Each names a glyph, a
 * transform (none, one scale, an x and a y scale, or a 2x2 matrix, in F2Dot14) and where
 * it goes: an offset, or a point of the glyph so far matched to a point of the component.
 * Without either offset flag the offset is not scaled, as Microsoft's rasterizer does.
 */
static bool composite(struct load *ld, const u8 *p, const u8 *e, u32 depth, bool metrics)
{
	struct ttf_outline *o = ld->o;
	u32 start = ld->npts;
	u16 flags;

	if (depth == TTF_MAX_DEPTH)
		return false; /* too deep, or a glyph made of itself */
	do {
		if (ld->components == 0 || e - p < 4)
			return false;
		ld->components--;
		flags = rd16(p);
		u32 child = rd16(p + 2);

		p += 4;
		u32 nscale =
		    !!(flags & COMP_SCALE) + !!(flags & COMP_XY_SCALE) + !!(flags & COMP_2X2);

		if ((flags & COMP_RESV) || nscale > 1 ||
		    ((flags & COMP_SCALED_OFF) && (flags & COMP_UNSCALED)))
			return false;
		u32 alen = flags & COMP_WORDS ? 4 : 2;
		u32 slen = flags & COMP_SCALE ? 2 : flags & COMP_XY_SCALE ? 4 : nscale ? 8 : 0;

		if ((usize)(e - p) < alen + slen)
			return false;
		s32 a1, a2;

		if (flags & COMP_WORDS) {
			a1 = rd16(p);
			a2 = rd16(p + 2);
			if (flags & COMP_XY) {
				a1 = (s16)a1;
				a2 = (s16)a2;
			}
		} else {
			a1 = p[0];
			a2 = p[1];
			if (flags & COMP_XY) {
				a1 = (s8)a1;
				a2 = (s8)a2;
			}
		}
		p += alen;
		/* x' = xx x + yx y, y' = xy x + yy y (the file's order: xx, xy, yx, yy). */
		s32 xx = F2DOT14_ONE, xy = 0, yx = 0, yy = F2DOT14_ONE;

		if (flags & COMP_SCALE) {
			xx = yy = (s16)rd16(p);
		} else if (flags & COMP_XY_SCALE) {
			xx = (s16)rd16(p);
			yy = (s16)rd16(p + 2);
		} else if (flags & COMP_2X2) {
			xx = (s16)rd16(p);
			xy = (s16)rd16(p + 2);
			yx = (s16)rd16(p + 4);
			yy = (s16)rd16(p + 6);
		}
		p += slen;

		u32 base = ld->npts;

		if (!load_glyph(ld, child, depth + 1, metrics && (flags & COMP_METRICS)))
			return false;
		for (u32 i = base; nscale && i < ld->npts; i++) {
			s64 x = o->raw_x[i], y = o->raw_y[i];
			s64 nx = f2dot14(xx * x + yx * y), ny = f2dot14(xy * x + yy * y);

			if (!in_s16(nx) || !in_s16(ny))
				return false;
			o->raw_x[i] = (s16)nx;
			o->raw_y[i] = (s16)ny;
		}
		s64 dx, dy;

		if (flags & COMP_XY) {
			dx = a1;
			dy = a2;
			if (flags & COMP_SCALED_OFF) {
				dx = f2dot14((s64)xx * a1 + (s64)yx * a2);
				dy = f2dot14((s64)xy * a1 + (s64)yy * a2);
			}
		} else {
			/* Point a1 of the glyph so far onto point a2 of this component. */
			if ((u32)a1 >= base - start || (u32)a2 >= ld->npts - base)
				return false;
			dx = (s64)o->raw_x[start + a1] - o->raw_x[base + a2];
			dy = (s64)o->raw_y[start + a1] - o->raw_y[base + a2];
		}
		for (u32 i = base; (dx || dy) && i < ld->npts; i++) {
			s64 x = o->raw_x[i] + dx, y = o->raw_y[i] + dy;

			if (!in_s16(x) || !in_s16(y))
				return false;
			o->raw_x[i] = (s16)x;
			o->raw_y[i] = (s16)y;
		}
	} while (flags & COMP_MORE);
	/* Hinting instructions may follow (COMP_INSTR): not used. */
	return true;
}

/* Glyph g into ld; its metrics into the outline too when metrics is set. */
static bool load_glyph(struct load *ld, u32 g, u32 depth, bool metrics)
{
	u32 off, len;

	if (g >= ld->f->num_glyphs || !locate(ld->f, g, &off, &len))
		return false;
	if (metrics)
		hmetrics(ld->f, g, ld->o);
	if (len == 0)
		return true; /* no outline */
	if (len < GLYF_HEADER)
		return false;
	const u8 *p = ld->f->data + off, *e = p + len;
	s16 nc = (s16)rd16(p);

	p += GLYF_HEADER;
	return nc >= 0 ? simple(ld, p, e, (u32)nc) : composite(ld, p, e, depth, metrics);
}

bool ttf_glyph(const struct ttf_font *f, u32 g, struct ttf_outline *out)
{
	if (!f || !out)
		return false;
	struct load ld = {f, out, 0, 0, TTF_MAX_COMPONENTS};

	out->npoints = out->ncontours = 0;
	if (!load_glyph(&ld, g, 0, true))
		return false;
	for (u32 k = 0; k < ld.nc; k++)
		if (!convert(out, out->raw_x, out->raw_y, out->raw_flags,
			     k ? out->raw_end[k - 1] + 1u : 0u, out->raw_end[k]))
			return false;
	return true;
}
