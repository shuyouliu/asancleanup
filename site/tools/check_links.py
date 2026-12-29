# -*- coding: utf-8 -*-
"""逐条检查 catalog.json 里的官方链接是否还活着。

用法：python tools/check_links.py [--all]
默认只打印有问题的条目；--all 打印全部结果。
"""
import json
import os
import ssl
import sys
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CAT = os.path.join(ROOT, "catalog.json")

UA = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
      "(KHTML, like Gecko) Chrome/122.0 Safari/537.36")
CTX = ssl.create_default_context()
CTX.check_hostname = False
CTX.verify_mode = ssl.CERT_NONE


def probe(url, timeout=15):
    """返回 (状态, 说明)。200-399 视为可用；403/405/429 视为被拦但站点存在。"""
    for method in ("HEAD", "GET"):
        try:
            req = urllib.request.Request(url, method=method, headers={
                "User-Agent": UA,
                "Accept": "text/html,application/xhtml+xml,*/*;q=0.8",
                "Accept-Language": "zh-CN,zh;q=0.9,en;q=0.8",
            })
            with urllib.request.urlopen(req, timeout=timeout, context=CTX) as r:
                return (r.status, "ok")
        except urllib.error.HTTPError as e:
            if e.code in (403, 405, 429, 503) and method == "HEAD":
                continue
            return (e.code, "http-error")
        except urllib.error.URLError as e:
            if method == "HEAD":
                continue
            return ("UNREACHABLE", str(e.reason)[:60])
        except Exception as e:  # noqa: BLE001
            if method == "HEAD":
                continue
            return ("UNREACHABLE", type(e).__name__)
    return ("UNREACHABLE", "unreachable")


def job(item):
    url = item.get("dl") or item.get("official")
    status, info = probe(url)
    # 只有 4xx/5xx 才算真失效；连不上（DNS/连接被重置/超时）单独归为"本机未验证"
    dead = isinstance(status, int) and status >= 400 and status not in (403, 429, 503)
    blocked = isinstance(status, int) and status in (403, 429, 503)
    unverified = status == "UNREACHABLE"
    return (item["id"], item["name"], url, status, info, dead, blocked, unverified)


def main():
    with open(CAT, "r", encoding="utf-8") as f:
        cat = json.load(f)
    items = cat["items"]
    show_all = "--all" in sys.argv
    results = []
    with ThreadPoolExecutor(max_workers=12) as ex:
        for r in ex.map(job, items):
            results.append(r)

    dead = [r for r in results if r[5]]
    blocked = [r for r in results if r[6]]
    unreach = [r for r in results if r[7]]
    ok = len(results) - len(dead) - len(blocked) - len(unreach)

    print("checked %d  ok %d  blocked %d  unreachable %d  dead %d"
          % (len(results), ok, len(blocked), len(unreach), len(dead)))
    if blocked:
        print("\n-- 被拦/限流（站点多半存在，人工点开确认）")
        for i, n, u, s, info, _, _, _ in blocked:
            print("  %-16s %-26s %s %s" % (i, n, s, u))
    if unreach:
        print("\n-- 本机连不上（多为境外站点，未验证，不等于失效）")
        for i, n, u, s, info, _, _, _ in unreach:
            print("  %-16s %-26s %s" % (i, n, u))
    if dead:
        print("\n-- 真失效（4xx/5xx，要修）")
        for i, n, u, s, info, _, _, _ in dead:
            print("  %-16s %-26s %s  %s" % (i, n, s, u))
    if show_all:
        print("\n-- 全部")
        for i, n, u, s, info, _, _, _ in results:
            print("  %-16s %-26s %s" % (i, n, s))


if __name__ == "__main__":
    main()