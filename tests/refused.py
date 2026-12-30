"""usage: refused.py <image> [outage seconds]

Refused and timed out connections must not hurt the system, also when the access point goes away afterwards.
"""
import sys
from harness import *

img, off = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 0
work = f"{S}/run-refused{off}"; os.makedirs(work, exist_ok=True)
a = ap(work, "wpa2"); a.sh("(nc -l -p 9000 < /dev/null > /tmp/up.bin 2>&1 &)"); k = kos(work, img)
bad = 0


def check(what, ok, info=""):
    global bad
    bad += not ok
    print("PASS" if ok else "FAIL", "refused:", what, info)


def memory(rx):
    path = f"{work}/mem.bin"
    k.hmp(f'pmemsave 0 0x10000000 "{path}"')
    d = open(path, "rb").read(); os.unlink(path)
    return sorted({m.group(0).decode("latin1") for m in re.finditer(rx, d)})


check("joined", bool(wait_log(k, work, "connected to", 40)))
end = time.time() + 35; r = []
while time.time() < end and not r:
    r = memory(rb"NETTEST: 200 refused in \d+[^\n\0]{10,90}(?:dead|works)"); time.sleep(1)
check("TCP works after refused and timed out connections", bool(r) and "accepted 0" in r[0] and "works" in r[0], (r or ["no result"])[0])
if off:
    a.sh("killall hostapd"); time.sleep(off)
    a.sh("hostapd -B /conf/wpa2.conf > /dev/null"); a.sh("ip addr add 192.168.77.1/24 dev wlan0; killall udhcpd; udhcpd /conf/udhcpd.conf")
    end = time.time() + 20; back = False
    while time.time() < end and not back:
        back = ", 0% packet loss" in a.sh("ping -c 3 -i 0.2 -W 1 192.168.77.104", 8)[1]
    check(f"network is back after {off} s without access point", back)
crash = memory(rb"forced terminate PID: \w+ \[\w+\]")
check("no program crashed", not crash, str(crash))
k.close(); a.close(); sys.exit(bad > 0)
