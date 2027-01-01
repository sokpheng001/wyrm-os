#!/bin/sh
# Project: Wyrm OS
# Date: 2027-01-01
# Authors: kwan, oda, sokpheng001
#
# Builds lib/sha512.c for the host (with the address and undefined behaviour sanitizers
# where the compiler has them) and runs tests/sha512_test.c: known answers, then
# SHA-512, SHA-384, HMAC and HKDF outputs for 401 message lengths compared byte for byte
# with Python's hashlib and hmac, independent implementations (HKDF built on hmac as
# RFC 5869 2.2 and 2.3 describe).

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
    tests/sha512_test.c lib/sha512.c lib/string.c -o "$OUT/sha512_test"

"$OUT/sha512_test"

"$OUT/sha512_test" gen > "$OUT/sha512_test.out"
$PYTHON - "$OUT/sha512_test.out" <<'PY'
import hashlib, hmac, sys

def hkdf(h, salt, ikm, info, length):
    if not salt:
        salt = bytes(h().digest_size)
    prk = hmac.new(salt, ikm, h).digest()
    out, t, i = b"", b"", 1
    while len(out) < length:
        t = hmac.new(prk, t + info + bytes([i]), h).digest()
        out += t
        i += 1
    return out[:length]

want = []
for n in range(401):
    m = bytes((i * 7 + n) % 256 for i in range(n))
    k = bytes((i * 3 + 1) % 256 for i in range(n % 200))
    want.append("sha512 %d %s" % (n, hashlib.sha512(m).hexdigest()))
    want.append("sha384 %d %s" % (n, hashlib.sha384(m).hexdigest()))
    want.append("hmac512 %d %s" % (n, hmac.new(k, m, hashlib.sha512).hexdigest()))
    want.append("hmac384 %d %s" % (n, hmac.new(k, m, hashlib.sha384).hexdigest()))
    want.append("hkdf384 %d %s" % (n, hkdf(hashlib.sha384, k, m, m[:n % 50], n % 200).hex()))
    want.append("hkdf512 %d %s" % (n, hkdf(hashlib.sha512, k, m, m[:n % 50], n % 200).hex()))
got = open(sys.argv[1]).read().split("\n")[:-1]
bad = [w.split()[:2] for w, g in zip(want, got) if w != g]
if bad or len(got) != len(want):
    print("sha512_test: %d of %d outputs differ from hashlib, first: %s"
          % (len(bad) + abs(len(got) - len(want)), len(want), bad[:1]))
    sys.exit(1)
print("sha512_test: %d outputs match hashlib and hmac" % len(want))
PY
