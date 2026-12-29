# -*- coding: utf-8 -*-
"""生成 AsanCleanup 的应用图标（多尺寸 ICO）。仅构建期使用，不参与编译。"""
import os
from PIL import Image, ImageDraw, ImageFilter

S = 1024
HERE = os.path.dirname(os.path.abspath(__file__))


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def make():
    # 背景渐变
    bg = Image.new("RGB", (S, S), (0, 0, 0))
    d = ImageDraw.Draw(bg)
    top = (28, 176, 160)
    bot = (8, 69, 84)
    for y in range(S):
        d.line([(0, y), (S, y)], fill=lerp(top, bot, y / (S - 1)))

    # 圆角遮罩
    mask = Image.new("L", (S, S), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.235), fill=255)
    icon = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    icon.paste(bg, (0, 0), mask)

    # 顶部高光
    gloss = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    gd = ImageDraw.Draw(gloss)
    gd.ellipse([-S * 0.35, -S * 0.95, S * 1.35, S * 0.42], fill=(255, 255, 255, 26))
    icon = Image.alpha_composite(icon, Image.composite(gloss, Image.new("RGBA", (S, S), (0, 0, 0, 0)), mask))

    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ld = ImageDraw.Draw(layer)

    white = (247, 253, 252, 255)
    deep = (6, 58, 68, 220)

    def add(p, v, k):
        return (p[0] + v[0] * k, p[1] + v[1] * k)

    u = 0.70710678
    ax = (u, -u)      # 扫帚轴：指向手柄
    px, py = u, u  # 垂直方向

    c = (430.0, 700.0)
    HL = 132.0        # 头长的一半
    HW = 104.0        # 头宽的一半

    top = add(c, ax, HL)
    bot = add(c, ax, -HL)
    quad = [
        (top[0] + px * HW, top[1] + py * HW),
        (top[0] - px * HW, top[1] - py * HW),
        (bot[0] - px * HW, bot[1] - py * HW),
        (bot[0] + px * HW, bot[1] + py * HW),
    ]
    ld.polygon(quad, fill=white)

    # 刷毛细线：全部落在扫帚头内部
    for i in range(-2, 3):
        off = i * (HW * 0.52)
        a = add(top, (px, py), off)
        b = add(bot, (px, py), off)
        ld.line([add(a, ax, -26), add(b, ax, 26)], fill=deep, width=11)

    # 绑带（靠手柄一侧，横跨头部）
    band_a = add(add(top, ax, -58), (px, py), HW + 4)
    band_b = add(add(top, ax, -58), (px, py), -(HW + 4))
    ld.line([band_a, band_b], fill=deep, width=28)

    # 扫帚柄
    h0 = add(top, ax, 8)
    h1 = (760.0, 236.0)
    ld.line([h0, h1], fill=white, width=64)
    ld.ellipse([h1[0] - 32, h1[1] - 32, h1[0] + 32, h1[1] + 32], fill=white)

    # 星芒（四角菱形）
    def star(cx, cy, r):
        ld.polygon([(cx, cy - r), (cx + r * 0.28, cy - r * 0.28),
                    (cx + r, cy), (cx + r * 0.28, cy + r * 0.28),
                    (cx, cy + r), (cx - r * 0.28, cy + r * 0.28),
                    (cx - r, cy), (cx - r * 0.28, cy - r * 0.28)], fill=white)

    star(792, 706, 74)
    star(700, 838, 46)
    star(872, 590, 40)

    layer = layer.filter(ImageFilter.GaussianBlur(2.0))
    icon = Image.alpha_composite(icon, Image.composite(layer, Image.new("RGBA", (S, S), (0, 0, 0, 0)), mask))

    sizes = [256, 128, 96, 64, 48, 40, 32, 24, 16]
    frames = [icon.resize((s, s), Image.LANCZOS) for s in sizes]
    out = os.path.join(HERE, "app.ico")
    frames[0].save(out, format="ICO", sizes=[(s, s) for s in sizes], append_images=frames[1:])
    print("wrote", out, os.path.getsize(out), "bytes")
    icon.resize((256, 256), Image.LANCZOS).save(os.path.join(HERE, "icon-preview.png"))


if __name__ == "__main__":
    make()
