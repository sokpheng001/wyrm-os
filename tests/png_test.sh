#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-29
# Authors: kwan, oda, sokpheng001
#
# Host tests for PNG decoding (lib/png.c, tests/png_test.c), with the sanitizers when
# the host compiler has them. The files are written here by a small PNG encoder in
# Python (zlib, every filter type, chunks split and reordered), with the pixels they
# must decode to, and broken ones with the result they must give.

set -eu

HOSTCC=${HOSTCC:-cc}
PYTHON=${PYTHON:-python3}
OUT=build/host
mkdir -p "$OUT"

$PYTHON - "$OUT/png_cases.bin" <<'PY'
import random, struct, sys, zlib

rnd = random.Random(2026)
OK, BAD, UNSUPPORTED, TOO_BIG = 0, -1, -2, -3
BG = 0x203040


def chunk(t, d, crc=None):
    c = zlib.crc32(t + d) if crc is None else crc
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", c)


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def filtered(rows, ch, filters):
    out, prev = bytearray(), bytes(len(rows[0]))
    for y, row in enumerate(rows):
        f = filters[y % len(filters)]
        out.append(f)
        for i, v in enumerate(row):
            a = row[i - ch] if i >= ch else 0
            b = prev[i]
            c = prev[i - ch] if i >= ch else 0
            pred = [0, a, b, (a + b) // 2, paeth(a, b, c)][f]
            out.append((v - pred) & 255)
        prev = row
    return bytes(out)


def image(w, h, ch, kind):
    rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            if kind == "noise":
                px = [rnd.randrange(256) for _ in range(ch)]
            else:  # a smooth gradient, as photos have
                px = [(x * 7 + y) & 255, (y * 5) & 255, (x + y * 3) & 255, (x * 11 + y) & 255][:ch]
            row += bytes(px)
        rows.append(bytes(row))
    return rows


def expect(rows, w, ch):
    out = []
    for row in rows:
        for x in range(w):
            p = row[x * ch:x * ch + ch]
            if ch == 3:
                out.append(p[0] << 16 | p[1] << 8 | p[2])
            else:
                a, v = p[3], 0
                for k in range(3):
                    back = BG >> (16 - 8 * k) & 255
                    v |= ((p[k] * a + back * (255 - a) + 127) // 255) << (16 - 8 * k)
                out.append(v)
    return out


def png(w, h, ch, data, depth=8, interlace=0, pieces=1, extra=b"", before=b""):
    ct = 2 if ch == 3 else 6
    hdr = chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ct, 0, 0, interlace))
    z = zlib.compress(data, 9)
    step = max(1, len(z) // pieces + 1)
    idats = b"".join(chunk(b"IDAT", z[i:i + step]) for i in range(0, len(z), step))
    return b"\x89PNG\r\n\x1a\n" + hdr + before + idats + extra + chunk(b"IEND", b"")


cases = []
for w, h, ch, kind, filters, pieces in [(1, 1, 3, "grad", [0], 1), (17, 9, 3, "grad", [0, 1, 2, 3, 4], 1),
                                        (33, 21, 4, "grad", [4, 3, 2, 1, 0], 3),
                                        (64, 48, 3, "noise", [1, 4], 7), (40, 30, 4, "noise", [3], 2),
                                        (300, 4, 3, "grad", [2, 4, 1, 3], 50)]:
    rows = image(w, h, ch, kind)
    f = png(w, h, ch, filtered(rows, ch, filters), pieces=pieces,
            before=chunk(b"tEXt", b"Comment\0Wyrm OS test"))
    cases.append((OK, w, h, f, expect(rows, w, ch)))

rows = image(8, 8, 3, "grad")
data = filtered(rows, 3, [0])
good = png(8, 8, 3, data)
cases.append((BAD, 8, 8, b"\x89PNG\r\n\x1a\x0b" + good[8:], None))          # signature
bad_crc = bytearray(good); bad_crc[33 + 10] ^= 1                              # an IDAT byte
cases.append((BAD, 8, 8, bytes(bad_crc), None))
cases.append((BAD, 8, 8, good[:-12], None))                                    # no IEND
cases.append((BAD, 8, 8, good[:8] + chunk(b"tEXt", b"a\0b") + good[8:], None)) # IHDR not first
cases.append((BAD, 8, 8, png(8, 8, 3, data, before=chunk(b"ZZZZ", b"x")), None))  # unknown critical
cases.append((OK, 8, 8, png(8, 8, 3, data, before=chunk(b"zzzz", b"x")), expect(rows, 8, 3)))
split = png(8, 8, 3, data, pieces=2)
i = split.index(b"IDAT", split.index(b"IDAT") + 4) - 4                         # between the IDATs
cases.append((BAD, 8, 8, split[:i] + chunk(b"tEXt", b"a\0b") + split[i:], None))
cases.append((BAD, 8, 8, png(8, 8, 3, data[:-1]), None))                        # one byte short
cases.append((BAD, 8, 8, png(8, 8, 3, data + b"\0"), None))                     # one byte too many
cases.append((BAD, 8, 8, png(8, 8, 3, bytes([5]) + data[1:]), None))            # filter type 5
cases.append((UNSUPPORTED, 8, 8, png(8, 8, 3, data, interlace=1), None))
cases.append((UNSUPPORTED, 8, 8, png(8, 8, 3, data, depth=16), None))
cases.append((BAD, 0, 8, png(0, 8, 3, b"\0" * 8), None))
cases.append((TOO_BIG, 9000, 1, png(9000, 1, 3, b"\0" * 27001), None))
cases.append((BAD, 8, 8, good.replace(b"IEND\xaeB`\x82", b"IEND\xaeB`\x83"), None))  # IEND's CRC
cases.append((BAD, 8, 8, good[:-12] + chunk(b"IEND", b"x"), None))                     # IEND not empty
noidat = good[:33] + chunk(b"IEND", b"")
cases.append((BAD, 8, 8, noidat, None))

out = bytearray()
for result, w, h, f, px in cases:
    out += struct.pack("<iIII", result, w, h, len(f)) + f
    if result == OK:
        out += struct.pack("<%dI" % (w * h), *px)
open(sys.argv[1], "wb").write(out)
PY

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

# shellcheck disable=SC2086 # SAN holds several words on purpose
$HOSTCC -std=c17 -O2 -g -Wall -Wextra -Werror $SAN -Iinclude tests/png_test.c lib/png.c \
    lib/inflate.c -o "$OUT/png_test"
"$OUT/png_test" "$OUT/png_cases.bin"
