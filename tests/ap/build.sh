#!/bin/sh
set -e
src=$(dirname "$0"); bin=$1; out=$2
rm -rf "$out.d"; mkdir -p "$out.d/bin" "$out.d/proc" "$out.d/sys" "$out.d/dev"
cp "$bin/busybox" "$bin/hostapd" "$bin/hostapd_cli" "$out.d/bin/"
cp "$src/init" "$out.d/init"; cp -r "$src/conf" "$out.d/conf"; chmod 755 "$out.d/init"
(cd "$out.d" && find . | cpio -o -H newc 2>/dev/null | gzip -1) > "$out"
