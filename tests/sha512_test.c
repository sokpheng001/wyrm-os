/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for lib/sha512.c. Without arguments: known answers (FIPS 180-4's "abc" and
 * two-block examples for SHA-512 and SHA-384, RFC 4231's HMAC test cases 1, 2 and 6),
 * the incremental interface fed in every split matching the one-call form, and HKDF's
 * length limit. With "gen": prints SHA-512, SHA-384, HMAC and HKDF outputs for messages
 * of every length from 0 to 400 bytes (and keys across the block size), which
 * tests/sha512_test.sh compares with Python's hashlib and hmac, independent
 * implementations.
 */

#include "lib/sha512.h"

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

static bool hex_equal(const u8 *got, usize n, const char *hex)
{
	for (usize i = 0; i < n; i++) {
		u32 v = 0;

		for (int k = 0; k < 2; k++) {
			char ch = hex[2 * i + k];

			if (ch == '\0')
				return false;
			v = v * 16 + (u32)(ch <= '9' ? ch - '0' : ch - 'a' + 10);
		}
		if (got[i] != v)
			return false;
	}
	return hex[2 * n] == '\0';
}

static usize str_len(const char *s)
{
	usize n = 0;

	while (s[n])
		n++;
	return n;
}

static void test_known_answers(void)
{
	u8 out[64];
	static const char two_block[] = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
					"hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";

	sha512(out, "abc", 3);
	check(hex_equal(out, 64,
			"ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
			"2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"),
	      "SHA-512 abc");
	sha384(out, "abc", 3);
	check(hex_equal(out, 48,
			"cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed"
			"8086072ba1e7cc2358baeca134c825a7"),
	      "SHA-384 abc");
	sha512(out, two_block, str_len(two_block));
	check(hex_equal(out, 64,
			"8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
			"501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909"),
	      "SHA-512 two blocks");
	sha384(out, two_block, str_len(two_block));
	check(hex_equal(out, 48,
			"09330c33f71147e83d192fc782cd1b4753111b173b3b05d22fa08086e3b0f712"
			"fcc7c71a557e2db966c3e9fa91746039"),
	      "SHA-384 two blocks");

	/* RFC 4231 test case 1: a 20-byte key of 0x0b, "Hi There". */
	u8 key[131];

	for (u32 i = 0; i < 20; i++)
		key[i] = 0x0b;
	hmac(64, key, 20, "Hi There", 8, out);
	check(hex_equal(out, 64,
			"87aa7cdea5ef619d4ff0b4241a1d6cb02379f4e2ce4ec2787ad0b30545e17cde"
			"daa833b7d6b8a702038b274eaea3f4e4be9d914eeb61f1702e696c203a126854"),
	      "HMAC-SHA-512 RFC 4231 case 1");
	hmac(48, key, 20, "Hi There", 8, out);
	check(hex_equal(out, 48,
			"afd03944d84895626b0825f4ab46907f15f9dadbe4101ec682aa034c7cebc59c"
			"faea9ea9076ede7f4af152e8b2fa9cb6"),
	      "HMAC-SHA-384 RFC 4231 case 1");
	/* Case 2: key "Jefe". */
	hmac(64, "Jefe", 4, "what do ya want for nothing?", 28, out);
	check(hex_equal(out, 64,
			"164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea250554"
			"9758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737"),
	      "HMAC-SHA-512 RFC 4231 case 2");
	/* Case 6: a 131-byte key (longer than a block, hashed first). */
	for (u32 i = 0; i < 131; i++)
		key[i] = 0xaa;
	static const char big[] = "Test Using Larger Than Block-Size Key - Hash Key First";

	hmac(64, key, 131, big, str_len(big), out);
	check(hex_equal(out, 64,
			"80b24263c7c1a3ebb71493c1dd7be8b49b46d1f41b4aeec1121b013783f8f352"
			"6b56d037e05f2598bd0fd2215d6a1e5295e64f73f63f0aec8b915a985d786598"),
	      "HMAC-SHA-512 RFC 4231 case 6");
}

static void test_incremental(void)
{
	u8 msg[300], whole[64], part[64];

	for (u32 i = 0; i < sizeof(msg); i++)
		msg[i] = (u8)(i * 13 + 1);
	sha512(whole, msg, sizeof(msg));
	bool same = true;

	for (u32 split = 0; split <= sizeof(msg); split++) {
		struct sha512_ctx c;

		sha512_init(&c);
		sha512_update(&c, msg, split);
		sha512_update(&c, msg + split, sizeof(msg) - split);
		sha512_final(&c, part);
		for (u32 i = 0; i < 64; i++)
			same = same && part[i] == whole[i];
	}
	check(same, "SHA-512 fed in two pieces at every split");

	u8 prk[64], okm[64 * 255 + 1];

	hkdf_extract(64, "", 0, msg, 22, prk);
	check(hkdf_expand(64, prk, "", 0, okm, 64 * 255) &&
		  !hkdf_expand(64, prk, "", 0, okm, 64 * 255 + 1) &&
		  !hkdf_expand(48, prk, "", 0, okm, 48 * 255 + 1),
	      "HKDF output limited to 255 blocks");
}

static void print_hex(const char *what, usize n, const u8 *out, usize len)
{
	printf("%s %u ", what, (unsigned)n);
	for (usize i = 0; i < len; i++)
		printf("%02x", out[i]);
	printf("\n");
}

static void gen(void)
{
	static u8 m[400], key[200];
	u8 out[64], prk[64], okm[200];

	for (usize n = 0; n <= 400; n++) {
		for (usize i = 0; i < n; i++)
			m[i] = (u8)((i * 7 + n) % 256);
		sha512(out, m, n);
		print_hex("sha512", n, out, 64);
		sha384(out, m, n);
		print_hex("sha384", n, out, 48);
		usize kl = n % 200; /* keys from empty to past the 128-byte block */

		for (usize i = 0; i < kl; i++)
			key[i] = (u8)(i * 3 + 1);
		hmac(64, key, kl, m, n, out);
		print_hex("hmac512", n, out, 64);
		hmac(48, key, kl, m, n, out);
		print_hex("hmac384", n, out, 48);
		/* HKDF: salt the key, ikm the message, info its first n % 50 bytes, n % 200
		 * bytes out. */
		hkdf_extract(48, key, kl, m, n, prk);
		hkdf_expand(48, prk, m, n % 50, okm, n % 200);
		print_hex("hkdf384", n, okm, n % 200);
		hkdf_extract(64, key, kl, m, n, prk);
		hkdf_expand(64, prk, m, n % 50, okm, n % 200);
		print_hex("hkdf512", n, okm, n % 200);
	}
}

int main(int argc, char **argv)
{
	if (argc > 1 && argv[1][0] == 'g') {
		gen();
		return 0;
	}
	test_known_answers();
	test_incremental();
	if (failures) {
		printf("sha512_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("sha512_test: known answers passed");
	return 0;
}
