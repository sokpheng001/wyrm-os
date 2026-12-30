/*
 * Project: Wyrm OS
 * Date: 2026-12-30
 * Authors: kwan, oda, sokpheng001
 *
 * Photos from the disk (kernel/photoload.c): a PNG file is decoded and scaled to the
 * screen by the photo reader program (PNGRD.BIN, user/c/pngrd.c), which holds no
 * permissions; the kernel keeps only pixels whose answer passes its check
 * (include/lib/photo.h).
 */

#ifndef WYRM_PHOTOLOAD_H
#define WYRM_PHOTOLOAD_H

#include "fs/fat32.h"
#include "lib/photo.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define PHOTOLOAD_READER    "PNGRD.BIN"
#define PHOTOLOAD_NO_FILE   (-1) /* missing, a directory, empty, or over USER_IN_MAX */
#define PHOTOLOAD_NO_MEMORY (-2)
#define PHOTOLOAD_NO_READER (-3) /* the reader program could not be started */
#define PHOTOLOAD_REFUSED   (-4) /* the reader ended with an error or was killed */
#define PHOTOLOAD_BAD	    (-5) /* the reader's answer failed the check */
#define PHOTOLOAD_TOO_BIG   (-6) /* the picture needs more room than a program may have */

/*
 * Read the PNG file name on fs with the reader, scaled to cover w x h pixels with bg
 * behind transparent ones, into *pixels (w * h of them, 0x00RRGGBB, kmalloc'd: the
 * caller frees them). Returns 0, or a PHOTOLOAD_ error; *reader_exit is the reader's
 * last exit code (PHOTORD_*, or USER_EXIT_KILLED) when it ran.
 */
int photoload_read(struct fat32 *fs, const char *name, u32 w, u32 h, u32 bg, u32 **pixels,
		   int *reader_exit);

#endif

#endif
