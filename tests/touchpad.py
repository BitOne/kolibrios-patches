"""usage: touchpad.py <kolibrios source tree>
Sends made-up touchpad packets to the driver code and checks the mouse events."""
import os, shutil, struct, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
work = tempfile.mkdtemp()
failed = False


def build(source):
    """Build the patched driver code as a Linux program."""
    shutil.copytree(source + "/drivers/mouse", work + "/drivers/mouse")
    for name in ("struct.inc", "proc32.inc"):
        shutil.copy(source + "/drivers/" + name, work + "/drivers")
    with open(here + "/../patches/synaptics-touchpad.patch", "rb") as patch:
        subprocess.run(["patch", "-s", "--binary", "-p1", "-d", work], stdin=patch, check=True)
    shutil.copy(here + "/touchpad.asm", work)
    subprocess.run(["fasm", "touchpad.asm", "touchpad"], cwd=work, check=True, stdout=subprocess.DEVNULL)
    os.chmod(work + "/touchpad", 0o755)


def pkt(x, y, z, w=4, b=0):
    return bytes([0x80|(w&12)<<2|(w&2)<<1|b, (y>>8&15)<<4|x>>8&15, z,
                  0xc0|(y>>12&1)<<5|(x>>12&1)<<4|(w&1)<<2|b, x&255, y&255])
def run(packets):
    data = b"".join(struct.pack("<I", 1000+t)+p for t, p in packets)
    out = subprocess.run([work + "/touchpad"], input=data, capture_output=True, check=True).stdout
    return [(e[0]-1000,)+e[1:] for e in struct.iter_unpack("<IIiiii", out)]
def touch(t, n, x, y, dx, dy, w=4, b=0): return [(t+i*5//4, pkt(x+dx*i, y+dy*i, 60, w, b)) for i in range(n)]
def up(t, n=20): return [(t+i*5//4, pkt(0, 0, 0, 0)) for i in range(n)]
def total(e, k): return sum(x[k] for x in e)
def edges(e):
    r, o = [], 0
    for x in e:
        if x[1] != o: r.append((x[0], x[1])); o = x[1]
    return r
def check(name, ok, e):
    global failed
    failed |= not ok
    print("ok  " if ok else "FAIL", name, "" if ok else e)


build(sys.argv[1])
e = run(touch(0,40,3000,3000,30,0)+up(60))
check("right", 120<=total(e,2)<=130 and total(e,3)==0 and not edges(e), e)
e = run(touch(0,40,3000,3000,0,-30)+up(60))
check("down", -130<=total(e,3)<=-120 and total(e,2)==0, e)
e = run(touch(0,60,3000,3000,3,-2)+up(80))
check("slow move keeps small steps", 13<=total(e,2)<=20 and -13<=total(e,3)<=-7, e)
e = run(touch(0,8,3000,3000,1,1)+up(10))
check("tap", len(edges(e))==2 and edges(e)[0][1]==1 and edges(e)[1][0]-edges(e)[0][0] in (8,9,10) and total(e,2)==0, e)
e = run(touch(0,8,3000,3000,0,0)+up(10,10)+touch(23,8,3000,3000,0,0)+up(33))
check("double tap", [b for _,b in edges(e)]==[1,0,1,0], e)
e = run(touch(0,40,3000,3000,0,0)+up(50))
check("long touch is no tap", e==[], e)
e = run(touch(0,8,3000,3000,0,0)+up(10,8)+touch(20,40,3000,3000,30,0)+up(70))
check("tap and drag", [b for _,b in edges(e)]==[1,0,1,0] and total(e,2)>100, e)
e = run(touch(0,40,3000,4000,0,-50,0)+up(60))
check("two fingers down", total(e,4)==9 and total(e,2)==total(e,3)==total(e,5)==0 and not edges(e), e)
e = run(touch(0,40,3000,2000,0,50,1)+up(60))
check("three fingers up", total(e,4)==-9, e)
e = run(touch(0,40,2000,2000,50,3,0)+up(60))
check("two fingers right", total(e,5)==9 and total(e,4)==0, e)
e = run(touch(0,3,3000,4000,0,0)+touch(4,30,2500,4000,0,-50,0)+touch(45,10,3300,2500,0,-50)+up(60))
check("second finger later, first lifted", total(e,2)==total(e,3)==0 and total(e,4)>=8 and not edges(e), e)
e = run(touch(0,6,3000,3000,0,0,0)+up(8))
check("two finger tap does nothing", e==[], e)
e = run([(0,pkt(0,0,0,0,1)),(2,pkt(0,0,0,0,1)),(4,pkt(0,0,0,0,2)),(6,pkt(0,0,0,0,0))])
check("real buttons", [x[1] for x in e]==[1,2,0], e)
e = run([(0,b"\x12\x34\x56\x78\x9a\x3c")]+touch(1,40,3000,3000,30,0))
check("wrong bytes first", 120<=total(e,2)<=130, e)
shutil.rmtree(work)
sys.exit(failed)
