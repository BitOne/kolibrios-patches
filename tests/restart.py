"""The access point goes away for a while, then comes back."""
import sys
from harness import *
work = f"{S}/run-restart{sys.argv[1]}{sys.argv[2]}"; os.makedirs(work, exist_ok=True)
a = ap(work, "wpa2"); a.sh("(nc -l -p 9000 < /dev/null > /tmp/up.bin 2>&1 &)"); k = kos(work, f"{S}/{sys.argv[2]}", trace=True)
ok = bool(wait_log(k, work, "connected to", 40)); time.sleep(6)
for off in (int(sys.argv[1]),):
    a.sh("killall hostapd"); time.sleep(off)
    a.sh("hostapd -B /conf/wpa2.conf > /dev/null"); a.sh("ip addr add 192.168.77.1/24 dev wlan0; killall udhcpd; udhcpd /conf/udhcpd.conf")
    good = False
    for _ in range(8):
        if ", 0% packet loss" in a.sh("ping -c 3 -i 0.2 -W 1 192.168.77.104", 8)[1]:
            good = True; break
    print("PASS" if good else "FAIL", f"restart: works again after {off} s without access point"); ok &= good
k.shot(f"{work}/kos.ppm"); print(a.sh("ip addr show wlan0; ip neigh; ps | grep -i udhcp")[1])
print(drvlog(k, work)[-900:]); k.close(); a.close(); sys.exit(not ok)
