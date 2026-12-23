#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-23
# Authors: kwan, oda, sokpheng001
#
# Host tests for the outline filler (lib/outline.c, tests/outline_test.c), with the
# sanitizers when the host compiler has them, on Wyrm Sans and Wyrm Serif Bold made by
# tools/mkfont.c.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
DIR=$OUT/outline-test
mkdir -p "$DIR"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

# shellcheck disable=SC2086 # SAN holds several flags on purpose
$HOSTCC -std=c17 -O2 -g -Wall -Wextra -Werror $SAN -Iinclude tests/outline_test.c lib/outline.c \
    lib/ttf.c -lm -o "$OUT/outline_test"
SRC="tools/mkfont.c lib/stroke.c lib/stroke_font.c lib/gfx.c"
# shellcheck disable=SC2086 # SRC holds several files on purpose
$HOSTCC -std=c17 -O2 -Wall -Wextra -Werror -Iinclude $SRC -lm -o "$OUT/mkfont"

"$OUT/mkfont" sans regular "$DIR/sans.ttf"
"$OUT/mkfont" serif bold "$DIR/serif.ttf"
"$OUT/outline_test" "$DIR/sans.ttf" "$DIR/serif.ttf"
