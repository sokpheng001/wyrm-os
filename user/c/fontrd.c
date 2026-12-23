/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * FONTRD.BIN: the font reader, run by the kernel with no permissions at all. Its input
 * area holds a TrueType or OpenType font file from anywhere; its argument names the
 * characters (the first in the low 32 bits, how many in the high 32). It reads the file
 * with lib/ttf.c and writes the characters' outlines into its output area in the form
 * of include/lib/fontout.h, which the kernel checks before using. A file that tricks
 * the reader can do no more than make this program write a wrong answer (refused by
 * the check) or end: it holds no permission, reaches no file and no window, and sees
 * only its own memory. The outline being read is kept at the end of the output area,
 * as the stack is one page; the kernel reads only the answer's own bytes.
 */

#include "lib/fontout.h"
#include "lib/ttf.h"
#include "wyrm.h"

long main(long arg)
{
	wyrm_word in_len, out_len;
	const u8 *in = wyrm_area(SYS_AREA_INPUT, &in_len);
	u8 *out = wyrm_area(SYS_AREA_OUTPUT, &out_len);
	u32 first = (u32)arg, count = (u32)((unsigned long)arg >> 32);
	struct ttf_font f;

	if (!in || !out)
		return FONTRD_NO_AREAS;
	if (count == 0 || count > FONTOUT_MAX_CHARS)
		return FONTRD_BAD_RANGE;
	if (out_len < sizeof(struct ttf_outline) + FONTOUT_HEADER + 8)
		return FONTRD_NO_ROOM;
	/* The working outline: 8-byte aligned at the end of the output area. */
	uptr work_at = ((uptr)out + out_len - sizeof(struct ttf_outline)) & ~(uptr)7;
	struct ttf_outline *work = (struct ttf_outline *)work_at;

	if (!ttf_open(&f, in, in_len))
		return FONTRD_BAD_FONT;
	if (fontout_write(&f, first, count, work, out, work_at - (uptr)out) < 0)
		return FONTRD_NO_ROOM;
	return FONTRD_OK;
}
