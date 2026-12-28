#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-28
# Authors: kwan, oda, sokpheng001
#
# Host tests for the icons (lib/icons.c, tests/icons_test.c), with the sanitizers when
# the host compiler has them. Writes build/host/icons.ppm, all icons at 96 pixels.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

# shellcheck disable=SC2086 # SAN holds several words on purpose
$HOSTCC -std=c17 -O2 -g -Wall -Wextra -Werror $SAN -Iinclude tests/icons_test.c lib/icons.c \
    lib/gfx.c -o "$OUT/icons_test"
"$OUT/icons_test" "$OUT/icons.ppm"
