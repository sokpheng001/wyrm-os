/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * DEFLATE decompression (lib/inflate.c), from RFC 1951 ("DEFLATE Compressed Data Format
 * Specification version 1.3"), and the zlib wrapper around it from RFC 1950 ("ZLIB
 * Compressed Data Format Specification version 3.3"), as PNG images use it. The input
 * comes from files anyone may have made, so every length, code and distance is checked:
 * a bad stream is refused, never read or written past its buffers. No memory is
 * allocated: the tables live on the caller's stack (about 2 KiB).
 */

#ifndef WYRM_LIB_INFLATE_H
#define WYRM_LIB_INFLATE_H

#include "types.h"

#ifndef __ASSEMBLY__

/* Results: 0, or one of these (negative). */
#define INFLATE_OK	 0
#define INFLATE_SHORT	 (-1) /* the input ended inside the stream */
#define INFLATE_FULL	 (-2) /* the output does not fit out_cap bytes */
#define INFLATE_BAD	 (-3) /* not a valid stream (block type, code, length, distance) */
#define INFLATE_BAD_WRAP (-4) /* zlib: bad header, a preset dictionary, or bad checksum */

/*
 * Decompress the raw DEFLATE stream in in (in_len bytes) into out (out_cap bytes): the
 * blocks up to and including the one marked last. *out_len is the bytes written and
 * *in_used the whole bytes of input the stream took (either may be NULL).
 */
int inflate_raw(const u8 *in, usize in_len, u8 *out, usize out_cap, usize *out_len, usize *in_used);

/*
 * The same for a zlib stream (RFC 1950): a two-byte header (method 8, a window of at
 * most 32 KiB, no preset dictionary, the check bits right), the DEFLATE stream, then
 * the Adler-32 of the output, which must match. Bytes after it are allowed (in_used
 * says where it ended).
 */
int inflate_zlib(const u8 *in, usize in_len, u8 *out, usize out_cap, usize *out_len,
		 usize *in_used);

/* Adler-32 (RFC 1950, section 8.2) of len bytes, continuing from sum (1 to start). */
u32 inflate_adler32(u32 sum, const u8 *p, usize len);

#endif /* __ASSEMBLY__ */

#endif /* WYRM_LIB_INFLATE_H */
