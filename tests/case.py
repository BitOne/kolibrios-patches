"""usage: case.py name ap-config [loss=N] [extra=,noirq=on] [ini=file] [hold=seconds] [need=text]"""
import re, sys, time
from harness import *

name, conf = sys.argv[1:3]
opt = dict(a.split("=", 1) for a in sys.argv[3:])
work = f"{S}/run-{name}"
os.makedirs(work, exist_ok=True)
img = f"{S}/test.img"
if "ini" in opt:
    img = f"{work}/ini.img"
    subprocess.check_call(["cp", f"{S}/test.img", img])
    subprocess.check_call(["mcopy", "-o", "-i", img, opt["ini"], "::/SETTINGS/wifi.ini"])
a = ap(work, conf, opt.get("loss", 0), "trace" in opt)
fails = []


def check(what, ok, info=""):
    print(("PASS " if ok else "FAIL ") + f"{name}: {what} {info}")
    if not ok:
        fails.append(what)


a.sh("(nc -l -p 9000 < /dev/null > /tmp/up.bin 2>&1 &)")
k = kos(work, img, opt.get("extra", ""), opt.get("loss", 0), "trace" in opt)
if "need" in opt:
    log = wait_log(k, work, opt["need"], 40)
    check("log says: " + opt["need"], bool(log))
    check("did not join", "connected to" not in (log or "connected to"))
else:
    log = wait_log(k, work, "connected to", 40)
    check("joined the network", bool(log))
ip = None
for _ in range(20 if "need" not in opt else 0):
    m = re.search(r"(192\.168\.77\.1\d\d)\s.*00:15:af", a.sh("ip neigh")[1])
    if m:
        ip = m.group(1)
        break
    time.sleep(1)
if "need" not in opt:
    check("got an address", bool(ip), ip or "")
if ip:
    out = a.sh(f"ping -c 10 -i 0.2 -W 1 {ip}", 20)[1]
    got = int(re.search(r"(\d+) packets received", out).group(1))
    check("ping", got >= 9, f"{got}/10 " + (re.search(r"round-trip.*", out) or [""])[0])
    res = None
    end = time.time() + 45
    while time.time() < end and not res:
        path = f"{work}/m.bin"
        k.hmp(f'pmemsave 0 0x10000000 "{path}"')
        blob = open(path, "rb").read()
        m = re.search(rb"NETTEST: (down \d[^\n\0]{0,80}ms)", blob)
        os.unlink(path)
        res = m and m.group(1).decode()
        m2 = re.search(rb"NETTEST: (free stack \d[^\n\0]{0,90})", blob)
        time.sleep(1)
    sums = re.findall(r"[0-9a-f]{32}", a.sh("md5sum /www/big.bin /tmp/up.bin")[1])
    check("2 MB down and back up unchanged", len(sums) == 2 and sums[0] == sums[1], str(res))
    print(f"INFO {name}: " + (m2.group(1).decode() if res and m2 else "no counters"))
    if "trace" in opt:
        n = len(re.findall(r"tx q1 .* fc 0841 len 147 ", open(f"{work}/kos.err").read()))
        print(f"INFO {name}: {n} answers to key renewals")
    if "hold" in opt:
        n = int(opt["hold"])
        out = a.sh(f"ping -c {n * 5} -i 0.2 -W 1 {ip}", n + 15)[1]
        got = int(re.search(r"(\d+) packets received", out).group(1))
        check(f"stays up for {n} s", got >= n * 5 * 0.97, f"{got}/{n * 5}")
log = drvlog(k, work)
open(f"{work}/driver.log", "w").write(log)
open(f"{work}/ap.log", "w").write(a.text + a.sh("cat /tmp/hostapd.log; hostapd_cli all_sta; dmesg | tail -40; cat /proc/interrupts")[1])
k.shot(f"{work}/kos.ppm")
if fails:
    print(log[-1500:])
k.close(); a.close()
sys.exit(bool(fails))
