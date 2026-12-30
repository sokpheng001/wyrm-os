#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-30
# Authors: kwan, oda, sokpheng001
#
# Host tests for scaling a photo to cover the screen (lib/photo.c, tests/photo_test.c),
# with the sanitizers when the host compiler has them.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

# shellcheck disable=SC2086 # SAN holds several words on purpose
$HOSTCC -std=c17 -O2 -g -Wall -Wextra -Werror $SAN -Iinclude tests/photo_test.c lib/photo.c \
    -o "$OUT/photo_test"
"$OUT/photo_test"
