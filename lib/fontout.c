/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * The font reader's answer (include/lib/fontout.h): written by the font reader program,
 * checked by the kernel. The checker trusts nothing in the answer: every count is
 * checked against the bytes really there, in 64-bit sums so nothing can wrap.
 */

#include "lib/fontout.h"

static void put16(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
}

static void put32(u8 *p, u32 v)
{
	put16(p, v);
	put16(p + 2, v >> 16);
}

static u16 get16(const u8 *p)
{
	return (u16)(p[0] | p[1] << 8);
}

static u32 get32(const u8 *p)
{
	return get16(p) | (u32)get16(p + 2) << 16;
}

long fontout_write(const struct ttf_font *f, u32 first, u32 count, struct ttf_outline *work,
		   u8 *out, usize cap)
{
	u64 at = FONTOUT_HEADER;

	if (!f || !work || !out || count == 0 || count > FONTOUT_MAX_CHARS || cap < at ||
	    first > 0xffffffffu - (count - 1))
		return -1;
	for (u32 i = 0; i < count; i++) {
		u32 code = first + i, g = ttf_glyph_index(f, code);
		u8 status = g ? FONTOUT_OK : FONTOUT_MISSING;

		if (!ttf_glyph(f, g, work)) {
			status = FONTOUT_UNREADABLE;
			work->npoints = work->ncontours = 0;
			work->advance = 0;
			work->lsb = 0;
		}
		u64 need =
		    FONTOUT_RECORD + 2ull * work->ncontours + (u64)FONTOUT_POINT * work->npoints;

		if (need > cap - at)
			return -1;
		u8 *p = out + at;

		put32(p, code);
		p[4] = status;
		p[5] = 0;
		put16(p + 6, work->advance);
		put16(p + 8, (u16)work->lsb);
		put16(p + 10, work->ncontours);
		put16(p + 12, work->npoints);
		p += FONTOUT_RECORD;
		for (u32 k = 0; k < work->ncontours; k++, p += 2)
			put16(p, work->end[k]);
		for (u32 k = 0; k < work->npoints; k++, p += FONTOUT_POINT) {
			put16(p, (u16)work->pt[k].x);
			put16(p + 2, (u16)work->pt[k].y);
			p[4] = work->pt[k].on ? 1 : 0;
		}
		at += need;
	}
	put32(out, FONTOUT_MAGIC);
	put32(out + 4, (u32)at);
	put32(out + 8, count);
	put16(out + 12, f->units_per_em);
	put16(out + 14, (u16)f->ascent);
	put16(out + 16, (u16)f->descent);
	put16(out + 18, (u16)f->line_gap);
	return (long)at;
}

usize fontout_glyph(const u8 *buf, const struct fontout_header *h, usize at, u32 code,
		    struct ttf_outline *o, u8 *status)
{
	if (!buf || !h || !o || !status || at < FONTOUT_HEADER ||
	    (u64)at + FONTOUT_RECORD > h->bytes)
		return 0;
	const u8 *p = buf + at;
	u32 nc = get16(p + 10), np = get16(p + 12);

	if (get32(p) != code || p[4] > FONTOUT_UNREADABLE || p[5] != 0)
		return 0;
	if (nc > TTF_MAX_CONTOURS || np > TTF_MAX_POINTS || (nc == 0) != (np == 0) ||
	    (p[4] == FONTOUT_UNREADABLE && np != 0))
		return 0;
	u64 next = (u64)at + FONTOUT_RECORD + 2ull * nc + (u64)FONTOUT_POINT * np;

	if (next > h->bytes)
		return 0;
	*status = p[4];
	o->advance = get16(p + 6);
	o->lsb = (s16)get16(p + 8);
	o->ncontours = (u16)nc;
	o->npoints = (u16)np;
	p += FONTOUT_RECORD;
	for (u32 k = 0; k < nc; k++, p += 2) {
		o->end[k] = get16(p);
		/* Each contour ends after the one before; the last ends at the last point. */
		if ((k > 0 && o->end[k] <= o->end[k - 1]) || o->end[k] >= np)
			return 0;
	}
	if (nc && o->end[nc - 1] != np - 1)
		return 0;
	for (u32 k = 0; k < np; k++, p += FONTOUT_POINT) {
		if (p[4] > 1)
			return 0;
		o->pt[k].x = (s16)get16(p);
		o->pt[k].y = (s16)get16(p + 2);
		o->pt[k].on = p[4] == 1;
	}
	/* Our outline form: each contour starts on the curve, no two control points follow. */
	for (u32 k = 0, s = 0; k < nc; s = o->end[k++] + 1u) {
		if (!o->pt[s].on)
			return 0;
		for (u32 i = s + 1; i <= o->end[k]; i++)
			if (!o->pt[i].on && !o->pt[i - 1].on)
				return 0;
	}
	return (usize)next;
}

bool fontout_check(const u8 *buf, usize len, u32 first, u32 count, struct fontout_header *h,
		   struct ttf_outline *work)
{
	if (!buf || !h || !work || len < FONTOUT_HEADER || get32(buf) != FONTOUT_MAGIC)
		return false;
	h->bytes = get32(buf + 4);
	h->count = get32(buf + 8);
	h->units_per_em = get16(buf + 12);
	h->ascent = (s16)get16(buf + 14);
	h->descent = (s16)get16(buf + 16);
	h->line_gap = (s16)get16(buf + 18);
	if (h->bytes > len || h->bytes < FONTOUT_HEADER || h->count != count || count == 0 ||
	    count > FONTOUT_MAX_CHARS || first > 0xffffffffu - (count - 1) ||
	    h->units_per_em < 16 || h->units_per_em > 16384)
		return false;
	usize at = FONTOUT_HEADER;

	for (u32 i = 0; i < count; i++) {
		u8 status;

		at = fontout_glyph(buf, h, at, first + i, work, &status);
		if (!at)
			return false;
	}
	return at == h->bytes;
}
