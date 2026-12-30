#!/bin/sh
# usage: testimg.sh in.img out.img NETTEST [wifi.ini]
# Adds the transfer test and the debug board to an image.
set -e
cp "$1" "$2"
mtype -i "$2" ::/SETTINGS/AUTORUN.DAT | sed 's|^#/SYS/DEVELOP/BOARD .*|/SYS/DEVELOP/BOARD "" 50|' > "$2.txt"
printf '/SYS/NETTEST "" 0\r\n' >> "$2.txt"
mcopy -o -i "$2" "$2.txt" ::/SETTINGS/AUTORUN.DAT
mcopy -o -i "$2" "$3" ::/NETTEST
[ -z "$4" ] || mcopy -o -i "$2" "$4" ::/SETTINGS/wifi.ini
rm "$2.txt"
