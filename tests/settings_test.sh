#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-29
# Authors: kwan, oda, sokpheng001
#
# Host tests for the settings file (lib/settings.c, tests/settings_test.c), with the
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
$HOSTCC -std=c17 -O2 -g -Wall -Wextra -Werror $SAN -Iinclude tests/settings_test.c lib/settings.c lib/wallpaper.c \
    lib/theme.c lib/clock.c lib/stroke_font.c lib/stroke.c lib/gfx.c -o "$OUT/settings_test"
"$OUT/settings_test"
