#!/usr/bin/env python3
"""usage: add_icon.py sheet.png icon.png out.png

Add an icon at the end of a KolibriOS icon sheet and print its number.
Both files need 8 bits per channel, the same colour type and the same width.
"""
import struct
import sys
import zlib


def read(path):
    """Return width, height, colour type and the filtered pixel rows of a PNG file."""
    data = open(path, "rb").read()
    pos, packed = 8, b""
    while pos < len(data):
        size, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + size]
        if kind == b"IHDR":
            width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            packed += body
        pos += 12 + size
    if depth != 8 or colour not in (2, 6) or interlace:
        sys.exit(f"{path}: only plain RGB and RGBA files with 8 bits per channel are supported")
    return width, height, colour, zlib.decompress(packed)


def pack(data, strategy):
    """Compress with one of the strategies of zlib."""
    c = zlib.compressobj(9, zlib.DEFLATED, 15, 9, strategy)
    return c.compress(data) + c.flush()


def main():
    """Join the two pictures. The rows are copied as they are, so the sheet stays well compressed."""
    sheet, icon, out = sys.argv[1:4]
    width, height, colour, rows = read(sheet)
    *shape, more = read(icon)
    if shape != [width, width, colour]:
        sys.exit(f"{icon}: must be {width}x{width} with the same colour type as the sheet")
    if more[0] > 1:
        sys.exit(f"{icon}: the first row must not use the row above it, save it without PNG filters")
    head = struct.pack(">IIBBBBB", width, height + width, 8, colour, 0, 0, 0)
    body = min((pack(rows + more, s) for s in range(4)), key=len)
    with open(out, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        for kind, data in ((b"IHDR", head), (b"IDAT", body), (b"IEND", b"")):
            f.write(struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data)))
    print(height // width)


main()
