#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-29
# Authors: kwan, oda, sokpheng001
#
# Host tests for DEFLATE and zlib decompression (lib/inflate.c, tests/inflate_test.c),
# with the sanitizers when the host compiler has them. Reference streams come from the
# host's Python zlib: every level, the fixed-code, Huffman-only and run-length
# strategies, raw and wrapped.

set -eu

HOSTCC=${HOSTCC:-cc}
PYTHON=${PYTHON:-python3}
OUT=build/host
mkdir -p "$OUT"

$PYTHON - "$OUT/inflate_cases.bin" <<'PY'
import os, random, struct, sys, zlib

rnd = random.Random(1951)
text = open("CHANGELOG.md", "rb").read()
data = [b"", b"a", b"Hello from Wyrm OS!\n", text[:5000], text[:60000],
        bytes(rnd.randrange(256) for _ in range(40000)), b"\0" * 70000,
        b"ab" * 30000, bytes(rnd.choice(b"wyrm ") for _ in range(50000))]
out = bytearray()
for d in data:
    for level in (0, 1, 6, 9):
        for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FIXED, zlib.Z_HUFFMAN_ONLY, zlib.Z_RLE):
            for wbits, kind in ((-15, 0), (15, 1)):
                c = zlib.compressobj(level, zlib.DEFLATED, wbits, 9, strategy)
                z = c.compress(d) + c.flush()
                out += struct.pack("<III", kind, len(z), len(d)) + z + d
open(sys.argv[1], "wb").write(out)
PY

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

# shellcheck disable=SC2086 # SAN holds several words on purpose
$HOSTCC -std=c17 -O2 -g -Wall -Wextra -Werror $SAN -Iinclude tests/inflate_test.c lib/inflate.c \
    -o "$OUT/inflate_test"
"$OUT/inflate_test" "$OUT/inflate_cases.bin"
