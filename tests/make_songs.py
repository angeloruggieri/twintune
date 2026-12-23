#!/usr/bin/env python3
"""Generates royalty-free test songs and degraded variants. Needs numpy and ffmpeg.
Usage: make_songs.py OUTPUT_DIR [SONGS]   SPDX-License-Identifier: MIT"""
import os, subprocess, sys, wave
from concurrent.futures import ThreadPoolExecutor
import numpy as np
SR = 44100

def tone(f, n, kind, rng):
    t = np.arange(n) / SR
    x = np.zeros(n)
    for h in range(1, 14):
        if f * h > 16000: break
        a = {0: 1 / h, 1: (h % 2) / h, 2: 1 / h ** 2}[kind]
        x += a * np.sin(2 * np.pi * f * h * t * (1 + 0.0002 * h) + rng.uniform(0, 6))
    env = np.minimum(1, t / 0.01) * np.exp(-t * rng.uniform(0.5, 4)) * np.minimum(1, (n - np.arange(n)) / 400)
    return x * env

def song(seed, secs, semis=0, tempo=1.0, arrangement=0):
    r = np.random.default_rng(seed); a = np.random.default_rng(seed * 1000 + arrangement)
    key, bpm = r.integers(0, 12), r.uniform(75, 150) * tempo
    beat = 60 / bpm; scale = [0, 2, 4, 5, 7, 9, 11] if r.random() < .5 else [0, 2, 3, 5, 7, 8, 10]
    secs /= tempo; out = np.zeros((int(secs * SR) + SR * 3, 2))
    parts = [[(int(r.integers(0, 7)), r.integers(0, 7, 8), r.random(8) < .7) for _ in range(4)] for _ in range(3)]
    form = [int(x) for x in r.integers(0, 3, 64)]
    kinds = a.integers(0, 3, 3); hz = lambda m: 440 * 2 ** ((m + semis - 69) / 12)
    def put(at, x, g, pan):
        i = int(at * SR)
        if i < len(out): x = x[:len(out) - i]; out[i:i + len(x), 0] += g * x * (1 - pan); out[i:i + len(x), 1] += g * x * pan
    bar, t = 0, 0.0
    while t < secs:
        deg, mel, on = parts[form[bar // 4 % 64]][bar % 4]
        for k in (0, 2, 4): put(t, tone(hz(48 + key + scale[(deg + k) % 7] + 12 * ((deg + k) // 7)), int(4 * beat * SR), kinds[0], a), .16, a.uniform(.3, .7))
        for b in range(4):
            put(t + b * beat, tone(hz(36 + key + scale[deg]), int(beat * SR), kinds[1], a), .3, .5)
            n = int(.12 * SR); put(t + b * beat, a.normal(0, 1, n) * np.exp(-np.arange(n) / (700 if b % 2 else 2500)), .13 if b % 2 else .05, .5)
            if b % 2 == 0: put(t + b * beat, np.sin(2 * np.pi * 55 * np.arange(n) / SR) * np.exp(-np.arange(n) / 2000), .5, .5)
        for k in range(8):
            if on[k]: put(t + k * beat / 2, tone(hz(72 + key + scale[mel[k]]), int(beat * .5 * SR), kinds[2], a), .16, .4)
        t += 4 * beat; bar += 1
    out = out[:int(secs * SR)] + a.normal(0, .002, (int(secs * SR), 2))
    return out / np.abs(out).max() * .9

def save(path, x):
    with wave.open(path, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes((np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())

def ff(src, dst, *args):
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", src, *args, dst], check=True)

# Some builds of ffmpeg only have their own Vorbis encoder.
VORBIS = ["-c:a", "libvorbis", "-q:a", "2"] if "libvorbis" in subprocess.run(["ffmpeg", "-v", "error", "-encoders"], capture_output=True, text=True).stdout \
    else ["-c:a", "vorbis", "-strict", "-2", "-b:a", "96k"]

def main(root, count):
    os.makedirs(root + "/A", exist_ok=True); os.makedirs(root + "/B", exist_ok=True)
    def one(i):
        secs = 60 + (i * 37) % 120; x = song(i + 1, secs); w = f"{root}/A/song{i:02d}.wav"; save(w, x)
        tag = ["-metadata", f"artist=Artist {chr(65 + i % 26)}{i}", "-metadata", f"title=Melody number {i * 7 + 3}", "-metadata", "album=Test"]
        v = {"flac.flac": [], "mp3_320.mp3": ["-b:a", "320k"], "mp3_128.mp3": ["-b:a", "128k"], "aac_96.m4a": ["-c:a", "aac", "-b:a", "96k"],
             "ogg.ogg": VORBIS, "opus.opus": ["-c:a", "libopus", "-b:a", "64k"],
             "quiet48k.mp3": ["-af", "volume=-9dB,aresample=48000", "-b:a", "192k"], "eq.mp3": ["-af", "bass=g=6,treble=g=-5", "-b:a", "192k"],
             "comp.mp3": ["-af", "acompressor=threshold=0.1:ratio=6:makeup=4,alimiter", "-b:a", "192k"],
             "delay.mp3": ["-af", "adelay=3517:all=1", "-b:a", "192k"], "cut.mp3": ["-ss", "7.3", "-b:a", "192k"], "wavpack.wv": []}
        keys = list(v)
        for k in ["flac.flac", *{keys[1 + (i + j * 3) % (len(keys) - 1)] for j in range(4)}]: ff(w, f"{root}/B/song{i:02d}_{k}", *v[k], *tag)
        if i % 4 == 0: save(f"{root}/B/song{i:02d}_cover.wav", song(i + 1, secs, semis=1, tempo=1.02, arrangement=5))
        if i % 4 == 1: save(f"{root}/B/song{i:02d}_live.wav", song(i + 1, secs, tempo=0.98, arrangement=9))
        if i % 4 == 2:
            ff(f"{root}/B/song{i:02d}_flac.flac", f"{root}/B/tmp{i}.mp3", "-b:a", "128k"); ff(f"{root}/B/tmp{i}.mp3", f"{root}/B/song{i:02d}_fake.flac"); os.remove(f"{root}/B/tmp{i}.mp3")
    with ThreadPoolExecutor(6) as p: list(p.map(one, range(count)))

if __name__ == "__main__": main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 40)
