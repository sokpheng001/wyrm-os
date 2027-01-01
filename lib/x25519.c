/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * X25519 from RFC 7748 (sections 4.1, 5 and 6.1): the Montgomery ladder over the field
 * of integers modulo p = 2^255 - 19. A field element is 16 signed 64-bit limbs of 16
 * bits each (value = sum of limb[i] * 2^(16 i)), so every product fits in 64 bits on any
 * compiler without 128-bit integers. Reduction uses 2^256 = 38 (mod p). The ladder swaps
 * with masks, never branches, on the scalar's bits; the inversion's exponent (p - 2) is
 * public.
 */

#include "lib/x25519.h"

typedef s64 fe[16];

#define LIMBS	  16
#define LIMB_BITS 16
#define LIMB_MASK 0xffff
#define A24	  121665 /* (486662 - 2) / 4, RFC 7748 5 */

static void fe_copy(fe o, const fe a)
{
	for (int i = 0; i < LIMBS; i++)
		o[i] = a[i];
}

static void fe_set(fe o, s64 v)
{
	o[0] = v;
	for (int i = 1; i < LIMBS; i++)
		o[i] = 0;
}

/* Move each limb's excess into the next; the top limb's wraps to limb 0 times 38. The
 * shift of a negative limb rounds down (an arithmetic shift, as GCC and Clang do). */
static void fe_carry(fe o)
{
	for (int i = 0; i < LIMBS; i++) {
		s64 c = o[i] >> LIMB_BITS;

		o[i] -= c * (1 << LIMB_BITS);
		if (i < LIMBS - 1)
			o[i + 1] += c;
		else
			o[0] += 38 * c;
	}
}

static void fe_add(fe o, const fe a, const fe b)
{
	for (int i = 0; i < LIMBS; i++)
		o[i] = a[i] + b[i];
}

static void fe_sub(fe o, const fe a, const fe b)
{
	for (int i = 0; i < LIMBS; i++)
		o[i] = a[i] - b[i];
}

static void fe_mul(fe o, const fe a, const fe b)
{
	s64 t[2 * LIMBS - 1] = {0};

	for (int i = 0; i < LIMBS; i++)
		for (int j = 0; j < LIMBS; j++)
			t[i + j] += a[i] * b[j];
	for (int i = 0; i < LIMBS - 1; i++)
		t[i] += 38 * t[i + LIMBS]; /* limb i + 16 is worth 2^256 = 38 times limb i */
	for (int i = 0; i < LIMBS; i++)
		o[i] = t[i];
	fe_carry(o);
	fe_carry(o);
}

static void fe_mul_small(fe o, const fe a, s64 k)
{
	for (int i = 0; i < LIMBS; i++)
		o[i] = a[i] * k;
	fe_carry(o);
	fe_carry(o);
}

/* Swap a and b if bit is 1, without a branch. */
static void fe_cswap(fe a, fe b, s64 bit)
{
	s64 mask = -bit;

	for (int i = 0; i < LIMBS; i++) {
		s64 x = mask & (a[i] ^ b[i]);

		a[i] ^= x;
		b[i] ^= x;
	}
}

/* o = a^(p - 2) = 1 / a (Fermat), p - 2 = 2^255 - 21: every bit set from 254 down but
 * bits 4 and 2. */
static void fe_invert(fe o, const fe a)
{
	fe r;

	fe_copy(r, a);
	for (int bit = 253; bit >= 0; bit--) {
		fe_mul(r, r, r);
		if (bit != 4 && bit != 2)
			fe_mul(r, r, a);
	}
	fe_copy(o, r);
}

static void fe_from_bytes(fe o, const u8 b[32])
{
	for (int i = 0; i < LIMBS; i++)
		o[i] = (s64)b[2 * i] | (s64)b[2 * i + 1] << 8;
	o[LIMBS - 1] &= 0x7fff; /* the top bit is ignored (RFC 7748 5) */
}

/* The unique representative below p, as 32 little-endian bytes. */
static void fe_to_bytes(u8 b[32], const fe a)
{
	fe t;

	fe_copy(t, a);
	fe_carry(t);
	fe_carry(t);
	fe_carry(t); /* every limb now in 0 .. 2^16 - 1 */
	/* Fold bit 255 (2^255 = 19 mod p): the value is then below 2^255 + 19 = p + 38.
	 * Adding 19 reaches bit 255 exactly when it is at least p; then the value less p is
	 * itself plus 19 without bit 255. No branch either way. */
	s64 top = t[LIMBS - 1] >> 15;

	t[LIMBS - 1] &= 0x7fff;
	t[0] += 19 * top;
	for (int i = 0; i < LIMBS - 1; i++) {
		t[i + 1] += t[i] >> LIMB_BITS;
		t[i] &= LIMB_MASK;
	}
	s64 q = t[0] + 19;

	for (int i = 1; i < LIMBS; i++)
		q = (q >> LIMB_BITS) + t[i];
	q >>= 15; /* 1 if t >= p */
	t[0] += 19 * q;
	for (int i = 0; i < LIMBS - 1; i++) {
		t[i + 1] += t[i] >> LIMB_BITS;
		t[i] &= LIMB_MASK;
	}
	t[LIMBS - 1] &= 0x7fff; /* t - p = t + 19 - 2^255 */
	for (int i = 0; i < LIMBS; i++) {
		b[2 * i] = (u8)t[i];
		b[2 * i + 1] = (u8)(t[i] >> 8);
	}
}

bool x25519(u8 out[X25519_BYTES], const u8 scalar[X25519_BYTES], const u8 point[X25519_BYTES])
{
	u8 k[X25519_BYTES];
	fe x1, x2, z2, x3, z3, a, aa, b, bb, e, c, d, da, cb, t;
	s64 swap = 0;

	for (int i = 0; i < X25519_BYTES; i++)
		k[i] = scalar[i];
	k[0] &= 248; /* clamping, RFC 7748 5 */
	k[31] &= 127;
	k[31] |= 64;
	fe_from_bytes(x1, point);
	fe_set(x2, 1);
	fe_set(z2, 0);
	fe_copy(x3, x1);
	fe_set(z3, 1);
	for (int bit = 254; bit >= 0; bit--) {
		s64 kt = (k[bit >> 3] >> (bit & 7)) & 1;

		swap ^= kt;
		fe_cswap(x2, x3, swap);
		fe_cswap(z2, z3, swap);
		swap = kt;
		fe_add(a, x2, z2);
		fe_mul(aa, a, a);
		fe_sub(b, x2, z2);
		fe_mul(bb, b, b);
		fe_sub(e, aa, bb);
		fe_add(c, x3, z3);
		fe_sub(d, x3, z3);
		fe_mul(da, d, a);
		fe_mul(cb, c, b);
		fe_add(t, da, cb);
		fe_mul(x3, t, t);
		fe_sub(t, da, cb);
		fe_mul(t, t, t);
		fe_mul(z3, x1, t);
		fe_mul(x2, aa, bb);
		fe_mul_small(t, e, A24);
		fe_add(t, aa, t);
		fe_mul(z2, e, t);
	}
	fe_cswap(x2, x3, swap);
	fe_cswap(z2, z3, swap);
	fe_invert(z2, z2);
	fe_mul(x2, x2, z2);
	fe_to_bytes(out, x2);

	/* Wipe the secrets; an all-zero result is refused without a branch on its bytes. */
	u8 any = 0;
	volatile u8 *vk = k;

	for (int i = 0; i < X25519_BYTES; i++) {
		vk[i] = 0;
		any |= out[i];
	}
	volatile s64 *v[] = {x2, z2, x3, z3, a, aa, b, bb, e, c, d, da, cb, t};

	for (unsigned n = 0; n < sizeof(v) / sizeof(v[0]); n++)
		for (int i = 0; i < LIMBS; i++)
			v[n][i] = 0;
	return any != 0;
}

void x25519_public(u8 out[X25519_BYTES], const u8 scalar[X25519_BYTES])
{
	static const u8 base[X25519_BYTES] = {9};

	(void)x25519(out, scalar, base);
}
