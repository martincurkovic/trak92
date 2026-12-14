#!/usr/bin/env python3
"""A temporary app icon (standard library only): a System 7 style window with a few piano-roll notes, as a 1024x1024 PNG.
Usage: gen_icon.py out.png. Replace it with a real icon later: tools/make_app.sh uses build/icon.png if tools/icon.png exists."""
import struct, sys, zlib

N = 1024
FACE, BLACK, WHITE = (170, 170, 170), (0, 0, 0), (255, 255, 255)
px = [[FACE] * N for _ in range(N)]

def rect(x, y, w, h, c):
    for yy in range(max(0, y), min(N, y + h)):
        row = px[yy]
        for xx in range(max(0, x), min(N, x + w)):
            row[xx] = c

def frame(x, y, w, h, t, c):
    rect(x, y, w, t, c); rect(x, y + h - t, w, t, c); rect(x, y, t, h, c); rect(x + w - t, y, t, h, c)

for yy in range(N):
    for xx in range(N):
        px[yy][xx] = WHITE
rect(100, 100, 824, 824, BLACK)                                    # the drop shadow
rect(64, 64, 824, 824, WHITE)
frame(64, 64, 824, 824, 16, BLACK)                                 # the window
for i in range(8):                                                 # its title bar: horizontal stripes
    rect(96, 92 + i * 10, 760, 4, BLACK)
rect(80, 172, 792, 12, BLACK)
for g in range(240, 860, 130):                                     # a bar grid, dotted
    for y in range(200, 860, 24):
        rect(g, y, 4, 8, FACE)
for x, y, w in [(130, 700, 220), (370, 620, 160), (550, 540, 260), (180, 440, 180), (400, 360, 220), (640, 280, 160)]:
    rect(x, y, w, 44, BLACK)                                       # the notes

raw = b"".join(b"\x00" + b"".join(bytes(p) for p in row) for row in px)
def chunk(tag, data):
    c = struct.pack(">I", len(data)) + tag + data
    return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", N, N, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
open(sys.argv[1], "wb").write(png)
