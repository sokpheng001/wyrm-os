/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * PNG decoding (lib/png.c), from the W3C "Portable Network Graphics (PNG) Specification
 * (Third Edition)" (section numbers below refer to it), for photo wallpapers. Only what
 * photos use for now: 8-bit truecolour (RGB) and truecolour with alpha (RGBA), not
 * interlaced. A PNG file comes from anyone, so every chunk's length and CRC, the order
 * of the chunks, the image's size and the decompressed data's length are checked; a bad
 * file is refused, never read or written past its buffers. No memory is allocated: the
 * caller gives the room png_info says is needed.
 */

#ifndef WYRM_LIB_PNG_H
#define WYRM_LIB_PNG_H

#include "types.h"

#ifndef __ASSEMBLY__

#define PNG_MAX_SIDE 8192u /* pixels across or down at most */

/* Results: 0, or one of these (negative). */
#define PNG_OK		0
#define PNG_BAD		(-1) /* not a valid PNG file (signature, chunks, CRC, data) */
#define PNG_UNSUPPORTED (-2) /* valid, but not 8-bit RGB or RGBA without interlace */
#define PNG_TOO_BIG	(-3) /* a side past PNG_MAX_SIDE, or the room given too small */

struct png_info {
	u32 width, height;
	u32 channels; /* 3 (RGB) or 4 (RGBA) */
	usize work;   /* bytes of work room png_decode needs */
};

/* Check the file's signature, its header chunk and every chunk's length and CRC, and
 * fill in *info. */
int png_info(const u8 *data, usize len, struct png_info *info);

/*
 * Decode the file into pixels (0x00RRGGBB, row by row, width * height of them, at most
 * max_pixels), using work (work_cap bytes, at least info.work). Pixels with alpha are
 * blended over bg (0x00RRGGBB).
 */
int png_decode(const u8 *data, usize len, u32 bg, u32 *pixels, usize max_pixels, u8 *work,
	       usize work_cap, struct png_info *info);

/* CRC-32 as PNG uses it (Annex D), continuing from crc (0 to start). */
u32 png_crc32(u32 crc, const u8 *p, usize len);

#endif /* __ASSEMBLY__ */

#endif /* WYRM_LIB_PNG_H */
