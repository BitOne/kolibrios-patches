"""Join a network by hand in the wifi window, starting without saved settings."""
import sys
from harness import *
work = f"{S}/run-gui"; os.makedirs(work, exist_ok=True)
img = f"{work}/gui.img"
subprocess.check_call(["cp", f"{S}/plain.img", img])
subprocess.run(["mdel", "-i", img, "::/SETTINGS/wifi.ini"])
a = ap(work, "wpa2"); k = kos(work, img)

wait_log(k, work, "scanning only", 30); time.sleep(9)
open_wifi(k); k.shot(f"{work}/1.ppm")
typ(k, "\tHomeNet\tshort\n"); time.sleep(1.5); k.shot(f"{work}/2.ppm")
for _ in range(5):
    k.hmp("sendkey backspace 60"); time.sleep(0.1)
typ(k, "correct horse\n")
log = wait_log(k, work, "connected to", 15); time.sleep(9); k.shot(f"{work}/3.ppm")
print("PASS" if log else "FAIL", "gui: joined from the window")
out = a.sh("ping -c 5 -i 0.2 -W 1 192.168.77.104", 10)[1]
print("PASS" if ", 0% packet loss" in out else "FAIL", "gui: network works")
print(drvlog(k, work)[-700:]); k.close(); a.close(); sys.exit(not log)
