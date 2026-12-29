# -*- coding: utf-8 -*-
"""把 catalog.json 内联进 index.html，生成可以离线双击打开的单文件版 offline.html。"""
import json
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, "index.html")
CAT = os.path.join(ROOT, "catalog.json")
OUT = os.path.join(ROOT, "offline.html")

NEEDLE = "const INLINE_CATALOG = null;"


def main():
    with open(CAT, "r", encoding="utf-8") as f:
        cat = json.load(f)
    cat["meta"]["built"] = time.strftime("%Y-%m-%d %H:%M")
    payload = json.dumps(cat, ensure_ascii=False, separators=(",", ":"))
    payload = payload.replace("</", "<\\/")

    with open(SRC, "r", encoding="utf-8") as f:
        html = f.read()
    if NEEDLE not in html:
        raise SystemExit("index.html 里找不到占位符：" + NEEDLE)

    out = html.replace(NEEDLE, "const INLINE_CATALOG = " + payload + ";")
    out = out.replace("<title>阿三软件源 · 常用软件官方下载索引</title>",
                      "<title>阿三软件源 · 离线版</title>")
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(out)

    print("built", OUT)
    print("items", len(cat["items"]), "size", os.path.getsize(OUT) // 1024, "KB")


if __name__ == "__main__":
    main()