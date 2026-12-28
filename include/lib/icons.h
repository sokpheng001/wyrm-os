/*
 * Project: Wyrm OS
 * Date: 2026-12-28
 * Authors: kwan, oda, sokpheng001
 *
 * The Wyrm OS icons (lib/icons.c), our own set (docs/DESIGN.md): a rounded square with a
 * soft colour fade from top to bottom, a light top edge, and one simple white symbol.
 * Drawn at any size with integers only, the edges smoothed (each pixel is sampled 4 x 4
 * times), so the dock can show them at every size it offers.
 */

#ifndef WYRM_LIB_ICONS_H
#define WYRM_LIB_ICONS_H

#include "lib/gfx.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define ICON_FILES    0u /* a folder */
#define ICON_TERMINAL 1u /* a prompt */
#define ICON_TEXT     2u /* lines of text (the text editor) */
#define ICON_NOTES    3u /* a pencil */
#define ICON_ASK      4u /* a sparkle (ask the AI) */
#define ICON_SETTINGS 5u /* a gear */
#define ICON_COUNT    6u

/* Each side of an icon, in pixels. */
#define ICON_SIZE_MIN 16u
#define ICON_SIZE_MAX 256u

/*
 * Draw icon which, size x size pixels, with its top-left at x, y of s (only inside clip and
 * the surface; parts beyond them are left out). Outside its rounded corners the picture
 * under it shows, blended at the edges. False, drawing nothing, for an unknown icon or a
 * size outside ICON_SIZE_MIN..ICON_SIZE_MAX.
 */
bool icon_draw(struct gfx_surface *s, struct gfx_rect clip, s32 x, s32 y, u32 size, u32 which);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_ICONS_H */
