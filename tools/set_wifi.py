#!/usr/bin/env python3
"""Write a wifi network name and password into a KolibriOS floppy image (FAT12), without extra tools.

usage: set_wifi.py dist/kolibri.img
"""
import getpass
import struct
import sys


class Fat12:
    """Just enough FAT12 to replace one file in a subdirectory."""

    def __init__(self, path):
        self.path = path
        self.d = bytearray(open(path, "rb").read())
        self.bps, self.spc, res, nfat, self.nroot, total = struct.unpack_from("<HBHBHH", self.d, 11)
        self.fatsz = struct.unpack_from("<H", self.d, 22)[0]
        if self.bps != 512 or not self.fatsz or total * 512 > len(self.d):
            raise SystemExit("this does not look like a KolibriOS floppy image")
        self.fats = [(res + i * self.fatsz) * 512 for i in range(nfat)]
        self.root = (res + nfat * self.fatsz) * 512
        self.data = self.root + self.nroot * 32
        self.csize = self.spc * 512
        self.count = (total * 512 - self.data) // self.csize + 2

    def get(self, n):
        v = struct.unpack_from("<H", self.d, self.fats[0] + n * 3 // 2)[0]
        return v >> 4 if n & 1 else v & 0xFFF

    def set(self, n, value):
        for f in self.fats:
            at = f + n * 3 // 2
            v = struct.unpack_from("<H", self.d, at)[0]
            v = (v & 0xF) | value << 4 if n & 1 else (v & 0xF000) | value
            struct.pack_into("<H", self.d, at, v)

    def chain(self, n):
        while 2 <= n < 0xFF0:
            yield n
            n = self.get(n)

    def where(self, n):
        return self.data + (n - 2) * self.csize

    def entries(self, first):
        """Offsets of all directory entries; first is None for the root directory."""
        blocks = [(self.root, self.nroot * 32)] if first is None else [(self.where(c), self.csize) for c in self.chain(first)]
        return [at + i for at, size in blocks for i in range(0, size, 32)]

    def find(self, first, name):
        for e in self.entries(first):
            if self.d[e] == 0:
                return None
            if self.d[e] != 0xE5 and self.d[e + 11] & 0x3F != 0x0F and self.d[e:e + 11] == name:
                return e
        return None

    def write(self, folder, name, content):
        f = self.find(None, folder)
        if f is None:
            raise SystemExit("the image has no SETTINGS folder")
        first = struct.unpack_from("<H", self.d, f + 26)[0]
        e = self.find(first, name)
        if e is not None:
            for c in list(self.chain(struct.unpack_from("<H", self.d, e + 26)[0])):
                self.set(c, 0)
        else:
            e = next((x for x in self.entries(first) if self.d[x] in (0, 0xE5)), None)
        free = next((c for c in range(2, self.count) if self.get(c) == 0), None)
        if e is None or free is None or len(content) > self.csize:
            raise SystemExit("there is no room left in the image")
        self.set(free, 0xFFF)
        at = self.where(free)
        self.d[at:at + self.csize] = content.ljust(self.csize, b"\0")
        self.d[e:e + 32] = name + b"\x20" + bytes(14) + struct.pack("<HI", free, len(content))
        open(self.path, "wb").write(self.d)


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    image = Fat12(sys.argv[1])
    ssid = input("Network name: ")
    password = getpass.getpass("Password (empty for an open network): ")
    if not 1 <= len(ssid.encode()) <= 32:
        raise SystemExit("a network name has 1 to 32 characters")
    if password and not 8 <= len(password) <= 63:
        raise SystemExit("a password has 8 to 63 characters")
    text = f"[wifi]\r\nssid={ssid}\r\npassword={password}\r\n"
    image.write(b"SETTINGS   ", b"WIFI    INI", text.encode())
    print("Saved in", sys.argv[1])


main()
