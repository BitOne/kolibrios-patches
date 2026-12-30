"""Runs a Linux access point and KolibriOS in two virtual machines on one simulated radio."""
import json, os, re, socket, subprocess, sys, time

S = os.environ["S"]
QEMU = [S + "/b-qemu/qemu-system-x86_64", "-L", S + "/up/x-qemu/pc-bios"]
ACCEL = ["-M", "pc,accel=kvm", "-cpu", "host"]


class VM:
    def __init__(self, name, args, serial, work):
        self.mon = f"{work}/{name}.qmp"
        self.log = open(f"{work}/{name}.err", "wb")
        self.ser_path = f"{work}/{name}.ser"
        cmd = QEMU + ACCEL + args + ["-display", "none", "-no-reboot", "-nic", "none",
              "-qmp", f"unix:{self.mon},server,nowait"]
        if serial:
            cmd += ["-serial", f"unix:{self.ser_path},server,nowait"]
        self.p = subprocess.Popen(cmd, stdout=self.log, stderr=self.log, stdin=subprocess.DEVNULL)
        for _ in range(100):
            if os.path.exists(self.mon) and (not serial or os.path.exists(self.ser_path)):
                break
            time.sleep(0.05)
        self.q = socket.socket(socket.AF_UNIX); self.q.connect(self.mon); self.qf = self.q.makefile("rw")
        self.qf.readline(); self.cmd("qmp_capabilities")
        self.text = ""
        if serial:
            self.s = socket.socket(socket.AF_UNIX); self.s.connect(self.ser_path); self.s.settimeout(0.1)

    def cmd(self, name, **a):
        self.qf.write(json.dumps({"execute": name, "arguments": a}) + "\n"); self.qf.flush()
        while True:
            r = json.loads(self.qf.readline())
            if "return" in r or "error" in r:
                return r

    def hmp(self, line):
        return self.cmd("human-monitor-command", **{"command-line": line}).get("return")

    def pump(self):
        try:
            while True:
                d = self.s.recv(65536)
                if not d:
                    break
                self.text += d.decode("latin1").replace("\r", "")
        except socket.timeout:
            pass

    def wait(self, what, t):
        end = time.time() + t
        while time.time() < end:
            self.pump()
            if what in self.text:
                return True
        return False

    def sh(self, line, t=10):
        self.pump(); start = len(self.text)
        self.s.sendall((line + "; echo DONE-$?\n").encode())
        end = time.time() + t
        while time.time() < end:
            self.pump()
            m = re.search(r"DONE-(\d+)", self.text[start:])
            if m:
                body = self.text[start:start + m.start()]
                return int(m.group(1)), body.split("\n", 1)[-1]
        return -1, self.text[start:]

    def shot(self, path):
        self.hmp(f"screendump {path}")

    def close(self):
        self.p.terminate(); self.p.wait()


def ap(work, conf="wpa2", loss=0, trace=False):
    vm = VM("ap", ["-m", "256", "-kernel", S + "/b-linux/arch/x86/boot/bzImage", "-initrd", S + "/ap.gz",
        "-append", f"console=ttyS0 loglevel=4 ath5k.nohwcrypt=1 ap={conf}", "-device",
        f"ath5k-ar2425,mac=02:11:22:33:44:01,rxport=5501,txport=5502,loss={loss},trace={'on' if trace else 'off'}"],
        True, work)
    if not vm.wait("AP-READY", 30):
        print(vm.text[-2000:]); raise SystemExit("access point did not start")
    return vm


def kos(work, img, extra="", loss=0, trace=False, args=()):
    boot = ["-boot", "c"]
    if img:
        local = f"{work}/kos.img"
        subprocess.check_call(["cp", img, local])
        boot = ["-drive", f"file={local},if=floppy,format=raw", "-boot", "a"]
    return VM("kos", ["-m", "256", *boot, "-vga", "std",
        "-device", f"ath5k-ar2425,mac=00:15:af:12:34:56,rxport=5502,txport=5501,loss={loss},"
        f"trace={'on' if trace else 'off'}{extra}", *args], False, work)


def drvlog(vm, work):
    """Read the driver log ring straight from guest memory."""
    path = f"{work}/mem.bin"
    vm.hmp(f'pmemsave 0 0x10000000 "{path}"')
    d = open(path, "rb").read(); os.unlink(path)
    best = ""
    for m in re.finditer(rb"WIFILOG\0", d):
        total = int.from_bytes(d[m.end():m.end() + 4], "little")
        ring = d[m.end() + 4:m.end() + 4 + 8192]
        if 0 < total < 1 << 24:
            t = ring[:total] if total <= 8192 else ring[total % 8192:] + ring[:total % 8192]
            best = t.decode("latin1") if len(t) > len(best) else best
    return best


def wait_log(vm, work, what, t):
    end = time.time() + t
    while time.time() < end:
        log = drvlog(vm, work)
        if what in log:
            return log
        time.sleep(1)
    return None


def move(k, dx, dy):
    """Move the mouse in steps that KolibriOS does not speed up."""
    while dx or dy:
        x, y = max(-8, min(8, dx)), max(-8, min(8, dy))
        k.hmp(f"mouse_move {x} {y}"); time.sleep(0.03); dx -= x; dy -= y


def click(k, wait=0.5):
    k.hmp("mouse_button 1"); time.sleep(0.15); k.hmp("mouse_button 0"); time.sleep(wait)


def typ(k, text):
    for c in text:
        key = {" ": "spc", "\t": "tab", "\n": "ret", "\b": "backspace"}.get(c, "shift-" + c.lower() if c.isupper() else c)
        k.hmp("sendkey " + key + " 60"); time.sleep(0.12)


def open_wifi(k):
    """Close the debug board, open the System panel and its Wifi entry. Leaves the mouse at 163, 278 on a 1024x768 screen."""
    for _ in range(14):
        k.hmp("mouse_move 120 -120"); time.sleep(0.03)
    move(k, -18, 10); click(k, 1); move(k, -15, 145); click(k, 3)
    move(k, -691, 170); click(k, 3); move(k, -136, -52)
