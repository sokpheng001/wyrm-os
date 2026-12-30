/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * DEFLATE and zlib decompression (include/lib/inflate.h). Section numbers refer to RFC
 * 1951 unless said otherwise. Huffman codes are decoded bit by bit with the canonical
 * code's counts per length (section 3.2.2 defines the codes from their lengths alone):
 * small tables and no allocation, fast enough for wallpapers decoded once.
 */

#include "lib/inflate.h"

#define MAX_BITS     15u  /* longest code (3.2.2) */
#define LITLEN_CODES 288u /* literal/length alphabet, 286 and 287 never used (3.2.5) */
#define DIST_CODES   32u  /* distance alphabet, 30 and 31 never used */
#define CLEN_CODES   19u  /* code length alphabet (3.2.7) */
#define END_OF_BLOCK 256u
#define LEN_FIRST    257u /* first length symbol */
#define LEN_SYMBOLS  29u  /* 257..285 */
#define DIST_SYMBOLS 30u
#define BLOCK_STORED 0u
#define BLOCK_FIXED  1u
#define BLOCK_DYN    2u

/* Lengths 3..258 and distances 1..32768: base and extra bits per symbol (3.2.5). */
static const u16 len_base[LEN_SYMBOLS] = {3,  4,  5,  6,   7,	8,   9,	  10,  11, 13,
					  15, 17, 19, 23,  27,	31,  35,  43,  51, 59,
					  67, 83, 99, 115, 131, 163, 195, 227, 258};
static const u8 len_extra[LEN_SYMBOLS] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
					  2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const u16 dist_base[DIST_SYMBOLS] = {
    1,	 2,   3,   4,	5,   7,	   9,	 13,   17,   25,   33,	 49,   65,    97,    129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const u8 dist_extra[DIST_SYMBOLS] = {0, 0, 0, 0, 1, 1, 2, 2,  3,	 3,  4,	 4,  5,	 5,  6,
					    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
/* The order the code length code's lengths come in (3.2.7). */
static const u8 clen_order[CLEN_CODES] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
					  11, 4,  12, 3, 13, 2, 14, 1, 15};

struct bits {
	const u8 *in;
	usize len, pos; /* bytes, and the next byte to load */
	u32 buf, have;	/* bits loaded, least significant first (3.1.1) */
	bool short_;	/* ran past the end */
};

/* The next n (0..16) bits, the first one lowest; 0 once the input has ended. */
static u32 take(struct bits *b, u32 n)
{
	while (b->have < n) {
		if (b->pos >= b->len) {
			b->short_ = true;
			return 0;
		}
		b->buf |= (u32)b->in[b->pos++] << b->have;
		b->have += 8;
	}
	u32 v = b->buf & ((1u << n) - 1u);

	b->buf >>= n;
	b->have -= n;
	return v;
}

/* A canonical Huffman code (struct inflate_huff): how many codes of each length, and
 * the symbols in code order (by length, then by symbol). */
_Static_assert(INFLATE_MAX_BITS == MAX_BITS, "code lengths");
_Static_assert(INFLATE_SYMBOLS == LITLEN_CODES, "literal/length alphabet");
_Static_assert(INFLATE_LENGTHS == LITLEN_CODES + DIST_CODES, "both alphabets");

/*
 * Build h from the code lengths of n symbols (0: not used). False if the lengths ask
 * for more codes than there are (over-subscribed). An incomplete code is taken (RFC
 * 1951 allows one distance code of one bit); decoding a code it lacks fails.
 */
static bool build(struct inflate_huff *h, const u8 *lengths, u32 n)
{
	u16 next[MAX_BITS + 1];
	s32 left = 1;

	for (u32 l = 0; l <= MAX_BITS; l++)
		h->count[l] = 0;
	for (u32 s = 0; s < n; s++)
		h->count[lengths[s]]++;
	for (u32 l = 1; l <= MAX_BITS; l++) {
		left = left * 2 - h->count[l];
		if (left < 0)
			return false;
	}
	next[1] = 0;
	for (u32 l = 1; l < MAX_BITS; l++)
		next[l + 1] = (u16)(next[l] + h->count[l]);
	for (u32 s = 0; s < n; s++)
		if (lengths[s])
			h->symbol[next[lengths[s]]++] = (u16)s;
	return true;
}

/* The next symbol in code h, or -1 (no such code, or the input ended). */
static int decode(struct bits *b, const struct inflate_huff *h)
{
	u32 code = 0, first = 0, index = 0;

	for (u32 l = 1; l <= MAX_BITS; l++) {
		code |= take(b, 1);
		if (b->short_)
			return -1;
		u32 count = h->count[l];

		if (code - first < count)
			return h->symbol[index + (code - first)];
		index += count;
		first = (first + count) << 1;
		code <<= 1;
	}
	return -1;
}

struct out {
	u8 *p;
	usize cap, len;
};

/* A stored block (3.2.4): to the byte boundary, LEN and its complement, LEN bytes. */
static int stored(struct bits *b, struct out *o)
{
	b->buf = 0; /* the rest of the current byte */
	b->have = 0;
	if (b->len - b->pos < 4)
		return INFLATE_SHORT;
	u32 len = (u32)b->in[b->pos] | (u32)b->in[b->pos + 1] << 8;
	u32 nlen = (u32)b->in[b->pos + 2] | (u32)b->in[b->pos + 3] << 8;

	b->pos += 4;
	if ((len ^ 0xffffu) != nlen)
		return INFLATE_BAD;
	if (b->len - b->pos < len)
		return INFLATE_SHORT;
	if (o->cap - o->len < len)
		return INFLATE_FULL;
	for (u32 i = 0; i < len; i++)
		o->p[o->len++] = b->in[b->pos++];
	return INFLATE_OK;
}

/* The symbols of a Huffman block, up to its end (3.2.5). */
static int codes(struct bits *b, struct out *o, const struct inflate_huff *lit,
		 const struct inflate_huff *dist)
{
	for (;;) {
		int s = decode(b, lit);

		if (s < 0)
			return b->short_ ? INFLATE_SHORT : INFLATE_BAD;
		if (s < (int)END_OF_BLOCK) {
			if (o->len == o->cap)
				return INFLATE_FULL;
			o->p[o->len++] = (u8)s;
			continue;
		}
		if (s == (int)END_OF_BLOCK)
			return INFLATE_OK;
		u32 ls = (u32)s - LEN_FIRST;

		if (ls >= LEN_SYMBOLS)
			return INFLATE_BAD;
		u32 len = len_base[ls] + take(b, len_extra[ls]);
		int d = decode(b, dist);

		if (d < 0 || b->short_)
			return b->short_ ? INFLATE_SHORT : INFLATE_BAD;
		if ((u32)d >= DIST_SYMBOLS)
			return INFLATE_BAD;
		u32 back = dist_base[d] + take(b, dist_extra[d]);

		if (b->short_)
			return INFLATE_SHORT;
		if (back > o->len)
			return INFLATE_BAD; /* before the start of the output */
		if (o->cap - o->len < len)
			return INFLATE_FULL;
		/* Byte by byte: the copy may overlap what it writes (3.2.3). */
		for (u32 i = 0; i < len; i++, o->len++)
			o->p[o->len] = o->p[o->len - back];
	}
}

/* The fixed codes (3.2.6). */
static void fixed(struct inflate_huff *lit, struct inflate_huff *dist, u8 *l)
{
	u32 s = 0;

	for (; s < 144; s++)
		l[s] = 8;
	for (; s < 256; s++)
		l[s] = 9;
	for (; s < 280; s++)
		l[s] = 7;
	for (; s < LITLEN_CODES; s++)
		l[s] = 8;
	(void)build(lit, l, LITLEN_CODES);
	for (s = 0; s < DIST_CODES; s++)
		l[s] = 5;
	(void)build(dist, l, DIST_CODES);
}

/* The code lengths of a dynamic block's two codes (3.2.7), then the codes. */
static int dynamic(struct bits *b, struct inflate_work *w)
{
	u8 *l = w->lengths;
	struct inflate_huff *lit = &w->lit, *dist = &w->dist, *clen = &w->clen;
	u32 nlit = take(b, 5) + 257, ndist = take(b, 5) + 1, nclen = take(b, 4) + 4;

	if (b->short_)
		return INFLATE_SHORT;
	if (nlit > 286 || ndist > DIST_SYMBOLS)
		return INFLATE_BAD;
	for (u32 i = 0; i < CLEN_CODES; i++)
		l[clen_order[i]] = i < nclen ? (u8)take(b, 3) : 0;
	if (b->short_)
		return INFLATE_SHORT;
	if (!build(clen, l, CLEN_CODES))
		return INFLATE_BAD;
	for (u32 i = 0; i < nlit + ndist;) {
		int s = decode(b, clen);
		u32 rep, v = 0;

		if (s < 0)
			return b->short_ ? INFLATE_SHORT : INFLATE_BAD;
		if (s < 16) {
			l[i++] = (u8)s;
			continue;
		}
		if (s == 16) {
			if (i == 0)
				return INFLATE_BAD; /* no length to repeat */
			v = l[i - 1];
			rep = 3 + take(b, 2);
		} else if (s == 17) {
			rep = 3 + take(b, 3);
		} else {
			rep = 11 + take(b, 7);
		}
		if (b->short_)
			return INFLATE_SHORT;
		if (i + rep > nlit + ndist)
			return INFLATE_BAD; /* repeats past the lengths given */
		while (rep--)
			l[i++] = (u8)v;
	}
	/* The end of the block must have a code, and both codes must be possible. */
	if (l[END_OF_BLOCK] == 0 || !build(lit, l, nlit) || !build(dist, l + nlit, ndist))
		return INFLATE_BAD;
	return INFLATE_OK;
}

int inflate_raw_work(struct inflate_work *w, const u8 *in, usize in_len, u8 *out, usize out_cap,
		     usize *out_len, usize *in_used)
{
	struct bits b = {in, in ? in_len : 0, 0, 0, 0, false};
	struct out o = {out, out ? out_cap : 0, 0};
	u32 last = 0;
	int r = INFLATE_OK;

	while (!last && r == INFLATE_OK) {
		last = take(&b, 1);
		u32 type = take(&b, 2);

		if (b.short_)
			r = INFLATE_SHORT;
		else if (type == BLOCK_STORED)
			r = stored(&b, &o);
		else if (type == BLOCK_FIXED) {
			fixed(&w->lit, &w->dist, w->lengths);
			r = codes(&b, &o, &w->lit, &w->dist);
		} else if (type == BLOCK_DYN) {
			r = dynamic(&b, w);
			if (r == INFLATE_OK)
				r = codes(&b, &o, &w->lit, &w->dist);
		} else {
			r = INFLATE_BAD; /* type 3 is reserved */
		}
	}
	if (out_len)
		*out_len = o.len;
	if (in_used)
		*in_used = b.pos - b.have / 8; /* whole bytes not yet used go back */
	return r;
}

int inflate_raw(const u8 *in, usize in_len, u8 *out, usize out_cap, usize *out_len, usize *in_used)
{
	struct inflate_work w;

	return inflate_raw_work(&w, in, in_len, out, out_cap, out_len, in_used);
}

u32 inflate_adler32(u32 sum, const u8 *p, usize len)
{
	u32 a = sum & 0xffffu, c = sum >> 16;

	while (len) {
		/* 5552 bytes keep the sums below 2^32 before reducing (RFC 1950, 9). */
		usize n = len < 5552 ? len : 5552;

		len -= n;
		while (n--) {
			a += *p++;
			c += a;
		}
		a %= 65521u;
		c %= 65521u;
	}
	return c << 16 | a;
}

#define ZLIB_METHOD_DEFLATE 8u
#define ZLIB_WINDOW_MAX	    7u /* CINFO: a 32 KiB window */
#define ZLIB_FDICT	    0x20u

int inflate_zlib_work(struct inflate_work *w, const u8 *in, usize in_len, u8 *out, usize out_cap,
		      usize *out_len, usize *in_used)
{
	usize got = 0, used = 0;

	if (out_len)
		*out_len = 0;
	if (in_used)
		*in_used = 0;
	if (!in || in_len < 2)
		return INFLATE_SHORT;
	u32 cmf = in[0], flg = in[1];

	/* RFC 1950, 2.2: the method, the window, the check bits, no preset dictionary. */
	if ((cmf & 0x0fu) != ZLIB_METHOD_DEFLATE || (cmf >> 4) > ZLIB_WINDOW_MAX ||
	    (cmf * 256u + flg) % 31u != 0 || (flg & ZLIB_FDICT))
		return INFLATE_BAD_WRAP;
	int r = inflate_raw_work(w, in + 2, in_len - 2, out, out_cap, &got, &used);

	if (out_len)
		*out_len = got;
	if (r != INFLATE_OK)
		return r;
	used += 2;
	if (in_len - used < 4)
		return INFLATE_SHORT;
	u32 want = (u32)in[used] << 24 | (u32)in[used + 1] << 16 | (u32)in[used + 2] << 8 |
		   (u32)in[used + 3];

	if (inflate_adler32(1, out, got) != want)
		return INFLATE_BAD_WRAP;
	if (in_used)
		*in_used = used + 4;
	return INFLATE_OK;
}

int inflate_zlib(const u8 *in, usize in_len, u8 *out, usize out_cap, usize *out_len, usize *in_used)
{
	struct inflate_work w;

	return inflate_zlib_work(&w, in, in_len, out, out_cap, out_len, in_used);
}
