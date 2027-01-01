#!/bin/sh
# usage: make_image.sh kolibri.img out.img "DRIVER.SYS..." NETCFG [WIFI] [wifi.ini]
# Adds wifi drivers and the wifi window to a KolibriOS image, and a patched kernel and
# address program if KERNEL and ZEROCONF are set, and a patched Intel screen
# driver if VIDINTEL is set, and a patched taskbar if TASKBAR is set. CARDS is the list of known cards.
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
src=$1; out=$2; drv=$3; netcfg=$4; app=$5; ini=$6
cp "$src" "$out"; chmod u+w "$out"
[ -z "$KERNEL" ] || mcopy -o -i "$out" "$KERNEL" ::/KERNEL.MNT
[ -z "$ZEROCONF" ] || mcopy -o -i "$out" "$ZEROCONF" ::/NETWORK/@ZEROCONF
[ -z "$VIDINTEL" ] || mcopy -o -i "$out" "$VIDINTEL" ::/DRIVERS/VIDINTEL.SYS
[ -z "$TASKBAR" ] || mcopy -o -i "$out" "$TASKBAR" ::/@TASKBAR
for d in $drv; do
	mcopy -o -i "$out" "$d" "::/DRIVERS/$(basename "$d")"
done
mcopy -o -i "$out" "${CARDS:-$here/driver/cards.ini}" ::/SETTINGS/WIFIDRV.INI
mcopy -o -i "$out" "$netcfg" ::/NETWORK/NETCFG
if [ -n "$app" ]; then
	mcopy -o -i "$out" "$app" ::/NETWORK/WIFI
	work=$(mktemp -d)
	for size in 32 18; do
		mcopy -i "$out" "::/ICONS$size.PNG" "$work/$size.png"
		"$here/tools/add_icon.py" "$work/$size.png" "$here/assets/wifi$size.png" "$work/new$size.png" > "$work/number$size"
		mcopy -o -i "$out" "$work/new$size.png" "::/ICONS$size.PNG"
	done
	mtype -i "$out" ::/SETTINGS/SYSPANEL.INI |
		awk -v n="$(cat "$work/number32")" '{ print } /^Network Devices=/ { print "Wifi=network/wifi," n "\r" }' > "$work/panel"
	grep -q '^Wifi=' "$work/panel"
	mcopy -o -i "$out" "$work/panel" ::/SETTINGS/SYSPANEL.INI
	mcopy -i "$out" ::/SETTINGS/MENU.DAT "$work/menu"
	LC_ALL=C awk -v n="$(cat "$work/number18")" '{ print } /\|network\/netcfg/ { print n " Wifi                 |network/wifi\r" }' "$work/menu" > "$work/menu2"
	grep -aq '|network/wifi' "$work/menu2"
	mcopy -o -i "$out" "$work/menu2" ::/SETTINGS/MENU.DAT
	autorun=$work/autorun
	mtype -i "$out" ::/SETTINGS/AUTORUN.DAT |
		awk '{ print } /^\/SYS\/NETWORK\/@ZEROCONF/ { print "/SYS/NETWORK/WIFI       auto 0\t# Saved wifi network\r" }' > "$autorun"
	grep -q '^/SYS/NETWORK/WIFI' "$autorun"
	mcopy -o -i "$out" "$autorun" ::/SETTINGS/AUTORUN.DAT
	rm -r "$work"
fi
[ -z "$ini" ] || mcopy -o -i "$out" "$ini" ::/SETTINGS/wifi.ini
mdir -i "$out" ::/DRIVERS | tail -n 1
