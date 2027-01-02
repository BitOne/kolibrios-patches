#!/bin/sh
# usage: build_patched.sh <kolibrios source tree> <file.asm> <output file> [patch...]
# Builds one driver or program of KolibriOS with patches. The path of the .asm file starts at the source tree.
set -e
src=$(cd "$1" && pwd); file=$2; out=$3; shift 3
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work/$(dirname "$file")" "$work/drivers" "$work/programs/develop/libraries"
cp "$src"/drivers/*.inc "$work/drivers/"
cp "$src"/programs/*.inc "$work/programs/"
cp -r "$src/programs/develop/libraries/box_lib" "$work/programs/develop/libraries/"
case $file in
drivers/usb/*) mkdir -p "$work/kernel/trunk/bus/usb"; cp "$src"/kernel/trunk/bus/usb/*.inc "$work/kernel/trunk/bus/usb/" ;;
esac
cp -r "$src/$(dirname "$file")/." "$work/$(dirname "$file")/"
for p in "$@"; do patch -s --binary -d "$work" -p1 < "$p"; done
cd "$work/$(dirname "$file")"
echo "lang fix en_US" > lang.inc
fasm -m 65536 "$(basename "$file")" "$work/result" > /dev/null
case $file in
drivers/*) EXENAME=$work/result fasm "$src/data/common/pestrip.asm" "$out" > /dev/null ;;
*) cp "$work/result" "$out" ;;
esac
"${KPACK:-kpackl}" "$out" > /dev/null
