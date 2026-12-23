/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Text in an added font (include/lib/fonttext.h). Each glyph is filled into a coverage
 * map just big enough for its points at this size (cut to FONTTEXT_BOX and to what is
 * visible), then blended into the surface pixel by pixel.
 */

#include "lib/fonttext.h"
#include "lib/stroke.h"

bool fonttext_open(struct fonttext_font *f, const u8 *answer, const struct fontout_header *h,
		   u32 first, u32 count, struct fonttext_work *w)
{
	usize at = FONTOUT_HEADER;
	u8 status;

	if (!f || !answer || !h || !w || count == 0 || count > FONTOUT_MAX_CHARS)
		return false;
	f->answer = answer;
	f->h = *h;
	f->first = first;
	f->count = count;
	for (u32 i = 0; i < count; i++) {
		f->offset[i] = (u32)at;
		at = fontout_glyph(answer, h, at, first + i, &w->glyph, &status);
		if (!at)
			return false;
	}
	return true;
}

/* Character c's outline into w->glyph; false if c is not in the answer. */
static bool glyph_of(const struct fonttext_font *f, u8 c, struct fonttext_work *w)
{
	u8 status;

	if (c < f->first || c - f->first >= f->count)
		return false;
	return fontout_glyph(f->answer, &f->h, f->offset[c - f->first], c, &w->glyph, &status) != 0;
}

/* Font units to 1/256 pixel at size, rounded down. */
static s64 to_sub(s64 v, u32 size, u32 upem)
{
	s64 p = v * size * OUTLINE_SUB;

	return p >= 0 ? p / upem : -((-p + upem - 1) / upem);
}

static s32 floor_px(s64 sub)
{
	return (s32)(sub >= 0 ? sub / OUTLINE_SUB : -((-sub + OUTLINE_SUB - 1) / OUTLINE_SUB));
}

s64 fonttext_width(const struct fonttext_font *f, const char *s, usize len, u32 size)
{
	s64 w = 0;

	for (usize i = 0; i < len; i++) {
		u8 c = (u8)s[i];

		if (c < f->first || c - f->first >= f->count)
			continue;
		/* The advance is the record's u16 at 6 (checked by fonttext_open's walk). */
		const u8 *r = f->answer + f->offset[c - f->first] + 6;

		w += to_sub((u16)(r[0] | r[1] << 8), size, f->h.units_per_em);
	}
	return w;
}

bool fonttext_draw(struct gfx_surface *dst, struct gfx_rect clip, const struct fonttext_font *f,
		   s32 x, s32 y, u32 size, const char *s, usize len, u32 color,
		   struct fonttext_work *w)
{
	if (!dst || !f || !w || size == 0 || size > FONTTEXT_MAX_SIZE)
		return false;
	struct gfx_rect lim = gfx_rect_intersect(clip, gfx_surface_rect(dst));
	s64 pen = x;
	u32 upem = f->h.units_per_em;

	for (usize i = 0; i < len; i++) {
		if (!glyph_of(f, (u8)s[i], w))
			continue;
		const struct ttf_outline *g = &w->glyph;
		s64 advance = to_sub(g->advance, size, upem);

		if (g->npoints == 0 || gfx_rect_empty(lim)) {
			pen += advance;
			continue;
		}
		/* The points' box at this size, in pixels, one pixel more each way. */
		s32 xmin = g->pt[0].x, xmax = xmin, ymin = g->pt[0].y, ymax = ymin;

		for (u32 k = 1; k < g->npoints; k++) {
			xmin = g->pt[k].x < xmin ? g->pt[k].x : xmin;
			xmax = g->pt[k].x > xmax ? g->pt[k].x : xmax;
			ymin = g->pt[k].y < ymin ? g->pt[k].y : ymin;
			ymax = g->pt[k].y > ymax ? g->pt[k].y : ymax;
		}
		s32 y_sub = y * OUTLINE_SUB;
		struct gfx_rect box = {floor_px(pen + to_sub(xmin, size, upem)) - 1,
				       floor_px(y_sub - to_sub(ymax, size, upem)) - 1, 0, 0};

		box.w = floor_px(pen + to_sub(xmax, size, upem)) + 2 - box.x;
		box.h = floor_px(y_sub - to_sub(ymin, size, upem)) + 2 - box.y;
		box = gfx_rect_intersect(box, lim);
		if (box.w > FONTTEXT_BOX)
			box.w = FONTTEXT_BOX;
		if (box.h > FONTTEXT_BOX)
			box.h = FONTTEXT_BOX;
		/* The origin relative to the box, in 1/256 pixel. */
		s64 ox = pen - (s64)box.x * OUTLINE_SUB, oy = (s64)(y - box.y) * OUTLINE_SUB;

		if (!gfx_rect_empty(box) && ox > -OUTLINE_MAX_ORIGIN && ox < OUTLINE_MAX_ORIGIN &&
		    oy > -OUTLINE_MAX_ORIGIN && oy < OUTLINE_MAX_ORIGIN &&
		    outline_fill(g, upem, size, (s32)ox, (s32)oy, w->alpha, w->acc, (u32)box.w,
				 (u32)box.h)) {
			for (s32 r = 0; r < box.h; r++) {
				u32 *row = dst->pixels + (usize)(box.y + r) * dst->stride + box.x;
				const u8 *a = w->alpha + (usize)r * (u32)box.w;

				for (s32 c = 0; c < box.w; c++)
					if (a[c])
						row[c] = stroke_blend(row[c], color, a[c]);
			}
		}
		pen += advance;
	}
	return true;
}

#define SAMPLE_BG  0x00ffffffu
#define SAMPLE_INK 0x001c1c24u

u32 fonttext_sample(struct gfx_surface *s, const struct fonttext_font *f, const char *name,
		    struct fonttext_work *w)
{
	static const char *const lines[] = {
	    "The quick brown fox jumps over the lazy dog.",
	    "Wyrm OS 0123456789",
	    "Aa Gg Qq &?!",
	};
	static const u32 sizes[] = {16, 28, 44};
	static const s32 baselines[] = {58, 106, 170};
	usize n = 0;
	u32 inked = 0;

	if (!s || !f || !name || s->width < FONTTEXT_SAMPLE_W || s->height < FONTTEXT_SAMPLE_H)
		return 0;
	struct gfx_rect all = gfx_surface_rect(s);

	gfx_fill_rect(s, all, all, SAMPLE_BG);
	while (name[n])
		n++;
	(void)fonttext_draw(s, all, f, 16 * OUTLINE_SUB, 26, 18, name, n, SAMPLE_INK, w);
	for (u32 i = 0; i < 3; i++) {
		usize len = 0;

		while (lines[i][len])
			len++;
		(void)fonttext_draw(s, all, f, 16 * OUTLINE_SUB, baselines[i], sizes[i], lines[i],
				    len, SAMPLE_INK, w);
	}
	for (u32 y = 0; y < s->height; y++)
		for (u32 x = 0; x < s->width; x++)
			inked += s->pixels[(usize)y * s->stride + x] != SAMPLE_BG;
	return inked;
}
