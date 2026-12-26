#!/usr/bin/env python3
"""Runs the installed app on a folder of songs: it must draw its window, analyse every song and stay the
only one open. Saves a picture of the screen. Needs Pillow.
Usage: run-app.py APP SONGS PICTURE.png   SPDX-License-Identifier: MIT"""
import os, sqlite3, subprocess, sys, tempfile, time
from PIL import ImageGrab

EXTENSIONS = (".mp3", ".flac", ".m4a", ".wv", ".ogg", ".opus", ".wav")

def until(what, seconds, test):
    end = time.time() + seconds
    while time.time() < end:
        if test(): return
        time.sleep(1)
    raise SystemExit(f"FAILED: {what}")

def main(app, songs, picture):
    data = tempfile.mkdtemp(prefix="twintune-app-")
    total = sum(f.endswith(EXTENSIONS) for _, _, files in os.walk(songs) for f in files)
    command = [app, "--data", data, "--demo", os.path.abspath(songs)]
    first = subprocess.Popen(command)

    def analysed():
        if first.poll() is not None: raise SystemExit(f"FAILED: the app closed with code {first.returncode}")
        try:
            db = sqlite3.connect(os.path.join(data, "cache.db"), timeout=5)
            try: return db.execute("SELECT count(*) FROM files").fetchone()[0] >= total
            finally: db.close()
        except sqlite3.Error: return False
    until(f"{total} songs analysed", 180, analysed)
    print(f"{total} songs analysed")
    time.sleep(5)

    # Opened again, it leaves the place to the first one, which then answers the request.
    second = subprocess.Popen(command)
    until("a second app must close by itself", 20, lambda: second.poll() is not None)
    until("the first app must notice the second", 10, lambda: not os.path.exists(os.path.join(data, "show")))
    if first.poll() is not None: raise SystemExit("FAILED: the first app closed")
    print("only one app stays open")

    time.sleep(3)
    image = ImageGrab.grab().convert("RGB")
    image.save(picture)
    colours = len(image.getcolors(1 << 24))
    print(f"{image.size[0]}x{image.size[1]}, {colours} colours")
    first.terminate()
    first.wait(20)
    if colours < 200: raise SystemExit("FAILED: the window looks empty")

main(*sys.argv[1:])
