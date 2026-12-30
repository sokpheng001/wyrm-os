# Project: Wyrm OS
# Date: 2026-12-30
# Authors: kwan, oda, sokpheng001
#
# Writes the test photo put on every board's test disk (PHOTO.PNG): 320x200 pixels, RGBA,
# four flat quarters (red, green, blue, and an orange at half alpha over the reader's
# black), compressed by zlib with every PNG filter type used, so the boot test reads a
# real compressed file through the photo reader. The boot test knows the colours.
# Usage: mkphoto.py OUT.png

import struct
import sys
import zlib

W, H = 320, 200
QUARTERS = [(0xd0, 0x40, 0x40, 255), (0x40, 0xc0, 0x60, 255), (0x30, 0x50, 0xe0, 255),
            (200, 100, 50, 128)]


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


rows = []
for y in range(H):
    row = bytearray()
    for x in range(W):
        row += bytes(QUARTERS[(y >= H // 2) * 2 + (x >= W // 2)])
    rows.append(bytes(row))

raw, prev = bytearray(), bytes(W * 4)
for y, row in enumerate(rows):
    f = y % 5  # None, Sub, Up, Average, Paeth in turn
    raw.append(f)
    for i, v in enumerate(row):
        a = row[i - 4] if i >= 4 else 0
        b = prev[i]
        c = prev[i - 4] if i >= 4 else 0
        raw.append((v - [0, a, b, (a + b) // 2, paeth(a, b, c)][f]) & 255)
    prev = row

png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)) +
       chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))
with open(sys.argv[1], "wb") as out:
    out.write(png)
