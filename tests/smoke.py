import sys, time, os
from harness import *
name = sys.argv[1]
work = f"{S}/run-{name}"; os.makedirs(work, exist_ok=True)
a = ap(work, sys.argv[2] if len(sys.argv) > 2 else "wpa2")
k = kos(work, f"{S}/test.img", trace=True)
log = wait_log(k, work, "connected to", 25)
if log:
    time.sleep(6)
    print(a.sh("cat /var/lib/misc/udhcpd.leases | wc -c; ip neigh; ping -c 5 -W 2 192.168.77.100", 20)[1])
print(drvlog(k, work))
k.shot(f"{work}/kos.ppm")
print(k.cmd("query-status"))
k.close(); a.close()
