#!/bin/sh
# usage: build_zeroconf.sh <kolibrios source tree> <output file> [patch file]
# Builds the program that asks for a network address, with an optional patch.
set -e
work=$(mktemp -d); mkdir -p "$work/programs/network"
cp "$1"/programs/*.inc "$work/programs/"
cp -r "$1/programs/network/zeroconf" "$work/programs/network/"
[ -z "$3" ] || patch -d "$work" -p1 < "$3"
(cd "$work/programs/network/zeroconf" && fasm zeroconf.asm zeroconf > /dev/null)
"${KPACK:-kpackl}" "$work/programs/network/zeroconf/zeroconf" > /dev/null
cp "$work/programs/network/zeroconf/zeroconf" "$2"
rm -rf "$work"
