#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-23
# Authors: kwan, oda, sokpheng001
#
# Builds the TrueType reader (lib/ttf.c) for the host, with the address and undefined
# behaviour sanitizers where the compiler has them, makes its test fonts (a fixture with
# fontTools, and Wyrm Serif Bold with tools/mkfont.c, with fontTools' reading of its
# points) and runs tests/ttf_test.c.

set -eu

HOSTCC=${HOSTCC:-cc}
PYTHON=${PYTHON:-python3}
OUT=build/host
DIR=$OUT/ttf-test
mkdir -p "$DIR"

if ! $PYTHON -c 'import fontTools' 2>/dev/null; then
    echo "ttf_test: needs fontTools (pip install fonttools)" >&2
    exit 1
fi

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

$HOSTCC -std=c17 -O1 -g -Wall -Wextra -Werror $SAN -Iinclude tests/ttf_test.c lib/ttf.c \
    -o "$OUT/ttf_test"
SRC="tools/mkfont.c lib/stroke.c lib/stroke_font.c lib/gfx.c"
# shellcheck disable=SC2086 # SRC holds several files on purpose
$HOSTCC -std=c17 -O2 -Wall -Wextra -Werror -Iinclude $SRC -lm -o "$OUT/mkfont"

$PYTHON -I tests/ttf_fixture.py "$DIR/fixture.ttf"
"$OUT/mkfont" serif bold "$DIR/font.ttf"
$PYTHON -I - "$DIR/font.ttf" > "$DIR/points.txt" <<'PY'
import sys
from fontTools.ttLib import TTFont
f = TTFont(sys.argv[1])
glyf, hmtx, cmap = f["glyf"], f["hmtx"], f.getBestCmap()
for c in range(33, 127):
    g = glyf[cmap[c]]
    coords, ends, flags = g.getCoordinates(glyf)
    out, k = [], 0
    for i, ((x, y), fl) in enumerate(zip(coords, flags)):
        out.append("%d,%d,%d" % (x, y, fl & 1))
        if k < len(ends) and i == ends[k] and i + 1 < len(coords):
            out.append("|")
            k += 1
    print(c, hmtx[cmap[c]][0], " ".join(out))
print(32, hmtx[cmap[32]][0], "")
PY
"$OUT/ttf_test" "$DIR/fixture.ttf" "$DIR/font.ttf" "$DIR/points.txt"
