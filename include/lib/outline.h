/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Filled outlines, anti-aliased (lib/outline.c): a glyph outline in Wyrm OS's form
 * (include/lib/ttf.h: contours of on-curve points and quadratic control points, font
 * units, y up) drawn into a coverage map, one byte per pixel from 0 (empty) to 255
 * (covered), with the exact share of each pixel the shape covers. Integer arithmetic
 * only, so the kernel can use it.
 */

#ifndef WYRM_LIB_OUTLINE_H
#define WYRM_LIB_OUTLINE_H

#include "lib/ttf.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define OUTLINE_SUB	   256	     /* positions in 1/256 of a pixel */
#define OUTLINE_MAX_SIZE   512	     /* largest pixels per em */
#define OUTLINE_MAX_SPLIT  32	     /* line pieces per curve, at most */
#define OUTLINE_MAX_ORIGIN (1 << 28) /* origin within +-2^28 / 256 pixels */

/*
 * Fill o into alpha (w x h bytes, row by row), drawn at size pixels per em of a font
 * with units_per_em, its origin (the baseline at the glyph's x 0) at ox, oy in 1/256
 * pixel (OUTLINE_SUB) from the map's top left. acc is working space of (w + 2) x h
 * signed words. The origin lies within +-OUTLINE_MAX_ORIGIN. Parts outside the map are cut off;
 * overlapping contours count once. Returns false (alpha untouched) for a size
 * outside 1..OUTLINE_MAX_SIZE, units per em outside 16..16384, an empty map, or an outline not in
 * our form.
 */
bool outline_fill(const struct ttf_outline *o, u32 units_per_em, u32 size, s32 ox, s32 oy,
		  u8 *alpha, s32 *acc, u32 w, u32 h);

#endif

#endif
