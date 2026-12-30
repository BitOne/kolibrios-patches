"""usage: cards.py <image with the ATH5K and WIFISIM drivers>

Two wifi cards in one computer: open the window from the System panel, join a network with each card.
"""
import sys
from harness import *

work = f"{S}/run-cards"; os.makedirs(work, exist_ok=True); bad = 0


def check(what, ok):
    global bad
    bad += not ok
    print("PASS" if ok else "FAIL", "cards:", what)


a = ap(work, "wpa2"); k = kos(work, sys.argv[1], args=["-device", "edu"])
check("first card starts", bool(wait_log(k, work, "scanning only", 40))); time.sleep(8)
open_wifi(k); k.shot(f"{work}/1.ppm")
move(k, 342, -229); click(k, 4); k.shot(f"{work}/2.ppm")
typ(k, "\tSimNet\t\n")
check("second card joins its network", bool(wait_log(k, work, "connected to SimNet", 15))); k.shot(f"{work}/3.ppm")
click(k, 3); typ(k, "\t" + "\b" * 6 + "HomeNet\tcorrect horse\n")
check("first card joins its network", bool(wait_log(k, work, "connected to HomeNet", 15))); time.sleep(2); k.shot(f"{work}/4.ppm")
k.close(); a.close(); sys.exit(bad > 0)
