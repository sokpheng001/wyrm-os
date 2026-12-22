#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-22
# Authors: kwan, oda, sokpheng001
#
# Builds tools/mkfont.c, makes the four families in both weights as TrueType files,
# checks that making them again gives the same bytes, and has tests/font_check.py
# (fontTools) read and check every file, its outlines against the kernel's own drawing,
# and checks the release zip (tools/mkzip.py) and its licence. Bad arguments must be refused.

set -eu

HOSTCC=${HOSTCC:-cc}
PYTHON=${PYTHON:-python3}
OUT=build/host
FONTS=$OUT/fonts-test
mkdir -p "$OUT" "$FONTS"

if ! $PYTHON -c 'import fontTools' 2>/dev/null; then
    echo "mkfont_test: needs fontTools (pip install fonttools)" >&2
    exit 1
fi

SRC="tools/mkfont.c lib/stroke.c lib/stroke_font.c lib/gfx.c"
# shellcheck disable=SC2086 # SRC holds several files on purpose
$HOSTCC -std=c17 -O2 -Wall -Wextra -Werror -Iinclude $SRC -lm -o "$OUT/mkfont"
$HOSTCC -std=c17 -O2 -Wall -Wextra -Werror -ffreestanding -Iinclude \
    tests/mkfont_test.c lib/stroke.c lib/stroke_font.c lib/gfx.c -o "$OUT/mkfont_test"

for fam in sans rounded serif simple; do
    for w in regular bold; do
        "$OUT/mkfont" $fam $w "$FONTS/$fam-$w.ttf"
        "$OUT/mkfont" $fam $w "$FONTS/again.ttf"
        cmp -s "$FONTS/$fam-$w.ttf" "$FONTS/again.ttf" || {
            echo "mkfont_test: $fam $w not the same twice"
            exit 1
        }
    done
done
for bad in "sans" "mono regular x.ttf" "sans heavy x.ttf"; do
    # shellcheck disable=SC2086 # each case is several words on purpose
    if "$OUT/mkfont" $bad 2>/dev/null; then
        echo "mkfont_test: mkfont accepted '$bad'"
        exit 1
    fi
done

"$OUT/mkfont_test" > "$FONTS/advances.txt"
"$OUT/mkfont_test" ink > "$FONTS/ink.txt"
$PYTHON -I tests/font_check.py "$FONTS" "$FONTS/advances.txt" "$FONTS/ink.txt"

# The release zip: every font with the readme and the licence, the same bytes twice, and
# the licence's text (after our copyright line) exactly SIL's OFL 1.1, as published at
# https://openfontlicense.org/documents/OFL.txt.
OFL_SHA256=fb755fa3280d1d215a20df2e64fe6a0f75f8208439b11671978214aae60d2997
ZIPPED=""
for fam in sans rounded serif simple; do
    for w in regular bold; do
        ZIPPED="$ZIPPED $FONTS/$fam-$w.ttf"
    done
done
# shellcheck disable=SC2086 # ZIPPED holds several files on purpose
$PYTHON -I tools/mkzip.py "$FONTS/fonts.zip" wyrm-fonts $ZIPPED fonts/README.md fonts/OFL.txt
# shellcheck disable=SC2086
$PYTHON -I tools/mkzip.py "$FONTS/again.zip" wyrm-fonts $ZIPPED fonts/README.md fonts/OFL.txt
cmp -s "$FONTS/fonts.zip" "$FONTS/again.zip" || {
    echo "mkfont_test: the fonts zip is not the same twice"
    exit 1
}
$PYTHON -I - "$FONTS/fonts.zip" "$OFL_SHA256" <<'PY' || exit 1
import hashlib, sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
names = sorted(z.namelist())
want = sorted(["wyrm-fonts/%s-%s.ttf" % (f, w) for f in ("sans", "rounded", "serif", "simple")
               for w in ("regular", "bold")] + ["wyrm-fonts/README.md", "wyrm-fonts/OFL.txt"])
if names != want or z.testzip() is not None:
    sys.exit("mkfont_test: the fonts zip holds the wrong files")
ofl = z.read("wyrm-fonts/OFL.txt").decode("ascii")
if "Copyright (c) 2026, kwan, oda, sokpheng001" not in ofl:
    sys.exit("mkfont_test: the licence has no copyright line")
body = ofl[ofl.index("This Font Software is licensed"):]
if hashlib.sha256(body.encode()).hexdigest() != sys.argv[2]:
    sys.exit("mkfont_test: the licence text differs from SIL's OFL 1.1")
PY
echo "mkfont_test: all passed"
