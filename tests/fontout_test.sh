#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-23
# Authors: kwan, oda, sokpheng001
#
# Host tests for the font reader's answer (lib/fontout.c, tests/fontout_test.c), with the
# sanitizers when the host compiler has them: the fixture font from tests/ttf_fixture.py
# and Wyrm Serif Bold from tools/mkfont.c. Needs fontTools.

set -eu

HOSTCC=${HOSTCC:-cc}
PYTHON=${PYTHON:-python3}
OUT=build/host
DIR=$OUT/fontout-test
mkdir -p "$DIR"

if ! $PYTHON -c 'import fontTools' 2>/dev/null; then
    echo "fontout_test: needs fontTools (pip install fonttools)" >&2
    exit 1
fi

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

# shellcheck disable=SC2086 # SAN holds several flags on purpose
$HOSTCC -std=c17 -O1 -g -Wall -Wextra -Werror $SAN -Iinclude tests/fontout_test.c lib/fontout.c \
    lib/ttf.c -o "$OUT/fontout_test"
SRC="tools/mkfont.c lib/stroke.c lib/stroke_font.c lib/gfx.c"
# shellcheck disable=SC2086 # SRC holds several files on purpose
$HOSTCC -std=c17 -O2 -Wall -Wextra -Werror -Iinclude $SRC -lm -o "$OUT/mkfont"

$PYTHON -I tests/ttf_fixture.py "$DIR/fixture.ttf"
"$OUT/mkfont" serif bold "$DIR/font.ttf"
"$OUT/fontout_test" "$DIR/fixture.ttf" "$DIR/font.ttf"
