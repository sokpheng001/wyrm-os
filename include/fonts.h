/*
 * Project: Wyrm OS
 * Date: 2026-12-24
 * Authors: kwan, oda, sokpheng001
 *
 * Fonts the user adds (kernel/fonts.c): each file is read by the font reader program
 * (kernel/fontload.c) and only its checked answer, indexed for drawing, is kept.
 */

#ifndef WYRM_FONTS_H
#define WYRM_FONTS_H

#include "fs/fat32.h"
#include "lib/fonttext.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define FONTS_MAX	4    /* fonts added at once */
#define FONTS_FIRST	0x20 /* the characters kept: printable ASCII */
#define FONTS_COUNT	0x5f
#define FONTS_FULL	(-10)
#define FONTS_ALREADY	(-11)
#define FONTS_NAME_SIZE 13 /* an 8.3 name and its NUL */

/* Add the font file name from fs: 0, FONTS_FULL, FONTS_ALREADY or a FONTLOAD_ error
 * (with *reader_exit set when the reader ran). */
int fonts_add(struct fat32 *fs, const char *name, int *reader_exit);

/* The i-th added font's file name, or NULL past the last. */
const char *fonts_name(u32 i);

/* The name an added font was added under (upper case), or NULL if f is not one. */
const char *fonts_name_of(const struct fonttext_font *f);

/* The added font named name (as added, case ignored), or NULL. */
const struct fonttext_font *fonts_find(const char *name);

/* On the desktop, show a sample of the added font name in a window of its own (closing the
 * sample shown before); returns the pixels inked, or a negative error: -SYS_ENOENT (no
 * such added font), -SYS_ENODEV (no desktop), -SYS_ENOMEM. */
long fonts_show(const char *name);

#endif

#endif
