"""usage: panel.py name image expected-size [device options]
Starts KolibriOS in a 640x480 mode next to a simulated 915GM panel and reads the screen size it ends up with."""
import re, sys, time
from harness import *

name, img, want = sys.argv[1:4]
opt = sys.argv[4] if len(sys.argv) > 4 else ""
work = f"{S}/run-panel-{name}"
os.makedirs(work, exist_ok=True)
local = f"{work}/kos.img"
subprocess.check_call(["cp", img, local])
vm = VM("kos", ["-m", "256", "-drive", f"file={local},if=floppy,format=raw", "-boot", "a", "-vga", "none",
                "-device", "VGA,addr=3,xres=640,yres=480,xmax=640,ymax=480,edid=on",
                "-device", "i915gm-panel,addr=2" + (opt and "," + opt)], False, work)
time.sleep(25)
vm.shot(f"{work}/screen.ppm")
lfb = re.search(r"BAR0: 32 bit prefetchable memory at (0x[0-9a-f]+)", vm.hmp("info pci"))
w, h = map(int, want.split("x"))
if lfb:
    vm.hmp(f'pmemsave {lfb.group(1)} {w * h * 4} "{work}/lfb.bin"')
    d = open(f"{work}/lfb.bin", "rb").read()
    rgb = bytearray(w * h * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = d[2::4], d[1::4], d[0::4]
    open(f"{work}/lfb.ppm", "wb").write(b"P6\n%d %d\n255\n" % (w, h) + rgb)
vm.close()
writes = dict(re.findall(r"panel: (\w+) = (\w+)", open(f"{work}/kos.err").read()))
print(name, "last register values:", " ".join(f"{a}={v}" for a, v in sorted(writes.items())) or "none written")
