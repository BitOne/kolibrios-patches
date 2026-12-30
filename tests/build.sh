#!/bin/bash
# usage: tests/build.sh <kolibrios source tree> <official kolibri.img> <test folder>
# Fills the test folder with the images that the tests use:
#   plain.img  what build.sh makes
#   test.img   plain.img with the transfer test and a saved network
#   lag.img    test.img with the waiting time test
#   cards.img  a second wifi driver, WIFISIM, for tests/cards.py
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
src=$(realpath "$1"); official=$(realpath "$2"); out=$(realpath -m "$3")
export MTOOLS_SKIP_CHECK=1
mkdir -p "$out/files"
"$root/build.sh" "$src" "$official" "$out/files"
make -s -j"$(nproc)" -C "$root/driver" B="$out/b-drv" 2> "$out/drv.log"
make -s -C "$root/app" B="$out/b-app" 2>> "$out/drv.log"
"$out/files/kpackl" "$out/b-drv/WIFISIM.SYS" > /dev/null
printf '[wifi]\r\nssid=HomeNet\r\npassword=correct horse\r\n' > "$out/wifi.ini"

cp "$out/files/kolibri.img" "$out/plain.img"
"$root/tests/testimg.sh" "$out/plain.img" "$out/test.img" "$out/b-app/NETTEST" "$out/wifi.ini"
cp "$out/test.img" "$out/lag.img"
mtype -i "$out/lag.img" ::/SETTINGS/AUTORUN.DAT > "$out/autorun"
printf '/SYS/LAGTEST "" 0\r\n' >> "$out/autorun"
mcopy -o -i "$out/lag.img" "$out/autorun" ::/SETTINGS/AUTORUN.DAT
mcopy -o -i "$out/lag.img" "$out/b-app/LAGTEST" ::/LAGTEST

printf '1234:11e8=WIFISIM\n' | cat "$root/driver/cards.ini" - > "$out/cards.ini"
CARDS=$out/cards.ini KERNEL=$out/files/KERNEL.MNT "$root/tools/make_image.sh" "$official" "$out/two.img" \
	"$out/files/ATH5K.SYS $out/b-drv/WIFISIM.SYS" "$out/files/NETCFG" "$out/files/WIFI"
"$root/tests/testimg.sh" "$out/two.img" "$out/cards.img" "$out/b-app/NETTEST"
