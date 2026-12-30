"""usage: lag.py name image max_ms max_percent [ap=config] [extra=,calus=N] [join=no]
Measures how long programs are kept waiting while the driver works."""
import re, sys, time
from harness import *

name, img, max_ms, max_pct = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
opt = dict(a.split("=", 1) for a in sys.argv[5:])
work = f"{S}/run-lag-{name}"
os.makedirs(work, exist_ok=True)
a = ap(work, opt.get("ap", "wpa2"))
a.sh("(nc -l -p 9000 < /dev/null > /tmp/up.bin 2>&1 &)")
k = kos(work, img, opt.get("extra", ""))
time.sleep(int(opt.get("t", 50)))
path = f"{work}/m.bin"
k.hmp(f'pmemsave 0 0x10000000 "{path}"')
blob = open(path, "rb").read()
os.unlink(path)
rounds = {int(r): (int(l), int(p)) for r, l, p in
          re.findall(rb"LAGTEST: round (\d+) longest (\d+) ms, waiting (\d+) percent end", blob)}
net = re.search(rb"NETTEST: (down \d[^\n\0]{0,80}ms)", blob)
log = drvlog(k, work)
open(f"{work}/driver.log", "w").write(log)
k.shot(f"{work}/kos.ppm")
joined = "connected to" in log
worst = max((l for l, _ in rounds.values()), default=-1)
pct = max((p for _, p in rounds.values()), default=-1)
ok = len(rounds) >= 6 and worst <= max_ms and pct <= max_pct and joined == (opt.get("join") != "no")
print("PASS" if ok else "FAIL", f"lag {name}: longest wait {worst} ms, most time lost {pct} %, joined {joined},",
      net.group(1).decode() if net else "no transfer")
print("  rounds", " ".join(f"{l}ms/{p}%" for _, (l, p) in sorted(rounds.items())))
print("".join("  log: " + x + "\n" for x in log.split("\n") if "slow" in x or "fail" in x)[:600], end="")
k.close()
a.close()
sys.exit(not ok)
