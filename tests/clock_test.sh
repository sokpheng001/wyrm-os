#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-22
# Authors: kwan, oda, sokpheng001
#
# Builds the wall-clock dates (lib/clock.c) for the host, with the address and undefined
# behaviour sanitizers where the compiler has them, and runs tests/clock_test.c.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

$HOSTCC -std=c17 -O1 -g -Wall -Wextra -Werror -ffreestanding $SAN -Iinclude \
    tests/clock_test.c lib/clock.c -o "$OUT/clock_test"

"$OUT/clock_test"
