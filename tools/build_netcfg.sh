#!/bin/sh
# usage: build_netcfg.sh <kolibrios source tree> <output file>
# Builds the network set-up tool with the wifi cards of driver/cards.ini added to its card table.
set -e
work=$(mktemp -d); mkdir -p "$work/network"
cp "$1"/programs/*.inc "$work/"
cp -r "$1/programs/network/netcfg" "$work/network/"
sed -n 's/^\([0-9a-f]\{4\}\):\([0-9a-f]\{4\}\)=\([A-Z0-9_]*\).*/db  \x27\3\x27, 0\ndd  0x\2\1\ndd  0x0\n/p' \
	"${CARDS:-$(dirname "$0")/../driver/cards.ini}" > "$work/cards"
awk -v f="$work/cards" '/driverlist end/ { while ((getline line < f) > 0) print line } { print }' \
	"$1/programs/network/netcfg/drivers.inc" > "$work/network/netcfg/drivers.inc"
echo "lang fix en_US" > "$work/network/netcfg/lang.inc"
(cd "$work/network/netcfg" && fasm netcfg.asm netcfg >/dev/null)
"${KPACK:-kpackl}" "$work/network/netcfg/netcfg" >/dev/null
cp "$work/network/netcfg/netcfg" "$2"
rm -rf "$work"
