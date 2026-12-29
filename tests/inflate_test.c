/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for DEFLATE and zlib decompression (lib/inflate.c): the reference streams
 * from tests/inflate_test.sh decompress exactly, an output one byte short and every
 * input cut short are refused, hand-made bad streams are refused for the right reason,
 * and random damage never makes it read or write outside its buffers (the sanitizers
 * watch). Run by tests/inflate_test.sh: inflate_test CASES.
 */

#include "lib/inflate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("inflate_test: %s\n", what);
		failures++;
	}
}

static u32 get32(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

static int run(u32 kind, const u8 *in, usize in_len, u8 *out, usize cap, usize *got, usize *used)
{
	return kind ? inflate_zlib(in, in_len, out, cap, got, used)
		    : inflate_raw(in, in_len, out, cap, got, used);
}

/* Each reference stream: exact, one byte short of room, cut short. */
static void test_cases(const char *path)
{
	FILE *f = fopen(path, "rb");
	static u8 file[16 << 20];
	usize size = f ? fread(file, 1, sizeof(file), f) : 0;
	u32 cases = 0;

	if (f)
		fclose(f);
	check(size > 0 && size < sizeof(file), "cases: cannot read the file");
	for (usize at = 0; at + 12 <= size; cases++) {
		u32 kind = get32(file + at), zl = get32(file + at + 4), dl = get32(file + at + 8);
		const u8 *z = file + at + 12, *d = z + zl;
		u8 *out = malloc(dl + 1);
		usize got = 99, used = 99;

		at += 12 + (usize)zl + dl;
		/* Exactly, with a byte after the stream that must not count as used. */
		u8 *zz = malloc(zl + 1);

		memcpy(zz, z, zl);
		zz[zl] = 0xa5;
		int r = run(kind, zz, zl + 1, out, dl + 1, &got, &used);

		check(r == INFLATE_OK && got == dl && used == zl && memcmp(out, d, dl) == 0,
		      "cases: a reference stream not decompressed exactly");
		if (dl)
			check(run(kind, z, zl, out, dl - 1, &got, NULL) == INFLATE_FULL &&
				  got <= dl - 1,
			      "cases: an output too small not refused");
		/* Cut short anywhere (about 40 places): never taken as a whole stream. */
		for (usize cut = 0; cut < zl; cut += zl / 40 + 1) {
			r = run(kind, z, cut, out, dl + 1, &got, NULL);
			check(r != INFLATE_OK, "cases: a stream cut short taken");
		}
		/* The last byte missing: a zlib stream loses its checksum. */
		if (kind && zl)
			check(run(kind, z, zl - 1, out, dl + 1, &got, NULL) == INFLATE_SHORT,
			      "cases: a zlib stream without its whole checksum taken");
		free(out);
		free(zz);
	}
	check(cases == 9 * 4 * 4 * 2, "cases: not every case read");
}

/* Bits for hand-made streams, the first lowest; Huffman codes go most significant bit
 * first (RFC 1951, 3.1.1). */
static u8 sb[64];
static u32 sbits;

static void put(u32 v, u32 n)
{
	for (u32 i = 0; i < n; i++, sbits++)
		if (v >> i & 1)
			sb[sbits / 8] |= (u8)(1u << (sbits % 8));
}

static void put_code(u32 code, u32 n)
{
	while (n--)
		put(code >> n & 1, 1);
}

static void start(void)
{
	memset(sb, 0, sizeof(sb));
	sbits = 0;
}

/* A fixed-code literal (RFC 1951, 3.2.6): 0..143 are 8 bits from 0x30. */
static void lit(u8 c)
{
	put_code(0x30u + c, 8);
}

static int raw(u8 *out, usize cap, usize *got)
{
	return inflate_raw(sb, (sbits + 7) / 8, out, cap, got, NULL);
}

static void test_hand_made(void)
{
	u8 out[64];
	usize got;

	/* A fixed block: "wy", then length 3 back 2 ("wyw"), the end (code 0, 7 bits). */
	start();
	put(1, 1);
	put(1, 2);
	lit('w');
	lit('y');
	put_code(1, 7); /* length symbol 257: 3 */
	put_code(1, 5); /* distance symbol 1: 2 */
	put_code(0, 7);
	check(raw(out, sizeof(out), &got) == INFLATE_OK && got == 5 && memcmp(out, "wywyw", 5) == 0,
	      "hand: a fixed block with an overlapping copy");

	/* The same copy 3 back with only 2 bytes out: before the start. */
	start();
	put(1, 1);
	put(1, 2);
	lit('w');
	lit('y');
	put_code(1, 7);
	put_code(2, 5); /* distance symbol 2: 3 */
	put_code(0, 7);
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: a distance before the start");

	/* Distance symbols 30 and 31, length symbols 286 and 287: never valid. */
	start();
	put(1, 1);
	put(1, 2);
	lit('w');
	put_code(1, 7);
	put_code(30, 5);
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: distance symbol 30");
	start();
	put(1, 1);
	put(1, 2);
	put_code(0xc6, 8); /* 280 + 6 = 286 */
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: length symbol 286");

	/* Block type 3. */
	start();
	put(1, 1);
	put(3, 2);
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: block type 3");

	/* A stored block: LEN 3 and its complement, "abc"; then one with a wrong NLEN. */
	start();
	put(1, 1);
	put(0, 2);
	sbits = 8;
	put(3, 16);
	put(0xfffc, 16);
	put('a', 8);
	put('b', 8);
	put('c', 8);
	check(raw(out, sizeof(out), &got) == INFLATE_OK && got == 3 && memcmp(out, "abc", 3) == 0,
	      "hand: a stored block");
	sb[3] ^= 1;
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: a stored block's NLEN wrong");

	/* A dynamic block: HLIT 287 (> 286) is refused; so is a repeat (16) first. */
	start();
	put(1, 1);
	put(2, 2);
	put(30, 5);
	put(0, 5);
	put(0, 4);
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: HLIT 287");
	start();
	put(1, 1);
	put(2, 2);
	put(0, 5);
	put(0, 5);
	put(0, 4); /* four code length lengths: 16, 17, 18, 0 */
	put(1, 3);
	put(0, 3);
	put(0, 3);
	put(1, 3); /* 16 and 0 have one-bit codes: 0 is "0", 16 is "1" */
	put_code(1, 1);
	put(0, 2);
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: a repeat with nothing before");
	/* Over-subscribed code length code: three one-bit codes. */
	start();
	put(1, 1);
	put(2, 2);
	put(0, 5);
	put(0, 5);
	put(0, 4);
	put(1, 3);
	put(1, 3);
	put(0, 3);
	put(1, 3);
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: an over-subscribed code");

	/* Repeats (18: 11 to 138 zeros) past the 316 lengths asked for (HLIT 286, HDIST
	 * 30), three times 138: refused before they could run past the lengths' table. */
	start();
	put(1, 1);
	put(2, 2);
	put(29, 5);
	put(29, 5);
	put(0, 4); /* 16, 17, 18, 0: 0 is "0", 18 is "1" */
	put(0, 3);
	put(0, 3);
	put(1, 3);
	put(1, 3);
	for (int k = 0; k < 3; k++) {
		put_code(1, 1);
		put(127, 7);
	}
	check(raw(out, sizeof(out), &got) == INFLATE_BAD, "hand: repeats past the lengths");

	/* Nothing at all, and NULL buffers. */
	check(inflate_raw(NULL, 0, out, sizeof(out), &got, NULL) == INFLATE_SHORT,
	      "hand: no input");
	check(inflate_zlib(sb, 1, out, sizeof(out), &got, NULL) == INFLATE_SHORT,
	      "hand: a zlib header cut short");
}

static void test_zlib_header(void)
{
	/* "a" compressed by zlib at level 6: 78 9c 4b 04 00 00 62 00 62. */
	static const u8 good[] = {0x78, 0x9c, 0x4b, 0x04, 0x00, 0x00, 0x62, 0x00, 0x62};
	u8 in[sizeof(good)], out[8];
	usize got;

	check(inflate_zlib(good, sizeof(good), out, sizeof(out), &got, NULL) == INFLATE_OK &&
		  got == 1 && out[0] == 'a',
	      "zlib: a small stream");
	memcpy(in, good, sizeof(in));
	in[0] = 0x79; /* method 9 */
	check(inflate_zlib(in, sizeof(in), out, sizeof(out), &got, NULL) == INFLATE_BAD_WRAP,
	      "zlib: method 9 taken");
	in[0] = 0x88; /* a 64 KiB window */
	in[1] = (u8)(31 - (0x88 * 256) % 31);
	check(inflate_zlib(in, sizeof(in), out, sizeof(out), &got, NULL) == INFLATE_BAD_WRAP,
	      "zlib: a window too big taken");
	memcpy(in, good, sizeof(in));
	in[1] ^= 1;
	check(inflate_zlib(in, sizeof(in), out, sizeof(out), &got, NULL) == INFLATE_BAD_WRAP,
	      "zlib: wrong check bits taken");
	in[1] = 0xbb; /* FDICT set, check bits right: 0x78bb % 31 == 0 */
	check((0x78 * 256 + 0xbb) % 31 == 0 &&
		  inflate_zlib(in, sizeof(in), out, sizeof(out), &got, NULL) == INFLATE_BAD_WRAP,
	      "zlib: a preset dictionary taken");
	memcpy(in, good, sizeof(in));
	in[8] ^= 1;
	check(inflate_zlib(in, sizeof(in), out, sizeof(out), &got, NULL) == INFLATE_BAD_WRAP,
	      "zlib: a wrong checksum taken");
	check(inflate_adler32(1, (const u8 *)"Wikipedia", 9) == 0x11e60398u &&
		  inflate_adler32(1, NULL, 0) == 1,
	      "zlib: Adler-32 wrong");
}

/* Random damage to real streams: any result, but never outside the buffers. */
static void test_fuzz(void)
{
	static const char *const texts[] = {"Hello from Wyrm OS! Hello from Wyrm OS! Hello!",
					    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab"};
	/* The texts compressed by zlib (levels 9 and 1), made once with Python's zlib. */
	static const u8 z0[] = {0x78, 0xda, 0xf3, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0x48, 0x2b, 0xca,
				0xcf, 0x55, 0x08, 0xaf, 0x2c, 0xca, 0x55, 0xf0, 0x0f, 0x56, 0x54,
				0xf0, 0xc0, 0x25, 0xa6, 0x08, 0x00, 0x70, 0xf5, 0x0f, 0x4a};
	static const u8 z1[] = {0x78, 0x01, 0x4b, 0x4c, 0x24, 0x05, 0x24,
				0x01, 0x00, 0xab, 0xa7, 0x11, 0xd1};
	const u8 *zs[2] = {z0, z1};
	const usize zn[2] = {sizeof(z0), sizeof(z1)};
	u8 in[64], out[96];
	usize got;
	u32 seed = 2026, taken = 0;

	for (int k = 0; k < 2; k++)
		check(inflate_zlib(zs[k], zn[k], out, sizeof(out), &got, NULL) == INFLATE_OK &&
			  got == strlen(texts[k]) && memcmp(out, texts[k], got) == 0,
		      "fuzz: a seed stream not decompressed");
	for (u32 round = 0; round < 200000; round++) {
		int k = round & 1;

		memcpy(in, zs[k], zn[k]);
		for (u32 flips = 1 + (round >> 1) % 3; flips--;) {
			seed = seed * 1103515245u + 12345u;
			in[(seed >> 16) % zn[k]] ^= (u8)(1u << ((seed >> 8) % 8));
		}
		seed = seed * 1103515245u + 12345u;
		usize cap = 1 + (seed >> 16) % sizeof(out);

		if (inflate_raw(in + 2, zn[k] - 2, out, cap, &got, NULL) == INFLATE_OK)
			taken++;
		check(got <= cap, "fuzz: wrote past the output");
		(void)inflate_zlib(in, zn[k], out, cap, &got, NULL);
	}
	printf("inflate_test: %u of 200000 damaged raw streams still decoded\n", taken);
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		puts("usage: inflate_test CASES");
		return 2;
	}
	test_cases(argv[1]);
	test_hand_made();
	test_zlib_header();
	test_fuzz();
	if (failures) {
		printf("inflate_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("inflate_test: all passed");
	return 0;
}
