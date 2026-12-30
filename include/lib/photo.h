/*
 * Project: Wyrm OS
 * Date: 2026-12-30
 * Authors: kwan, oda, sokpheng001
 *
 * Photo wallpapers (lib/photo.c): scaling a decoded picture to cover the screen, and the
 * answer the photo reader program (PNGRD.BIN, user/c/pngrd.c) hands the kernel. The
 * reader holds no permissions; the kernel checks the answer's header before using it,
 * and any pixel values are harmless (they are only colours).
 */

#ifndef WYRM_LIB_PHOTO_H
#define WYRM_LIB_PHOTO_H

#include "types.h"

#ifndef __ASSEMBLY__

#define PHOTO_MAGIC    0x4f485057u  /* "WPHO", little-endian */
#define PHOTO_HEADER   16u	    /* the answer's header bytes, before the pixels */
#define PHOTO_MAX_SIDE 8192u	    /* the screen's sides, at most */
#define PHOTO_WORK_MAX (48ul << 20) /* the reader's work room, at most (bytes) */

/*
 * The reader's argument. 0 asks for the file's size: the answer is a header with the
 * picture's width and height and the work bytes the second run needs. Otherwise the
 * screen's width (bits 0..15) and height (16..31) and the colour behind transparent
 * pixels (32..55): the answer is a header with the screen's sides, then their pixels
 * (0x00RRGGBB), then the reader's own work room (which the kernel ignores).
 */
#define PHOTO_ARG(w, h, bg) ((u64)(w) | (u64)(h) << 16 | (u64)((bg) & 0xffffffu) << 32)

struct photo_header {
	u32 magic;
	u32 width, height;
	u32 work; /* the size answer: work bytes needed; the picture answer: 0 */
};

/* Exit codes of the reader. */
#define PHOTORD_OK	  0
#define PHOTORD_NO_AREAS  1 /* no input or output area */
#define PHOTORD_BAD_ARG	  2
#define PHOTORD_NO_ROOM	  3 /* the output area is smaller than the answer needs */
#define PHOTORD_BAD_PHOTO 4 /* not a PNG file the decoder can read */
#define PHOTORD_TOO_BIG	  5 /* the picture needs more than PHOTO_WORK_MAX */

/*
 * Scale src (sw x sh pixels) to cover dst (dw x dh) and keep the middle: the picture is
 * made just large enough to fill dst on both sides, the same in both directions, and
 * what sticks out on one side is cut off equally at both ends. Each pixel is the
 * bilinear mix of the four source pixels around its centre. Sides are 1 to PHOTO_MAX_SIDE.
 */
void photo_cover(const u32 *src, u32 sw, u32 sh, u32 *dst, u32 dw, u32 dh);

#endif /* __ASSEMBLY__ */

#endif /* WYRM_LIB_PHOTO_H */
