/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * X25519 Diffie-Hellman (RFC 7748) (lib/x25519.c): the classical half of the hybrid key
 * exchange docs/SECURITY.md asks for, next to ML-KEM, so a connection's secret holds as
 * long as either does. Constant time: no branch or memory index depends on a secret.
 */

#ifndef WYRM_LIB_X25519_H
#define WYRM_LIB_X25519_H

#include "types.h"

#ifndef __ASSEMBLY__

#define X25519_BYTES 32

/*
 * out = scalar * point: the scalar is clamped (RFC 7748 5) and the point's top bit
 * ignored. False if the result is all zeros (the point had small order), which a key
 * exchange must refuse (RFC 7748 6.1); out is still written.
 */
bool x25519(u8 out[X25519_BYTES], const u8 scalar[X25519_BYTES], const u8 point[X25519_BYTES]);

/* The public key for a secret scalar: scalar * 9 (the base point). */
void x25519_public(u8 out[X25519_BYTES], const u8 scalar[X25519_BYTES]);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_X25519_H */
