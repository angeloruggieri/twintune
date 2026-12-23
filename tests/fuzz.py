#!/usr/bin/env python3
"""Corrupts audio files in many ways; run a sanitizer build of the CLI on the result.
Usage: fuzz.py SOURCE_DIR OUTPUT_DIR COUNT   SPDX-License-Identifier: MIT"""
import os, random, sys
src, dst, n = sys.argv[1], sys.argv[2], int(sys.argv[3]); r = random.Random(7); os.makedirs(dst, exist_ok=True)
files = [os.path.join(src, f) for f in sorted(os.listdir(src))]
for i in range(n):
    f = files[i % len(files)]; b = bytearray(open(f, "rb").read()); m = i // len(files) % 4
    if m == 0: b = b[:r.randrange(1, len(b))]
    else:
        zone = min(len(b), 600 if m == 1 else len(b))
        for _ in range(r.choice([1, 4, 30])):
            at = r.randrange(zone) if m != 3 else len(b) - 1 - r.randrange(min(len(b), 300))
            b[at] = r.choice([0, 255, 127, 128, r.randrange(256)])
    open(os.path.join(dst, f"{i:04d}{os.path.splitext(f)[1]}"), "wb").write(b)
