/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Fonts from the disk (kernel/fontload.c): a TrueType or OpenType file is read by the
 * font reader program (FONTRD.BIN, user/c/fontrd.c), which holds no permissions, and
 * the kernel keeps only an answer that passes its check (include/lib/fontout.h).
 */

#ifndef WYRM_FONTLOAD_H
#define WYRM_FONTLOAD_H

#include "fs/fat32.h"
#include "lib/fontout.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define FONTLOAD_READER	   "FONTRD.BIN"
#define FONTLOAD_ANSWER	   (256u << 10) /* room for the answer: 256 KB */
#define FONTLOAD_NO_FILE   (-1)		/* missing, a directory, empty, or over USER_IN_MAX */
#define FONTLOAD_NO_MEMORY (-2)
#define FONTLOAD_NO_READER (-3) /* the reader program could not be started */
#define FONTLOAD_REFUSED   (-4) /* the reader ended with an error or was killed */
#define FONTLOAD_BAD	   (-5) /* the reader's answer failed the check */

/* A checked answer: count characters from first, bytes long, kept by the kernel. */
struct fontload {
	u8 *answer;
	struct fontout_header h;
	u32 first, count;
	int reader_exit; /* the reader's exit code (FONTRD_*, or USER_EXIT_KILLED) */
};

/*
 * Read count characters from first of the font file name on fs with the reader and
 * check its answer into *f (free it with fontload_free). Returns 0, or a FONTLOAD_
 * error (*f then holds nothing to free, but reader_exit is set when the reader ran).
 */
int fontload_read(struct fat32 *fs, const char *name, u32 first, u32 count, struct fontload *f);

/* Character code's outline from a checked answer into *o, its FONTOUT_ status into
 * *status; false if code is not in the answer. */
bool fontload_glyph(const struct fontload *f, u32 code, struct ttf_outline *o, u8 *status);

void fontload_free(struct fontload *f);

#endif

#endif
