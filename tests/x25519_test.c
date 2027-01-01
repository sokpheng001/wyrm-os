/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for lib/x25519.c. Without arguments: RFC 7748's known answers (the two
 * scalar multiplications of 5.2, the ladder iterated 1 and 1000 times, and the key
 * exchange of 6.1, both sides reaching the same secret), small-order points refused, a
 * point's top bit ignored, a u-coordinate at or above p read modulo p, and the field's
 * encoding reducing every value to below p (values from p to 2^256, and negative limbs,
 * which no random input reaches). With "gen":
 * prints 300 scalar multiplications of chosen inputs, which tests/x25519_test.sh
 * compares with an independent implementation in Python written from RFC 7748's
 * pseudo-code with Python's own big integers.
 */

/* The source itself, so the field encoding (static) can be checked directly. */
#include "../lib/x25519.c"

int puts(const char *s);
int printf(const char *fmt, ...);

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		failures++;
	}
}

static void from_hex(u8 *out, const char *hex)
{
	for (int i = 0; i < 32; i++) {
		u32 v = 0;

		for (int k = 0; k < 2; k++) {
			char ch = hex[2 * i + k];

			v = v * 16 + (u32)(ch <= '9' ? ch - '0' : ch - 'a' + 10);
		}
		out[i] = (u8)v;
	}
}

static bool equal_hex(const u8 *got, const char *hex)
{
	u8 want[32];

	from_hex(want, hex);
	for (int i = 0; i < 32; i++)
		if (got[i] != want[i])
			return false;
	return true;
}

static bool same(const u8 *a, const u8 *b)
{
	for (int i = 0; i < 32; i++)
		if (a[i] != b[i])
			return false;
	return true;
}

static void test_known_answers(void)
{
	u8 k[32], u[32], out[32];

	from_hex(k, "a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4");
	from_hex(u, "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c");
	check(
	    x25519(out, k, u) &&
		equal_hex(out, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"),
	    "RFC 7748 5.2 first vector");
	from_hex(k, "4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d");
	from_hex(u, "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493");
	check(
	    x25519(out, k, u) &&
		equal_hex(out, "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"),
	    "RFC 7748 5.2 second vector (u's top bit set)");

	/* Iterated: k = u = 9, then k, u = X25519(k, u), k. */
	u8 next[32];

	for (int i = 0; i < 32; i++)
		k[i] = u[i] = i == 0 ? 9 : 0;
	for (int n = 1; n <= 1000; n++) {
		(void)x25519(next, k, u);
		for (int i = 0; i < 32; i++) {
			u[i] = k[i];
			k[i] = next[i];
		}
		if (n == 1)
			check(
			    equal_hex(
				k,
				"422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079"),
			    "RFC 7748 5.2 iterated once");
	}
	check(equal_hex(k, "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51"),
	      "RFC 7748 5.2 iterated 1000 times");

	/* 6.1: Alice and Bob. */
	u8 a[32], b[32], pa[32], pb[32], sa[32], sb[32];

	from_hex(a, "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
	from_hex(b, "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
	x25519_public(pa, a);
	x25519_public(pb, b);
	check(equal_hex(pa, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a") &&
		  equal_hex(pb, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"),
	      "RFC 7748 6.1 public keys");
	check(x25519(sa, a, pb) && x25519(sb, b, pa) && same(sa, sb) &&
		  equal_hex(sa, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"),
	      "RFC 7748 6.1 shared secret");

	/* Small-order points give all zeros, which must be refused: 0, 1, and a point of
	 * order 8. */
	from_hex(u, "0000000000000000000000000000000000000000000000000000000000000000");
	bool zero = !x25519(out, a, u);

	from_hex(u, "0100000000000000000000000000000000000000000000000000000000000000");
	zero = zero && !x25519(out, a, u);
	from_hex(u, "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800");
	zero = zero && !x25519(out, a, u);
	check(zero, "small-order points refused");

	/* The top bit of u is ignored; u = p + 9 reads as 9. */
	u8 nine[32] = {9}, u_top[32] = {9}, p9[32];

	u_top[31] = 0x80;
	from_hex(p9, "f6ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f");
	(void)x25519(sa, a, nine);
	check(x25519(sb, a, u_top) && same(sa, sb), "the point's top bit ignored");
	check(x25519(sb, a, p9) && same(sa, sb), "u = p + 9 read as 9");
}

/* fe_to_bytes of the 16-bit limbs given must give the little-endian hex. */
static bool encodes(const s64 limbs[16], const char *hex)
{
	fe a;
	u8 out[32];

	for (int i = 0; i < 16; i++)
		a[i] = limbs[i];
	fe_to_bytes(out, a);
	return equal_hex(out, hex);
}

static void test_encoding(void)
{
	s64 v[16];

	/* p = 2^255 - 19 and p + 1. */
	for (int i = 0; i < 16; i++)
		v[i] = i == 15 ? 0x7fff : 0xffff;
	v[0] = 0xffed;
	check(encodes(v, "0000000000000000000000000000000000000000000000000000000000000000"),
	      "p encodes as 0");
	v[0] = 0xffee;
	check(encodes(v, "0100000000000000000000000000000000000000000000000000000000000000"),
	      "p + 1 encodes as 1");
	/* 2^255 - 1 = p + 18, and 2^256 - 1 = 2p + 37. */
	v[0] = 0xffff;
	check(encodes(v, "1200000000000000000000000000000000000000000000000000000000000000"),
	      "2^255 - 1 encodes as 18");
	v[15] = 0xffff;
	check(encodes(v, "2500000000000000000000000000000000000000000000000000000000000000"),
	      "2^256 - 1 encodes as 37");
	/* -1 (a negative limb) is p - 1. */
	for (int i = 0; i < 16; i++)
		v[i] = 0;
	v[0] = -1;
	check(encodes(v, "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"),
	      "-1 encodes as p - 1");
}

static void gen(void)
{
	u8 k[32], u[32], out[32];

	for (int n = 0; n < 300; n++) {
		for (int i = 0; i < 32; i++) {
			k[i] = (u8)(n * 31 + i * 17 + 3);
			/* Every so often u near 0 or near p, otherwise mixed bytes. */
			u[i] = n % 7 == 0   ? (u8)(i == 0 ? n : 0)
			       : n % 7 == 1 ? (u8)(i == 31  ? 0x7f
						   : i == 0 ? 0xed - n % 30
							    : 0xff)
					    : (u8)(n * 13 + i * 29 + 7);
		}
		(void)x25519(out, k, u);
		printf("%d ", n);
		for (int i = 0; i < 32; i++)
			printf("%02x", out[i]);
		printf("\n");
	}
}

int main(int argc, char **argv)
{
	if (argc > 1 && argv[1][0] == 'g') {
		gen();
		return 0;
	}
	test_known_answers();
	test_encoding();
	if (failures) {
		printf("x25519_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("x25519_test: known answers passed");
	return 0;
}
