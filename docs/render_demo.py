#!/usr/bin/env python3
"""Render docs/demo.gif from the real nochange output. Needs Pillow and ffmpeg.
usage: docs/render_demo.py <path-to-nochange-binary>   (run from the repo root)"""
import subprocess, sys, tempfile, os
from PIL import Image, ImageDraw, ImageFont

BIN = sys.argv[1]
CMD = "nochange --before examples/before --after examples/after"
out = subprocess.run([BIN, "--before", "examples/before", "--after", "examples/after"],
                     capture_output=True, text=True).stdout.rstrip("\n").split("\n")
FONT = ImageFont.truetype("/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf", 18) \
    if os.path.exists("/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf") else \
    ImageFont.truetype("/usr/share/fonts/TTF/JetBrainsMono-ExtraBold.ttf", 18)
LH, PAD = 25, 20
W = 1280
H = PAD * 2 + LH * (len(out) + 2)
BG, FG, DIM = (22, 24, 30), (214, 218, 226), (120, 126, 140)
RED, GRN, YEL, CYN = (255, 110, 110), (120, 220, 130), (240, 200, 100), (110, 190, 240)

def color(line):
    s = line.lstrip()
    if line.startswith("  -"): return RED
    if line.startswith("  +"): return GRN
    if s == "...": return DIM
    if line.startswith(("changed", "added", "removed")): return YEL
    if line.startswith(("Comparing", "identical", "system-header")): return DIM
    if line.startswith("Summary"): return CYN
    return FG

def frame(typed, shown):
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    d.text((PAD, PAD), "$ " + typed, font=FONT, fill=FG)
    for i, l in enumerate(out[:shown]):
        d.text((PAD, PAD + LH * (i + 2)), l, font=FONT, fill=color(l))
    return im

tmp = tempfile.mkdtemp()
frames = []  # (image, seconds)
for n in range(0, len(CMD) + 1, 3):
    frames.append((frame(CMD[:n], 0), 0.04))
frames.append((frame(CMD, 0), 0.5))
for k in range(1, len(out) + 1):
    frames.append((frame(CMD, k), 0.09))
frames.append((frame(CMD, len(out)), 4.0))
lst = []
for i, (im, t) in enumerate(frames):
    p = f"{tmp}/f{i:04d}.png"; im.save(p)
    lst += [f"file '{p}'", f"duration {t}"]
lst.append(f"file '{tmp}/f{len(frames)-1:04d}.png'")
open(f"{tmp}/list.txt", "w").write("\n".join(lst))
subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "concat", "-safe", "0", "-i", f"{tmp}/list.txt",
                "-vf", "split[a][b];[a]palettegen=max_colors=32[p];[b][p]paletteuse", "-loop", "0", "docs/demo.gif"], check=True)
print("wrote docs/demo.gif")
