#!/usr/bin/env python3
"""A temporary app icon (standard library only): a System 7 style window with a few piano-roll notes above and an audio region with its waveform below (MIDI and audio), as a 1024x1024 PNG.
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
for x, y, w in [(130, 430, 220), (370, 366, 160), (550, 302, 260), (180, 238, 180), (640, 238, 130)]:
    rect(x, y, w, 40, BLACK)                                       # the notes (MIDI)
rect(80, 500, 792, 12, BLACK)                                      # the divider between the two tracks
rect(112, 540, 728, 296, WHITE)
frame(112, 540, 728, 296, 12, BLACK)                               # an audio region, drawn as a part is
rect(112, 540, 728, 44, BLACK)                                     # its name strip
rect(140, 556, 120, 12, WHITE)
mid = 710
heights = [12, 36, 70, 100, 62, 30, 86, 108, 76, 42, 20, 52, 90, 112, 82, 46, 24, 64, 96, 72, 34, 16]   # a waveform: mirrored bars round the middle line
for i, h in enumerate(heights):
    rect(136 + i * 31, mid - h, 20, 2 * h, BLACK)
rect(124, mid - 2, 704, 4, BLACK)                                  # (the centre line)

raw = b"".join(b"\x00" + b"".join(bytes(p) for p in row) for row in px)
def chunk(tag, data):
    c = struct.pack(">I", len(data)) + tag + data
    return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", N, N, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
open(sys.argv[1], "wb").write(png)
