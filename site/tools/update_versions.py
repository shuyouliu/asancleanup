# -*- coding: utf-8 -*-
"""每天跑一次：把 catalog.json 里能自动查到的软件最新版本写回数据源。

- GitHub 托管的项目：读 releases/latest 的 tag 与发布时间
- 其他软件：保留人工维护的 ver 字段，不瞎猜
- 不下载、不安装任何东西，只更新"最新版本号"这两个字段

用法：
    python tools/update_versions.py           # 正常执行
    python tools/update_versions.py --dry     # 只打印，不写文件

环境变量 GITHUB_TOKEN 存在时会带上（Actions 里自动有，可提高配额）。
"""
import json
import os
import re
import ssl
import sys
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CAT = os.path.join(ROOT, "catalog.json")

UA = "asan-software-index/1.0 (+https://github.com/shuyouliu/asancleanup)"
TOKEN = os.environ.get("GITHUB_TOKEN", "").strip()
CTX = ssl.create_default_context()
CTX.check_hostname = False
CTX.verify_mode = ssl.CERT_NONE

GH_RE = re.compile(r"https?://github\.com/([A-Za-z0-9_.-]+)/([A-Za-z0-9_.-]+)")


def gh_api(url, timeout=15):
    headers = {"User-Agent": UA, "Accept": "application/vnd.github+json"}
    if TOKEN:
        headers["Authorization"] = "Bearer " + TOKEN
    req = urllib.request.Request(url, headers=headers)
    with urllib.request.urlopen(req, timeout=timeout, context=CTX) as r:
        return json.loads(r.read().decode("utf-8"))


def clean_ver(tag):
    v = (tag or "").strip()
    v = re.sub(r"^[vV]", "", v)
    return v


def lookup(item):
    """返回 (id, name, ver, date, state)。state: ok / same / skip / error"""
    url = item.get("dl") or item.get("official") or ""
    m = GH_RE.search(url) or GH_RE.search(item.get("official") or "")
    if not m:
        return (item["id"], item["name"], None, None, "skip")
    owner, repo = m.group(1), m.group(2)
    repo = repo.replace(".git", "")
    api = "https://api.github.com/repos/%s/%s/releases/latest" % (owner, repo)
    try:
        data = gh_api(api)
    except urllib.error.HTTPError as e:
        return (item["id"], item["name"], None, None, "http%d" % e.code)
    except Exception:  # noqa: BLE001
        return (item["id"], item["name"], None, None, "error")
    ver = clean_ver(data.get("tag_name"))
    if not ver:
        return (item["id"], item["name"], None, None, "error")
    date = (data.get("published_at") or "")[:10]
    old = item.get("ver")
    return (item["id"], item["name"], ver, date, "same" if old == ver else "ok")


def dump(cat, p):
    lines = ["{", '  "meta": ' + json.dumps(cat["meta"], ensure_ascii=False) + ',', '  "items": [']
    items = cat["items"]
    for i, it in enumerate(items):
        lines.append("    " + json.dumps(it, ensure_ascii=False) + ("," if i < len(items) - 1 else ""))
    lines += ["  ]", "}"]
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def main():
    dry = "--dry" in sys.argv
    with open(CAT, "r", encoding="utf-8") as f:
        cat = json.load(f)
    items = cat["items"]
    today = time.strftime("%Y-%m-%d")

    results = []
    with ThreadPoolExecutor(max_workers=8) as ex:
        for r in ex.map(lookup, items):
            results.append(r)

    by_id = {it["id"]: it for it in items}
    changed = []
    for iid, name, ver, date, state in results:
        if state == "ok" and ver:
            it = by_id[iid]
            old = it.get("ver")
            it["ver"] = ver
            it["ver_date"] = date
            changed.append((name, old, ver))

    skipped = [r for r in results if r[4] == "skip"]
    failed = [r for r in results if r[4] not in ("ok", "same", "skip")]

    cat["meta"]["checked"] = today
    if changed:
        cat["meta"]["updated"] = today

    print("date %s  total %d  auto %d  changed %d  manual %d  failed %d"
          % (today, len(items), len(items) - len(skipped), len(changed), len(skipped), len(failed)))
    for name, old, new in changed:
        print("  update  %-28s %s -> %s" % (name, old or "-", new))
    if failed:
        for iid, name, _, _, state in failed:
            print("  fail    %-28s %s" % (name, state))

    if dry:
        print("dry run, 未写文件")
        return
    dump(cat, CAT)
    print("written", CAT)


if __name__ == "__main__":
    main()