#!/usr/bin/env python3
"""Precision / recall on the songs made by make_songs.py. Usage: evaluate.py TWINTUNE SONGS CACHE [--strict]
SPDX-License-Identifier: MIT"""
import json, re, subprocess, sys
from collections import defaultdict
from itertools import combinations
exe, root, cache = sys.argv[1:4]
def scan(*a): return json.loads(subprocess.run([exe, "scan", "--json", "--quiet", "--cache", cache, *a, root], capture_output=True, text=True, check=True).stdout)
song = lambda p: re.search(r"song(\d+)", p).group(1)
kind = lambda p: (re.search(r"song\d+_([a-z0-9_]+)\.", p) or [0, "wav"])[1]
files = [t["path"] for t in json.loads(subprocess.run([exe, "analyse", "--json", "--quiet", "--cache", cache, root], capture_output=True, text=True, check=True).stdout)]
other = {"cover", "live"}
truth = {frozenset(p) for p in combinations(files, 2) if song(p[0]) == song(p[1])}
strict = {p for p in truth if not any(kind(x) in other for x in p)}
q = lambda v, f: sorted(v)[int(f * (len(v) - 1))] if v else float("nan")
ok = True
for m, args, thr in (("precise", ["--precise", "0", "--content", "off"], 65), ("content", ["--content", "0", "--precise", "off"], 85)):
    got = {}
    for g in scan(*args, "--duration", "off"):
        for x in g["matches"]: got[frozenset((g["reference"]["path"], x["track"]["path"]))] = x[m]
    by = defaultdict(list)
    for p in truth: by[next((kind(x) for x in p if kind(x) in other), "same")].append(got.get(p, 0))
    for p in strict:
        for x in p: by["  " + kind(x)].append(got.get(p, 0))
    diff = [v for p, v in got.items() if p not in truth]
    print(f"== {m}: {len(got)} candidate pairs")
    for k in sorted(by, key=lambda k: (k[0] == " ", k)): v = by[k]; print(f"  {k:14s} n={len(v):4d} min {min(v):5.1f}  p5 {q(v,.05):5.1f}  median {q(v,.5):5.1f}  max {max(v):5.1f}")
    print(f"  different      n={len(diff):4d} p95 {q(diff,.95):5.1f}  max {max(diff or [0]):5.1f}")
    fp = [p for p, v in got.items() if v >= thr and p not in truth]; rec = sum(got.get(p, 0) >= thr for p in strict) / len(strict)
    print(f"  at {thr}%: recall {rec:.3f}, false positives {len(fp)}"); ok &= not fp and rec > .97
sys.exit(0 if ok or "--strict" not in sys.argv else 1)
