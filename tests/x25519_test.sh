#!/bin/sh
# Project: Wyrm OS
# Date: 2027-01-01
# Authors: kwan, oda, sokpheng001
#
# Builds lib/x25519.c (included by the test, to reach its field encoding) for the host (with the address and undefined behaviour sanitizers
# where the compiler has them) and runs tests/x25519_test.c: RFC 7748's known answers,
# then 300 scalar multiplications compared with a separate implementation in Python
# (below, from RFC 7748 section 5's pseudo-code with Python's big integers).

set -eu

HOSTCC=${HOSTCC:-cc}
PYTHON=${PYTHON:-python3}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

$HOSTCC -std=c17 -O1 -g -Wall -Wextra -Werror -ffreestanding -fno-builtin $SAN -Iinclude \
    tests/x25519_test.c -o "$OUT/x25519_test"

"$OUT/x25519_test"

"$OUT/x25519_test" gen > "$OUT/x25519_test.out"
$PYTHON - "$OUT/x25519_test.out" <<'PY'
import sys

P = 2**255 - 19

def x25519(k, u):
    k = bytearray(k)
    k[0] &= 248
    k[31] &= 127
    k[31] |= 64
    k = int.from_bytes(k, "little")
    u = int.from_bytes(u, "little") & ((1 << 255) - 1)
    x1, x2, z2, x3, z3, swap = u % P, 1, 0, u % P, 1, 0
    for t in range(254, -1, -1):
        kt = (k >> t) & 1
        swap ^= kt
        if swap:
            x2, x3, z2, z3 = x3, x2, z3, z2
        swap = kt
        a, b = (x2 + z2) % P, (x2 - z2) % P
        aa, bb = a * a % P, b * b % P
        e = (aa - bb) % P
        c, d = (x3 + z3) % P, (x3 - z3) % P
        da, cb = d * a % P, c * b % P
        x3 = (da + cb) ** 2 % P
        z3 = x1 * (da - cb) ** 2 % P
        x2 = aa * bb % P
        z2 = e * (aa + 121665 * e) % P
    if swap:
        x2, z2 = x3, z3
    return (x2 * pow(z2, P - 2, P) % P).to_bytes(32, "little")

want = []
for n in range(300):
    k = bytes((n * 31 + i * 17 + 3) % 256 for i in range(32))
    if n % 7 == 0:
        u = bytes([n % 256] + [0] * 31)
    elif n % 7 == 1:
        u = bytes([(0xED - n % 30) % 256] + [0xFF] * 30 + [0x7F])
    else:
        u = bytes((n * 13 + i * 29 + 7) % 256 for i in range(32))
    want.append("%d %s" % (n, x25519(k, u).hex()))
got = open(sys.argv[1]).read().split("\n")[:-1]
bad = [w.split()[0] for w, g in zip(want, got) if w != g]
if bad or len(got) != len(want):
    print("x25519_test: %d of %d results differ from the Python reference, first: %s"
          % (len(bad) + abs(len(got) - len(want)), len(want), bad[:1]))
    sys.exit(1)
print("x25519_test: %d results match the Python reference" % len(want))
PY
