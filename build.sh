#!/bin/bash
# usage: build.sh <kolibrios source tree> <official kolibri.img> [output folder]
# Builds the drivers, the programs and the patched system files from source, and puts them
# in a copy of the official image. The result is kolibri.img in the output folder, by default dist.
# Needs the packages listed in the Dockerfile.
set -euo pipefail
root=$(cd "$(dirname "$0")" && pwd)
src=$(realpath "$1"); official=$(realpath "$2"); out=$(realpath -m "${3:-$root/dist}")
export MTOOLS_SKIP_CHECK=1
mkdir -p "$out"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT

cp -r "$src/programs/other/kpack" "$work/kpack"
(cd "$work/kpack" && fasm kpackl.asm kpackl > /dev/null && chmod +x kpackl)
cp "$work/kpack/kpackl" "$out/kpackl"
export KPACK=$out/kpackl

make -s -j"$(nproc)" -C "$root/driver" B="$work/driver" "$work/driver/ATH5K.SYS" 2> "$work/log" || { cat "$work/log"; exit 1; }
make -s -C "$root/app" B="$work/app" 2> "$work/log" || { cat "$work/log"; exit 1; }
cp "$work/driver/ATH5K.SYS" "$work/app/WIFI" "$out/"
for file in ATH5K.SYS WIFI; do "$KPACK" "$out/$file" > /dev/null; done

"$root/tools/build_kernel.sh" "$src" "$out/KERNEL.MNT" \
	"$root"/patches/{refused-connection,tcp-retransmit,tcp-reassembly,tcp-queue,tcp-output-lock,tcp-segment-size,socket-alloc-deadlock,socket-free-list,socket-queue-leak,socket-input-free,socket-process-end,socket-wait-terminate,hardware-reset,arp-wait,ide-lba28-dma}.patch
"$root/tools/build_zeroconf.sh" "$src" "$out/@ZEROCONF" "$root/patches/dhcp-resend.patch"
"$root/tools/build_vidintel.sh" "$src" "$out/VIDINTEL.SYS" "$root/patches/vidintel-panel.patch"
"$root/tools/build_netcfg.sh" "$src" "$out/NETCFG"
"$root/tools/build_patched.sh" "$src" drivers/mouse/ps2mouse4d/ps2mouse.asm "$out/PS2MOUSE.SYS" "$root/patches/synaptics-touchpad.patch"
for hc in ehci uhci; do
	"$root/tools/build_patched.sh" "$src" "drivers/usb/$hc.asm" "$out/${hc^^}.SYS" "$root/patches/usb-power-off.patch"
done
"$root/tools/build_patched.sh" "$src" programs/system/taskbar/TASKBAR.ASM "$out/@TASKBAR" "$root/patches/taskbar-layout-label.patch"

KERNEL=$out/KERNEL.MNT ZEROCONF=$out/@ZEROCONF VIDINTEL=$out/VIDINTEL.SYS TASKBAR=$out/@TASKBAR \
	"$root/tools/make_image.sh" "$official" "$out/kolibri.img" "$out/ATH5K.SYS $out/PS2MOUSE.SYS $out/EHCI.SYS $out/UHCI.SYS" "$out/NETCFG" "$out/WIFI"
