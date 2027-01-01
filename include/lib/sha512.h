/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * SHA-512 and SHA-384 (FIPS 180-4), HMAC with them (RFC 2104, FIPS 198-1) and HKDF
 * (RFC 5869) (lib/sha512.c): the hashes and key derivation docs/SECURITY.md allows, for
 * TLS 1.3 (RFC 8446 7.1 derives every traffic key with HKDF) and anything else that must
 * turn a shared secret into keys.
 */

#ifndef WYRM_LIB_SHA512_H
#define WYRM_LIB_SHA512_H

#include "types.h"

#ifndef __ASSEMBLY__

#define SHA512_BYTES	   64
#define SHA384_BYTES	   48
#define SHA512_BLOCK_BYTES 128

/* A running hash: the eight state words, the bytes hashed so far, and the block being
 * filled. out_len is 64 (SHA-512) or 48 (SHA-384). */
struct sha512_ctx {
	u64 h[8];
	u64 count;
	u8 block[SHA512_BLOCK_BYTES];
	u32 out_len;
};

void sha512_init(struct sha512_ctx *c);
void sha384_init(struct sha512_ctx *c);
void sha512_update(struct sha512_ctx *c, const void *data, usize len);
/* Write the digest (c->out_len bytes) and wipe the state. */
void sha512_final(struct sha512_ctx *c, u8 *out);

/* One-call forms. */
void sha512(u8 out[SHA512_BYTES], const void *data, usize len);
void sha384(u8 out[SHA384_BYTES], const void *data, usize len);

/* HMAC with SHA-512 or SHA-384 (hash_len 64 or 48): out gets hash_len bytes. Keys longer
 * than a block are hashed first (RFC 2104 2). */
struct hmac_ctx {
	struct sha512_ctx inner, outer;
};

void hmac_init(struct hmac_ctx *c, u32 hash_len, const void *key, usize key_len);
void hmac_update(struct hmac_ctx *c, const void *data, usize len);
void hmac_final(struct hmac_ctx *c, u8 *out);
void hmac(u32 hash_len, const void *key, usize key_len, const void *data, usize len, u8 *out);

/* HKDF (RFC 5869) with SHA-512 or SHA-384: extract a pseudorandom key prk (hash_len
 * bytes) from salt and input keying material ikm (an empty salt means hash_len zero
 * bytes), then expand prk with info into out_len bytes, at most 255 * hash_len. */
void hkdf_extract(u32 hash_len, const void *salt, usize salt_len, const void *ikm, usize ikm_len,
		  u8 *prk);
/* False (out untouched) if out_len is over 255 * hash_len. */
bool hkdf_expand(u32 hash_len, const u8 *prk, const void *info, usize info_len, u8 *out,
		 usize out_len);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_SHA512_H */
