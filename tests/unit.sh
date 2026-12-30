#!/bin/sh
# Builds and runs the host tests with memory and undefined behaviour checks.
set -e
cd "$(dirname "$0")"; out=$(mktemp -d)
F="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra"
gcc $F test_crypto.c ../driver/net80211/crypto.c -o "$out/crypto"
gcc $F test_sta.c ../driver/net80211/crypto.c -o "$out/sta"
"$out/crypto" | tail -n 1
for seed in 1 2 3 4; do "$out/sta" "${1:-600000}" $seed > "$out/$seed.log" 2>&1 || { tail -n 40 "$out/$seed.log"; exit 1; } & pids="$pids $!"; done
for p in $pids; do wait "$p" || bad=1; done
cat "$out/1.log"; rm -r "$out"
[ -z "$bad" ] && echo "PASS all 4 random seeds" || { echo FAIL; exit 1; }
