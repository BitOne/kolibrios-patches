#!/bin/sh
# usage: build_vidintel.sh <kolibrios source dir> out.sys [patch...]
set -e
src=$(cd "$1" && pwd); out=$2; shift 2
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/drivers/video"
cp "$src"/drivers/*.inc "$tmp/drivers/"; cp "$src/drivers/video/vidintel.asm" "$tmp/drivers/video/"
for p in "$@"; do patch -s -d "$tmp" -p1 < "$p"; done
(cd "$tmp/drivers/video" && fasm vidintel.asm vidintel.sys > /dev/null)
EXENAME=$tmp/drivers/video/vidintel.sys fasm "$src/data/common/pestrip.asm" "$out" > /dev/null
"${KPACK:-kpackl}" "$out" > /dev/null
