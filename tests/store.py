"""usage: store.py usb|ide|foreign|bootusb|bootide <image>

Remember the network on the disk, start again without touching anything, then forget it.
The power is cut after each step. "foreign" is a USB disk without kolibri.img: it must not change.
"bootusb" and "bootide" start KolibriOS from the disk itself, with syslinux and memdisk.
"""
import hashlib, struct, sys
from harness import *

kind, img = sys.argv[1:3]
work = f"{S}/run-store-{kind}"; os.makedirs(work, exist_ok=True)
disk = f"{work}/disk.img"; part = disk + "@@1M"; bad = 0
with open(disk, "wb") as f:
    f.truncate(80 << 20); f.seek(446)
    f.write(struct.pack("<B3sB3sII", 0x80, b"\xfe\xff\xff", 0x0C, b"\xfe\xff\xff", 2048, (79 << 20) // 512) + bytes(48) + b"\x55\xaa")
subprocess.check_call(["mformat", "-i", part, "-F", "-c", "1", "-T", str((79 << 20) // 512), "-h", "255", "-s", "63", "::"])
subprocess.check_call(["mcopy", "-i", part, img, "::/holiday.img" if kind == "foreign" else "::/kolibri.img"])
if kind.startswith("boot"):
    open(f"{work}/syslinux.cfg", "w").write("DEFAULT k\nLABEL k\n KERNEL memdisk\n INITRD kolibri.img\n APPEND floppy\n")
    subprocess.check_call(["mcopy", "-i", part, "/usr/lib/syslinux/memdisk", f"{work}/syslinux.cfg", "::/"])
    subprocess.check_call(["syslinux", "--install", "--offset", str(1 << 20), disk])
    with open(disk, "r+b") as f:
        f.write(open("/usr/lib/syslinux/mbr/mbr.bin", "rb").read()[:440])
ARGS = ["-drive", f"file={disk},if=ide,index=2,format=raw"] if kind.endswith("ide") else \
    ["-device", "usb-ehci,id=e", "-drive", f"file={disk},if=none,id=u,format=raw", "-device", "usb-storage,bus=e.0,drive=u" + (",bootindex=0" if kind == "bootusb" else "")]


def check(what, ok, info=""):
    global bad
    bad += not ok
    print("PASS" if ok else "FAIL", f"store {kind}:", what, info)


def digest():
    return hashlib.md5(open(disk, "rb").read()).hexdigest()


def saved():
    r = subprocess.run(["mtype", "-i", part, "::/wifi.ini"], capture_output=True)
    return r.stdout if r.returncode == 0 else None


before = digest(); a = ap(work, "wpa2")
k = kos(work, None if kind.startswith("boot") else img, args=ARGS); wait_log(k, work, "scanning only", 30); time.sleep(12)
open_wifi(k); click(k); typ(k, "\tHomeNet\tcorrect horse\n")
check("joined from the window", bool(wait_log(k, work, "connected to", 20))); time.sleep(1); k.shot(f"{work}/1.ppm"); time.sleep(1); k.close()
if kind == "foreign":
    check("disk not changed", digest() == before)
else:
    check("saved on the disk", saved() == b"[wifi]\r\nssid=HomeNet\r\npassword=correct horse\r\n", str(saved()))
    k = kos(work, None if kind.startswith("boot") else img, args=ARGS)
    check("joined by itself after a new start", bool(wait_log(k, work, "connected to", 45))); time.sleep(5)
    check("network works", ", 0% packet loss" in a.sh("ping -c 5 -i 0.2 -W 1 192.168.77.104", 10)[1])
    open_wifi(k); k.shot(f"{work}/2.ppm"); click(k); time.sleep(2); k.shot(f"{work}/3.ppm"); time.sleep(1); k.close()
    check("forgotten when the box is cleared", saved() is None, str(saved()))
    check("no password left in kolibri.img", subprocess.run(["mtype", "-i", part, "::/kolibri.img"], capture_output=True).stdout == open(img, "rb").read())
a.close(); sys.exit(bad > 0)
