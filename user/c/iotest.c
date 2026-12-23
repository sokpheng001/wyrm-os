/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * IOTEST.BIN: checks a program's input and output areas (SYS_AREA), run by the user-mode
 * self-test with no permissions at all. Argument 0: copies the input into the output,
 * each byte XOR 0xa5, and exits with the input's length. 1: writes into its input, which
 * must kill it. 2: writes 0x42 at the start of its output, then just past the output's
 * last page, which must kill it (the 0x42 still goes back). 3: started without areas,
 * exits with 100 plus 1 if both are empty.
 */

#include "wyrm.h"

#define IOTEST_PAGE 4096ul

long main(long arg)
{
	wyrm_word in_len, out_len;
	const unsigned char *in = wyrm_area(SYS_AREA_INPUT, &in_len);
	unsigned char *out = wyrm_area(SYS_AREA_OUTPUT, &out_len);

	switch (arg) {
	case 0:
		for (wyrm_word i = 0; i < in_len && i < out_len; i++)
			out[i] = in[i] ^ 0xa5;
		return (long)in_len;
	case 1:
		*(volatile unsigned char *)in = 0;
		return 1; /* not reached: the write is refused */
	case 2:
		out[0] = 0x42;
		*(volatile unsigned char *)(out + (out_len + IOTEST_PAGE - 1) / IOTEST_PAGE *
						      IOTEST_PAGE) = 0;
		return 2;
	case 3:
		return 100 + (!in && !in_len && !out && !out_len);
	default:
		return -1;
	}
}
