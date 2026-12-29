# -*- coding: utf-8 -*-
"""生成 1080x1440 竖版推广封面：真实截图 + 系统字体逐字排版（不走生图，保证中文不出错）。"""
import os

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "docs", "promo", "cover-1080x1440.png")
SHOT = os.path.join(ROOT, "docs", "promo", "01-startup.png")

W, H = 1080, 1440
BG = (9, 13, 16)
BG2 = (16, 23, 27)
FG = (236, 242, 244)
FG2 = (146, 160, 166)
ACC = (43, 211, 176)
LINE = (34, 44, 50)

BOLD = r"C:\Windows\Fonts\msyhbd.ttc"
REG = r"C:\Windows\Fonts\msyh.ttc"


def f(path, size):
    return ImageFont.truetype(path, size)


def vgrad(size, top, bottom):
    im = Image.new("RGB", size, top)
    d = ImageDraw.Draw(im)
    for y in range(size[1]):
        t = y / max(1, size[1] - 1)
        d.line([(0, y), (size[0], y)],
               fill=(int(top[0] + (bottom[0] - top[0]) * t),
                     int(top[1] + (bottom[1] - top[1]) * t),
                     int(top[2] + (bottom[2] - top[2]) * t)))
    return im


def rounded(im, radius):
    mask = Image.new("L", im.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, im.size[0] - 1, im.size[1] - 1],
                                           radius=radius, fill=255)
    out = im.convert("RGBA")
    out.putalpha(mask)
    return out


def shadow(im, blur=26, offset=(0, 14), color=(0, 0, 0, 200)):
    pad = blur * 2
    canvas = Image.new("RGBA", (im.size[0] + pad * 2, im.size[1] + pad * 2), (0, 0, 0, 0))
    sil = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    sil.paste(Image.new("RGBA", im.size, color), (pad + offset[0], pad + offset[1]), im)
    canvas = sil.filter(ImageFilter.GaussianBlur(blur))
    canvas.alpha_composite(im, (pad, pad))
    return canvas, pad


def main():
    img = vgrad((W, H), BG, BG2).convert("RGBA")

    # 顶部一抹极淡的品牌光
    g = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    gd = ImageDraw.Draw(g)
    for i in range(520, 0, -8):
        a = int(26 * (1 - i / 520) ** 2)
        gd.ellipse([W - 120 - i, -260 - i, W - 120 + i, -260 + i], fill=ACC + (a,))
    img = Image.alpha_composite(img, g)

    d = ImageDraw.Draw(img)
    M = 84  # 左右边距

    # 顶部标签
    tag_f = f(BOLD, 28)
    tag = "开源  ·  单文件 451 KB  ·  不联网"
    tw = d.textlength(tag, font=tag_f)
    d.rounded_rectangle([M, 72, M + tw + 48, 72 + 58], radius=29,
                        outline=(43, 211, 176, 120), width=2)
    d.text((M + 24, 72 + 13), tag, font=tag_f, fill=ACC)

    # 主标题
    t1 = f(BOLD, 84)
    d.text((M, 162), "C 盘红了", font=t1, fill=FG)
    d.text((M, 252), "开机变慢？", font=t1, fill=FG)

    # 副标题
    t2 = f(BOLD, 48)
    d.text((M, 364), "先别装“清理大师”", font=t2, fill=ACC)

    t3 = f(REG, 31)
    d.text((M, 438), "自己写了个 451 KB 的小工具，只做三件事：", font=t3, fill=FG2)

    # 三条要点
    items = [
        ("28 条自启", "每条都写明是干什么的、能不能移"),
        ("223 GB 空间", "方块图摊开，谁最占地一眼看到"),
        ("1016 组重复", "整台电脑一起比，实测可释放 12.9 GB"),
    ]
    y = 500
    num_f = f(BOLD, 38)
    txt_f = f(REG, 30)
    for head, sub in items:
        d.rounded_rectangle([M, y + 10, M + 10, y + 48], radius=5, fill=ACC)
        d.text((M + 32, y + 2), head, font=num_f, fill=FG)
        d.text((M + 32 + d.textlength(head, font=num_f) + 22, y + 12), sub,
               font=txt_f, fill=FG2)
        y += 68

    # 截图卡片
    shot = Image.open(SHOT).convert("RGB")
    cw = W - M * 2
    ch = round(shot.size[1] * cw / shot.size[0])
    shot = shot.resize((cw, ch), Image.LANCZOS)
    card = rounded(shot, 16)
    border = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    ImageDraw.Draw(border).rounded_rectangle([0, 0, cw - 1, ch - 1], radius=16,
                                             outline=LINE, width=2)
    card = Image.alpha_composite(card, border)

    sh, pad = shadow(card, blur=24, offset=(0, 14), color=(0, 0, 0, 200))
    cy = 722
    img.alpha_composite(sh, (M - pad, cy - pad))
    card_bottom = cy + ch

    # 底部
    d = ImageDraw.Draw(img)
    fy = card_bottom + 26
    d.line([(M, fy), (W - M, fy)], fill=LINE, width=2)

    meta_f = f(REG, 25)
    meta = "Win10/11 x64  ·  零第三方库  ·  删除进回收站  ·  MIT"
    d.text((M, fy + 22), meta, font=meta_f, fill=FG2)

    name_f = f(BOLD, 38)
    d.text((M, fy + 66), "阿三清理", font=name_f, fill=FG)
    d.text((M + d.textlength("阿三清理", font=name_f) + 16, fy + 74), "AsanCleanup",
           font=f(REG, 26), fill=FG2)

    repo_f = f(REG, 25)
    repo = "github.com/shuyouliu/asancleanup"
    d.text((W - M - d.textlength(repo, font=repo_f), fy + 78), repo,
           font=repo_f, fill=ACC)

    img.convert("RGB").save(OUT, quality=95)
    print("saved", OUT, img.size, os.path.getsize(OUT) // 1024, "KB", "bottom", fy + 110)


if __name__ == "__main__":
    main()