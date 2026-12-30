/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * PNG decoding (include/lib/png.h). The image data is the IDAT chunks joined, a zlib
 * stream (lib/inflate.c) holding each row as a filter type byte and the filtered bytes
 * (section 7.3); the filters are undone in place (section 9).
 */

#include "lib/png.h"
#include "lib/inflate.h"

static const u8 signature[8] = {137, 80, 78, 71, 13, 10, 26, 10}; /* 5.2 */

#define CHUNK_MAX    0x7fffffffu /* a chunk's length at most (5.3) */
#define IHDR_LEN     13u
#define DEPTH_8	     8u
#define COLOUR_RGB   2u
#define COLOUR_RGBA  6u
#define FILTER_NONE  0u
#define FILTER_SUB   1u
#define FILTER_UP    2u
#define FILTER_AVG   3u
#define FILTER_PAETH 4u

static u32 be32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3];
}

static bool is_type(const u8 *t, const char *want)
{
	return t[0] == (u8)want[0] && t[1] == (u8)want[1] && t[2] == (u8)want[2] &&
	       t[3] == (u8)want[3];
}

u32 png_crc32(u32 crc, const u8 *p, usize len)
{
	/* Bit by bit with the reflected polynomial 0xedb88320 (Annex D): no table, small. */
	crc = ~crc;
	while (len--) {
		crc ^= *p++;
		for (int k = 0; k < 8; k++)
			crc = crc >> 1 ^ (0xedb88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

/*
 * Walk the chunks: each whole with a right CRC, IHDR first, the IDATs one after another,
 * IEND last; no unknown critical chunk (an upper-case first letter, 5.4). Fills *info and
 * the IDATs' total length.
 */
static int walk(const u8 *data, usize len, struct png_info *info, usize *idat_total)
{
	usize at = sizeof(signature), idat = 0;
	bool header = false, in_idat = false, idat_done = false;

	if (!data || len < sizeof(signature))
		return PNG_BAD;
	for (usize i = 0; i < sizeof(signature); i++)
		if (data[i] != signature[i])
			return PNG_BAD;
	for (;;) {
		if (len - at < 12)
			return PNG_BAD; /* no IEND */
		u32 n = be32(data + at);
		const u8 *type = data + at + 4, *body = data + at + 8;

		if (n > CHUNK_MAX || len - at - 12 < n)
			return PNG_BAD;
		if (png_crc32(0, type, (usize)n + 4) != be32(body + n))
			return PNG_BAD;
		for (int k = 0; k < 4; k++)
			if (!((type[k] >= 'A' && type[k] <= 'Z') ||
			      (type[k] >= 'a' && type[k] <= 'z')))
				return PNG_BAD;
		at += 12 + (usize)n;
		if (!header) {
			/* IHDR (11.2.1): width, height, depth, colour type, methods. */
			if (!is_type(type, "IHDR") || n != IHDR_LEN)
				return PNG_BAD;
			u32 w = be32(body), h = be32(body + 4);

			if (w == 0 || h == 0 || w > CHUNK_MAX || h > CHUNK_MAX)
				return PNG_BAD;
			if (body[10] != 0 || body[11] != 0 || body[12] > 1)
				return PNG_BAD;
			if (body[8] != DEPTH_8 ||
			    (body[9] != COLOUR_RGB && body[9] != COLOUR_RGBA) || body[12] != 0)
				return PNG_UNSUPPORTED;
			if (w > PNG_MAX_SIDE || h > PNG_MAX_SIDE)
				return PNG_TOO_BIG;
			info->width = w;
			info->height = h;
			info->channels = body[9] == COLOUR_RGB ? 3 : 4;
			header = true;
			continue;
		}
		if (is_type(type, "IHDR"))
			return PNG_BAD;
		if (is_type(type, "IDAT")) {
			if (idat_done)
				return PNG_BAD; /* IDATs must follow each other */
			in_idat = true;
			idat += n;
			continue;
		}
		if (in_idat) {
			in_idat = false;
			idat_done = true;
		}
		if (is_type(type, "IEND")) {
			if (n != 0 || !idat_done)
				return PNG_BAD;
			break;
		}
		if (type[0] >= 'A' && type[0] <= 'Z' && !is_type(type, "PLTE"))
			return PNG_BAD; /* a critical chunk we do not know */
	}
	*idat_total = idat;
	return PNG_OK;
}

#define TABLES_ALIGN 8u
#define TABLES_ROOM  (sizeof(struct inflate_work) + TABLES_ALIGN)

int png_info(const u8 *data, usize len, struct png_info *info)
{
	usize idat = 0;
	int r = walk(data, len, info, &idat);

	if (r != PNG_OK)
		return r;
	/* The decompressor's tables (and room to align them), the IDATs joined, then the
	 * rows: a filter byte and width * channels bytes each. */
	info->work =
	    TABLES_ROOM + idat + (usize)info->height * (1 + (usize)info->width * info->channels);
	return PNG_OK;
}

/* The Paeth predictor (9.4). */
static u8 paeth(u8 a, u8 b, u8 c)
{
	s32 p = (s32)a + b - c, pa = p - a, pb = p - b, pc = p - c;

	pa = pa < 0 ? -pa : pa;
	pb = pb < 0 ? -pb : pb;
	pc = pc < 0 ? -pc : pc;
	return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/* v over bg by alpha a (0..255), each channel rounded to nearest. */
static u32 blend(u32 bg, u32 r, u32 g, u32 b, u32 a)
{
	u32 out = 0;
	const u32 fg[3] = {r, g, b};

	for (int k = 0; k < 3; k++) {
		u32 back = bg >> (16 - 8 * k) & 0xffu;
		u32 v = (fg[k] * a + back * (255u - a) + 127u) / 255u;

		out |= v << (16 - 8 * k);
	}
	return out;
}

int png_decode(const u8 *data, usize len, u32 bg, u32 *pixels, usize max_pixels, u8 *work,
	       usize work_cap, struct png_info *info)
{
	int r = png_info(data, len, info);

	if (r != PNG_OK)
		return r;
	usize w = info->width, h = info->height, ch = info->channels, stride = w * ch;
	usize raw_len = h * (1 + stride), idat = info->work - TABLES_ROOM - raw_len, got = 0;
	usize at = 8;

	if (!pixels || !work || max_pixels / h < w || work_cap < info->work)
		return PNG_TOO_BIG;
	/* The tables first, aligned; then the IDATs joined (walk checked every chunk). */
	usize pad = (TABLES_ALIGN - (usize)((uptr)work % TABLES_ALIGN)) % TABLES_ALIGN;
	struct inflate_work *tables = (struct inflate_work *)(void *)(work + pad);
	u8 *z = work + TABLES_ROOM, *raw = z + idat;
	usize zn = 0;

	for (;;) {
		u32 n = be32(data + at);
		const u8 *type = data + at + 4;

		if (is_type(type, "IDAT"))
			for (u32 i = 0; i < n; i++)
				z[zn++] = data[at + 8 + i];
		if (is_type(type, "IEND"))
			break;
		at += 12 + (usize)n;
	}
	if (inflate_zlib_work(tables, z, zn, raw, raw_len, &got, NULL) != INFLATE_OK ||
	    got != raw_len)
		return PNG_BAD;
	/* Undo the filters row by row (9.2); the bytes left of the first pixel and above
	 * the first row count as 0. */
	for (usize y = 0; y < h; y++) {
		u8 *row = raw + y * (1 + stride), *cur = row + 1;
		const u8 *up = y ? raw + (y - 1) * (1 + stride) + 1 : NULL;
		u8 f = row[0];

		if (f > FILTER_PAETH)
			return PNG_BAD;
		for (usize i = 0; i < stride; i++) {
			u8 a = i >= ch ? cur[i - ch] : 0, b = up ? up[i] : 0,
			   c = up && i >= ch ? up[i - ch] : 0;

			if (f == FILTER_SUB)
				cur[i] = (u8)(cur[i] + a);
			else if (f == FILTER_UP)
				cur[i] = (u8)(cur[i] + b);
			else if (f == FILTER_AVG)
				cur[i] = (u8)(cur[i] + ((u32)a + b) / 2);
			else if (f == FILTER_PAETH)
				cur[i] = (u8)(cur[i] + paeth(a, b, c));
		}
		for (usize x = 0; x < w; x++) {
			const u8 *p = cur + x * ch;

			pixels[y * w + x] = ch == 3 ? (u32)p[0] << 16 | (u32)p[1] << 8 | p[2]
						    : blend(bg, p[0], p[1], p[2], p[3]);
		}
	}
	return PNG_OK;
}
