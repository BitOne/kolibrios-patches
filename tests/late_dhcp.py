"""usage: late_dhcp.py <image> <seconds>

The DHCP server starts some seconds after KolibriOS joined, so the first requests get no answer.
"""
import sys
from harness import *

img, late = sys.argv[1], int(sys.argv[2])
work = f"{S}/run-late{sys.argv[2]}{os.path.basename(img)}"; os.makedirs(work, exist_ok=True)
a = ap(work, "wpa2"); a.sh("killall udhcpd"); k = kos(work, img)
ok = bool(wait_log(k, work, "connected to", 40)); t = time.time()
time.sleep(late); a.sh("udhcpd /conf/udhcpd.conf"); got = None
while ok and time.time() - t < late + 22 and got is None:
    if ", 0% packet loss" in a.sh("ping -c 1 -W 1 192.168.77.104")[1]:
        got = time.time() - t
    time.sleep(0.5)
print("PASS" if got else "FAIL", f"late DHCP server, {late} s:", f"address after {got:.0f} s" if got else "no address")
k.shot(f"{work}/kos.ppm"); k.close(); a.close(); sys.exit(not got)
