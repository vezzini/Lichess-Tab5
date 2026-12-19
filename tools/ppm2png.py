#!/usr/bin/env python3
"""Convert the simulator's binary PPM screenshot (SIM_SCREENSHOT) to PNG. Needs pypng."""
import sys
import png

src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
magic, size, maxval, pixels = data.split(b"\n", 3)
assert magic == b"P6" and maxval == b"255", "expected a binary 8-bit PPM"
w, h = map(int, size.split())
with open(dst, "wb") as f:
    png.Writer(w, h, greyscale=False).write_array(f, pixels)
