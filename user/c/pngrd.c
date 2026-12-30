/*
 * Project: Wyrm OS
 * Date: 2026-12-30
 * Authors: kwan, oda, sokpheng001
 *
 * PNGRD.BIN: the photo reader, run by the kernel with no permissions at all (as the font
 * reader is). Its input area holds a PNG file from anywhere. Run with argument 0, it
 * answers the picture's size and the work room a second run needs; run with the screen's
 * size (PHOTO_ARG), it decodes the picture with lib/png.c, scales it to cover the screen
 * with lib/photo.c and answers the screen's pixels (include/lib/photo.h). A file that
 * tricks the decoder can do no more than make this program answer wrong colours or end:
 * it holds no permission, reaches no file and no window, and sees only its own memory.
 * The stack is one page, so all the decoding room is in the output area, after the
 * answer; the kernel uses only the answer.
 */

#include "lib/photo.h"
#include "lib/png.h"
#include "wyrm.h"

#define ALIGN 8u

static void header(u8 *out, u32 w, u32 h, u32 work)
{
	struct photo_header *hd = (struct photo_header *)(void *)out;

	hd->magic = PHOTO_MAGIC;
	hd->width = w;
	hd->height = h;
	hd->work = work;
}

/* The work room the picture needs: its pixels, then the decoder's room, 8-byte aligned. */
static usize work_for(const struct png_info *info)
{
	return (usize)info->width * info->height * 4u + info->work + ALIGN;
}

long main(long arg)
{
	wyrm_word in_len, out_len;
	const u8 *in = wyrm_area(SYS_AREA_INPUT, &in_len);
	u8 *out = wyrm_area(SYS_AREA_OUTPUT, &out_len);
	u64 a = (u64)arg;
	u32 dw = (u32)(a & 0xffffu), dh = (u32)(a >> 16 & 0xffffu), bg = (u32)(a >> 32);
	struct png_info info;

	if (!in || !out)
		return PHOTORD_NO_AREAS;
	if ((a >> 56) != 0 || (dw == 0) != (dh == 0) || dw > PHOTO_MAX_SIDE || dh > PHOTO_MAX_SIDE)
		return PHOTORD_BAD_ARG;
	if (out_len < PHOTO_HEADER)
		return PHOTORD_NO_ROOM;
	if (png_info(in, in_len, &info) != PNG_OK)
		return PHOTORD_BAD_PHOTO;
	usize work = work_for(&info);

	if (work > PHOTO_WORK_MAX)
		return PHOTORD_TOO_BIG;
	if (dw == 0) {
		header(out, info.width, info.height, (u32)work);
		return PHOTORD_OK;
	}
	usize answer = PHOTO_HEADER + (usize)dw * dh * 4u;

	if (out_len < answer || out_len - answer < work)
		return PHOTORD_NO_ROOM;
	/* The picture's pixels 8-byte aligned after the answer, then the decoder's room. */
	uptr at = ((uptr)out + answer + ALIGN - 1) & ~(uptr)(ALIGN - 1);
	u32 *src = (u32 *)at;
	u8 *dec = (u8 *)(at + (usize)info.width * info.height * 4u);
	usize dec_cap = (uptr)out + out_len - (uptr)dec;

	if (png_decode(in, in_len, bg, src, (usize)info.width * info.height, dec, dec_cap, &info) !=
	    PNG_OK)
		return PHOTORD_BAD_PHOTO;
	photo_cover(src, info.width, info.height, (u32 *)(void *)(out + PHOTO_HEADER), dw, dh);
	header(out, dw, dh, 0);
	return PHOTORD_OK;
}
