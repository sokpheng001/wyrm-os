/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * SHA-512 and SHA-384 from FIPS 180-4 (sections 4.1.3, 4.2.3, 5.1.2, 5.3.4, 5.3.5 and
 * 6.4), HMAC from RFC 2104, and HKDF from RFC 5869. Only additions, rotations and logic
 * on 64-bit words: constant time for a given length. Every buffer that held key
 * material is wiped before returning.
 */

#include "lib/sha512.h"
#include "lib/string.h"

/* The first 64 bits of the fractional parts of the cube roots of the first 80 primes
 * (FIPS 180-4 4.2.3). */
static const u64 K[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
};

/* Initial hash values (FIPS 180-4 5.3.5 for SHA-512, 5.3.4 for SHA-384). */
static const u64 H512[8] = {0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull,
			    0xa54ff53a5f1d36f1ull, 0x510e527fade682d1ull, 0x9b05688c2b3e6c1full,
			    0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull};
static const u64 H384[8] = {0xcbbb9d5dc1059ed8ull, 0x629a292a367cd507ull, 0x9159015a3070dd17ull,
			    0x152fecd8f70e5939ull, 0x67332667ffc00b31ull, 0x8eb44a8768581511ull,
			    0xdb0c2e0d64f98fa7ull, 0x47b5481dbefa4fa4ull};

/* Overwrite n bytes so the compiler cannot drop it as a dead store. */
static void wipe(void *p, usize n)
{
	volatile u8 *b = p;

	while (n--)
		*b++ = 0;
}

static u64 ror(u64 x, u32 n)
{
	return x >> n | x << (64u - n);
}

static u64 load64(const u8 *p)
{
	u64 v = 0;

	for (u32 i = 0; i < 8; i++)
		v = v << 8 | p[i];
	return v;
}

static void store64(u8 *p, u64 v)
{
	for (u32 i = 0; i < 8; i++)
		p[i] = (u8)(v >> (56u - 8u * i));
}

/* Hash one 128-byte block into h (FIPS 180-4 6.4.2). */
static void compress(u64 h[8], const u8 *block)
{
	u64 w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];

	for (u32 t = 0; t < 16; t++)
		w[t] = load64(block + 8 * t);
	for (u32 t = 16; t < 80; t++) {
		u64 s0 = ror(w[t - 15], 1) ^ ror(w[t - 15], 8) ^ (w[t - 15] >> 7);
		u64 s1 = ror(w[t - 2], 19) ^ ror(w[t - 2], 61) ^ (w[t - 2] >> 6);

		w[t] = w[t - 16] + s0 + w[t - 7] + s1;
	}
	for (u32 t = 0; t < 80; t++) {
		u64 t1 =
		    k + (ror(e, 14) ^ ror(e, 18) ^ ror(e, 41)) + ((e & f) ^ (~e & g)) + K[t] + w[t];
		u64 t2 = (ror(a, 28) ^ ror(a, 34) ^ ror(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));

		k = g;
		g = f;
		f = e;
		e = d + t1;
		d = c;
		c = b;
		b = a;
		a = t1 + t2;
	}
	h[0] += a;
	h[1] += b;
	h[2] += c;
	h[3] += d;
	h[4] += e;
	h[5] += f;
	h[6] += g;
	h[7] += k;
	wipe(w, sizeof(w));
}

static void start(struct sha512_ctx *c, const u64 iv[8], u32 out_len)
{
	memcpy(c->h, iv, sizeof(c->h));
	c->count = 0;
	c->out_len = out_len;
}

void sha512_init(struct sha512_ctx *c)
{
	start(c, H512, SHA512_BYTES);
}

void sha384_init(struct sha512_ctx *c)
{
	start(c, H384, SHA384_BYTES);
}

void sha512_update(struct sha512_ctx *c, const void *data, usize len)
{
	const u8 *p = data;
	u32 used = (u32)(c->count % SHA512_BLOCK_BYTES);

	c->count += len;
	while (len) {
		u32 n = SHA512_BLOCK_BYTES - used;

		if (n > len)
			n = (u32)len;
		memcpy(c->block + used, p, n);
		used += n;
		p += n;
		len -= n;
		if (used == SHA512_BLOCK_BYTES) {
			compress(c->h, c->block);
			used = 0;
		}
	}
}

void sha512_final(struct sha512_ctx *c, u8 *out)
{
	u32 used = (u32)(c->count % SHA512_BLOCK_BYTES);
	u64 bits = c->count << 3; /* messages under 2^61 bytes: the high 64 length bits are 0 */

	/* FIPS 180-4 5.1.2: a one bit, zeros, then the 128-bit length. */
	c->block[used++] = 0x80;
	if (used > SHA512_BLOCK_BYTES - 16) {
		memset(c->block + used, 0, SHA512_BLOCK_BYTES - used);
		compress(c->h, c->block);
		used = 0;
	}
	memset(c->block + used, 0, SHA512_BLOCK_BYTES - 8 - used);
	store64(c->block + SHA512_BLOCK_BYTES - 8, bits);
	compress(c->h, c->block);
	for (u32 i = 0; i < c->out_len / 8; i++)
		store64(out + 8 * i, c->h[i]);
	wipe(c, sizeof(*c));
}

void sha512(u8 out[SHA512_BYTES], const void *data, usize len)
{
	struct sha512_ctx c;

	sha512_init(&c);
	sha512_update(&c, data, len);
	sha512_final(&c, out);
}

void sha384(u8 out[SHA384_BYTES], const void *data, usize len)
{
	struct sha512_ctx c;

	sha384_init(&c);
	sha512_update(&c, data, len);
	sha512_final(&c, out);
}

static void hash_init(struct sha512_ctx *c, u32 hash_len)
{
	if (hash_len == SHA384_BYTES)
		sha384_init(c);
	else
		sha512_init(c);
}

void hmac_init(struct hmac_ctx *c, u32 hash_len, const void *key, usize key_len)
{
	u8 k[SHA512_BLOCK_BYTES] = {0}, pad[SHA512_BLOCK_BYTES];

	if (key_len > SHA512_BLOCK_BYTES) {
		struct sha512_ctx h;

		hash_init(&h, hash_len);
		sha512_update(&h, key, key_len);
		sha512_final(&h, k);
	} else if (key_len) {
		memcpy(k, key, key_len);
	}
	hash_init(&c->inner, hash_len);
	hash_init(&c->outer, hash_len);
	for (u32 i = 0; i < SHA512_BLOCK_BYTES; i++)
		pad[i] = k[i] ^ 0x36u;
	sha512_update(&c->inner, pad, sizeof(pad));
	for (u32 i = 0; i < SHA512_BLOCK_BYTES; i++)
		pad[i] = k[i] ^ 0x5cu;
	sha512_update(&c->outer, pad, sizeof(pad));
	wipe(k, sizeof(k));
	wipe(pad, sizeof(pad));
}

void hmac_update(struct hmac_ctx *c, const void *data, usize len)
{
	sha512_update(&c->inner, data, len);
}

void hmac_final(struct hmac_ctx *c, u8 *out)
{
	u8 inner[SHA512_BYTES];
	u32 n = c->inner.out_len;

	sha512_final(&c->inner, inner);
	sha512_update(&c->outer, inner, n);
	sha512_final(&c->outer, out);
	wipe(inner, sizeof(inner));
}

void hmac(u32 hash_len, const void *key, usize key_len, const void *data, usize len, u8 *out)
{
	struct hmac_ctx c;

	hmac_init(&c, hash_len, key, key_len);
	hmac_update(&c, data, len);
	hmac_final(&c, out);
}

void hkdf_extract(u32 hash_len, const void *salt, usize salt_len, const void *ikm, usize ikm_len,
		  u8 *prk)
{
	static const u8 zeros[SHA512_BYTES];

	if (salt_len == 0) {
		salt = zeros;
		salt_len = hash_len; /* RFC 5869 2.2 */
	}
	hmac(hash_len, salt, salt_len, ikm, ikm_len, prk);
}

bool hkdf_expand(u32 hash_len, const u8 *prk, const void *info, usize info_len, u8 *out,
		 usize out_len)
{
	u8 t[SHA512_BYTES];
	usize done = 0;

	if (out_len > 255u * hash_len)
		return false;
	/* RFC 5869 2.3: T(i) = HMAC(PRK, T(i-1) | info | i), T(0) empty. */
	for (u8 i = 1; done < out_len; i++) {
		struct hmac_ctx c;
		usize n = out_len - done < hash_len ? out_len - done : hash_len;

		hmac_init(&c, hash_len, prk, hash_len);
		if (i > 1)
			hmac_update(&c, t, hash_len);
		hmac_update(&c, info, info_len);
		hmac_update(&c, &i, 1);
		hmac_final(&c, t);
		memcpy((u8 *)out + done, t, n);
		done += n;
	}
	wipe(t, sizeof(t));
	return true;
}
