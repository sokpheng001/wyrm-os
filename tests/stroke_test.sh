#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-21
# Authors: kwan, oda, sokpheng001
#
# Builds the stroke font (lib/stroke.c, lib/stroke_font.c) for the host and runs
# tests/stroke_test.c, with the address and undefined-behaviour checkers where the host
# compiler has them. Also checks that lib/stroke_font.c is what tools/mkstroke.c makes.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

$HOSTCC -std=c17 -O2 -Wall -Wextra -Werror -ffp-contract=off tools/mkstroke.c -o "$OUT/mkstroke"
"$OUT/mkstroke" "$OUT/stroke_font.c"
if ! cmp -s "$OUT/stroke_font.c" lib/stroke_font.c; then
    echo "lib/stroke_font.c is out of date: run make stroke-font"
    exit 1
fi

$HOSTCC -std=c17 -O1 -g -Wall -Wextra -Werror $SAN -Iinclude \
    tests/stroke_test.c lib/stroke.c lib/stroke_font.c lib/gfx.c lib/gfx_text.c lib/font.c \
    -lm -o "$OUT/stroke_test"

"$OUT/stroke_test"
