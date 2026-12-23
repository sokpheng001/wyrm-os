/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * The font reader's answer (lib/fontout.c): the outlines of a run of characters, written
 * by the font reader program (user/c/fontrd.c) into its output area and checked by the
 * kernel before anything else uses them, as the program read a file from anywhere and
 * may have been led astray by it. Every value is stored byte by byte, little-endian, so
 * no field needs alignment:
 *
 *   header (20 bytes): magic "WFO1", total bytes (u32), characters (u32), units per em,
 *                      ascent, descent, line gap (u16, s16, s16, s16)
 *   per character:     code (u32), status (u8), 0 (u8), advance (u16), left side
 *                      bearing (s16), contours (u16), points (u16), each contour's last
 *                      point (u16 each), then each point: x, y (s16), on the curve (u8)
 *
 * The outlines are in Wyrm OS's form (include/lib/ttf.h): every contour starts on the
 * curve and no two control points follow each other.
 */

#ifndef WYRM_LIB_FONTOUT_H
#define WYRM_LIB_FONTOUT_H

#include "lib/ttf.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define FONTOUT_MAGIC	   0x314f4657u /* "WFO1" read little-endian */
#define FONTOUT_HEADER	   20u
#define FONTOUT_RECORD	   14u /* a character's fixed part */
#define FONTOUT_POINT	   5u
#define FONTOUT_MAX_CHARS  4096u /* characters in one answer */
#define FONTOUT_OK	   0u	 /* the character's own glyph */
#define FONTOUT_MISSING	   1u	 /* not in the font: its missing-glyph box */
#define FONTOUT_UNREADABLE 2u	 /* a glyph the reader refused: no outline */

/* The font reader program's exit codes (user/c/fontrd.c). */
#define FONTRD_OK	 0
#define FONTRD_NO_AREAS	 1 /* started without an input or an output area */
#define FONTRD_BAD_FONT	 2 /* the file is not a font the reader can read */
#define FONTRD_NO_ROOM	 3 /* the answer does not fit the output area */
#define FONTRD_BAD_RANGE 4 /* no characters, or more than FONTOUT_MAX_CHARS */

struct fontout_header {
	u32 bytes, count;
	u16 units_per_em;
	s16 ascent, descent, line_gap;
};

/*
 * Write the answer for count characters from first (each mapped with ttf_glyph_index,
 * read with ttf_glyph using work) into out, at most cap bytes. Returns the bytes written,
 * or -1 if they do not fit or count is 0 or over FONTOUT_MAX_CHARS.
 */
long fontout_write(const struct ttf_font *f, u32 first, u32 count, struct ttf_outline *work,
		   u8 *out, usize cap);

/*
 * Check an answer of len bytes for count characters from first: the header (magic, its
 * byte count within len, the count, units per em 16..16384), then every character in
 * order with fontout_glyph, ending exactly at the header's byte count. Fills *h; false
 * for anything else. work holds each outline in turn.
 */
bool fontout_check(const u8 *buf, usize len, u32 first, u32 count, struct fontout_header *h,
		   struct ttf_outline *work);

/*
 * Read and check the character record at offset at of a checked header's answer (h):
 * its code must be code, its status known (an unreadable one has no outline), its
 * counts within struct ttf_outline, its contours' last points rising and ending at the
 * last point, every point on or off the curve (nothing else), every contour starting on
 * the curve with no two control points in a row. Fills *o and *status; returns the
 * next record's offset, or 0 if anything is wrong.
 */
usize fontout_glyph(const u8 *buf, const struct fontout_header *h, usize at, u32 code,
		    struct ttf_outline *o, u8 *status);

#endif

#endif
