#!/usr/bin/env python3
"""Turns a screenshot BMP made by `miditrak --shot` into a PNG, enlarged by whole pixels (the program's own type is a bitmap, so it stays sharp), optionally cropped first.
Standard library only.

    python3 -I tools/bmp2png.py in.bmp out.png [scale] [x y w h]

The BMP is the 24 or 32 bit kind SDL writes (bottom-up, with colour masks for the 32 bit one). x y w h is the crop in the BMP's own pixels, before the scale."""
import struct
import sys
import zlib


def read_bmp(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"BM":
        raise SystemExit("%s is not a BMP" % path)
    offset, = struct.unpack_from("<I", data, 10)
    hsize, w, h, planes, bpp, comp = struct.unpack_from("<IiiHHI", data, 14)
    if bpp not in (24, 32) or comp not in (0, 3):
        raise SystemExit("unsupported BMP: %d bit, compression %d" % (bpp, comp))
    top_down = h < 0
    h = abs(h)
    masks = (0x00FF0000, 0x0000FF00, 0x000000FF)
    if comp == 3:
        masks = struct.unpack_from("<III", data, 54)
    shifts = [(m & -m).bit_length() - 1 for m in masks]
    row = ((w * bpp // 8) + 3) // 4 * 4
    px = bytearray()
    for y in range(h):
        src = offset + (y if top_down else h - 1 - y) * row
        line = data[src:src + row]
        out = bytearray()
        if bpp == 24:
            for x in range(w):
                b, g, r = line[x * 3], line[x * 3 + 1], line[x * 3 + 2]
                out += bytes((r, g, b))
        else:
            for x in range(w):
                v, = struct.unpack_from("<I", line, x * 4)
                out += bytes(((v & masks[0]) >> shifts[0], (v & masks[1]) >> shifts[1], (v & masks[2]) >> shifts[2]))
        px += out
    return w, h, px


def write_png(path, w, h, px):
    raw = b"".join(b"\x00" + bytes(px[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main(argv):
    if len(argv) < 3:
        sys.stderr.write(__doc__)
        return 2
    scale = int(argv[3]) if len(argv) > 3 else 2
    w, h, px = read_bmp(argv[1])
    if len(argv) >= 8:
        cx, cy, cw, ch = (int(v) for v in argv[4:8])
        cx, cy = max(0, cx), max(0, cy)
        cw, ch = min(cw, w - cx), min(ch, h - cy)
        px = b"".join(bytes(px[((cy + y) * w + cx) * 3:((cy + y) * w + cx + cw) * 3]) for y in range(ch))
        w, h = cw, ch
    if scale > 1:
        rows = []
        for y in range(h):
            line = bytes(px[y * w * 3:(y + 1) * w * 3])
            big = b"".join(line[x * 3:x * 3 + 3] * scale for x in range(w))
            rows.extend([big] * scale)
        px = b"".join(rows)
        w, h = w * scale, h * scale
    write_png(argv[2], w, h, bytes(px))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
