#!/bin/bash
# usage: build_kernel.sh <kolibrios source tree> <output file> [patch file...]
# Builds the kernel like the official 2026-12-22 image, with optional patches.
# A patched kernel shows "-w" at the end of its version on the blue boot screen.
# Needs fasm, gcc, make and patch.
set -e
src=$(realpath "$1"); out=$(realpath -m "$2"); shift 2; fix=()
for p in "$@"; do fix+=("$(realpath "$p")"); done
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work/kernel"
cp -r "$src/kernel/trunk" "$work/kernel/trunk"
cp -r "$src/programs/other/kpack" "$work/kpack"
packer=$(dirname "$(find "$work/kpack" -path '*kerpack_linux/Makefile')")
make -C "$packer" kerpack > "$work/log" 2>&1 || { cat "$work/log"; exit 1; }
id=(-dBUILD_OFFSET=9283 -dBUILD_CMTID=0x07c49623 -dBUILD_TIME=202612221847)
if [ ${#fix[@]} -gt 0 ]; then
	for p in "${fix[@]}"; do patch -d "$work" -p1 < "$p"; done
	id+=(-dBUILD_DBGTAG=0x77)
fi
cd "$work/kernel/trunk"
echo "lang fix en_US" > lang.inc
fasm -m 262144 kernel.asm kernel.mnt "${id[@]}" | tail -n 1
"$packer/kerpack" kernel.mnt
cp kernel.mnt "$out"
