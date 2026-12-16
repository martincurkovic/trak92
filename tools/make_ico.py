#!/usr/bin/env python3
"""Packs PNG files of different sizes into one Windows .ico (each PNG is embedded as it is: Windows Vista and later read that).
Usage: tools/make_ico.py out.ico a16.png a32.png ... (each a square PNG, at most 256). assets/windows/trak92.ico was made from the 1024-pixel icon
(tools/gen_icon.py) scaled to 16, 24, 32, 48, 64, 128 and 256 with `sips -z`; it is kept in the repository, so this is only for making it again."""
import struct
import sys

out, frames = sys.argv[1], []
for path in sys.argv[2:]:
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path + " is not a PNG"
    w, h = struct.unpack(">II", data[16:24])
    assert w == h and w <= 256, path + " is not square and at most 256 pixels"
    frames.append((w, data))
head = struct.pack("<HHH", 0, 1, len(frames))
offset = 6 + 16 * len(frames)
entries, blobs = b"", b""
for w, data in frames:
    entries += struct.pack("<BBBBHHII", w % 256, w % 256, 0, 0, 1, 32, len(data), offset)
    offset += len(data)
    blobs += data
open(out, "wb").write(head + entries + blobs)
