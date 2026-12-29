# -*- coding: utf-8 -*-
"""把录到的帧拼成推广素材：缩放后的 PNG + 动态 GIF。"""
import os
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
FR = os.path.join(HERE, "frames")
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "docs", "promo")

W = 1320


def load(name):
    p = name if os.path.isabs(name) else os.path.join(FR, name)
    im = Image.open(p).convert("RGB")
    h = round(im.height * W / im.width)
    return im.resize((W, h), Image.LANCZOS)


def gif(sources, out, durs, colors=96, width=None):
    w = width or W
    frames = []
    for s in sources:
        im = load(s)
        if im.width != w:
            im = im.resize((w, round(im.height * w / im.width)), Image.LANCZOS)
        frames.append(im)
    pal = [f.quantize(colors=colors, method=Image.MEDIANCUT, dither=Image.FLOYDSTEINBERG)
           for f in frames]
    path = os.path.join(OUT, out)
    pal[0].save(path, save_all=True, append_images=pal[1:], duration=durs,
                loop=0, optimize=True, disposal=1)
    print(out, os.path.getsize(path) // 1024, "KB", len(frames), "frames", frames[0].size)


def png(src, out):
    im = load(src)
    path = os.path.join(OUT, out)
    im.save(path, optimize=True)
    print(out, os.path.getsize(path) // 1024, "KB", im.size)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    png("s_a3.png", "01-startup.png")
    png("s_pick.png", "02-startup-pick.png")
    png(os.path.join(HERE, "shot_disk_final.png"), "03-disk.png")
    png(os.path.join(HERE, "shot_v11.png"), "04-dupe.png")
    png("s_a1.png", "05-startup-detail.png")
    gif(["s_a0.png", "s_a1.png", "s_a2.png", "s_a3.png", "s_a4.png",
         "s_a5.png", "s_pick.png", "s_rest.png"],
        "startup.gif", [1300] * 8)
    gif(["d0.png", "d1.png", os.path.join(HERE, "shot_disk_final.png")],
        "disk.gif", [1400, 1400, 3000])