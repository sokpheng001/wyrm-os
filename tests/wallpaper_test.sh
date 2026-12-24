#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-25
# Authors: kwan, oda, sokpheng001
#
# Host tests for the wallpaper (lib/wallpaper.c, tests/wallpaper_test.c), with the
# sanitizers when the host compiler has them.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

# shellcheck disable=SC2086 # SAN holds several words on purpose
$HOSTCC -std=c17 -O2 -g -Wall -Wextra -Werror $SAN -Iinclude tests/wallpaper_test.c \
    lib/wallpaper.c lib/glass.c lib/gfx.c lib/gfx_text.c lib/font.c -o "$OUT/wallpaper_test"
"$OUT/wallpaper_test" "$OUT/wallpaper-day.ppm" "$OUT/wallpaper-night.ppm"
