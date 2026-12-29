# -*- coding: utf-8 -*-
"""只读扫描：统计 C 盘各目录占用，输出分层报告（不删除任何文件）。"""
import os
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else "C:\\"
MIN_BYTES = int(sys.argv[2]) if len(sys.argv) > 2 else 300 * 1024 * 1024


def human(n):
    for u in ("B", "KB", "MB", "GB", "TB"):
        if n < 1024 or u == "TB":
            return (f"{n} B" if u == "B" else f"{n:.1f} {u}")
        n /= 1024.0


def walk(path):
    """返回 (总字节, 文件数, {子目录名: 子树})"""
    total = 0
    files = 0
    subs = {}
    try:
        it = os.scandir(path)
    except (PermissionError, OSError):
        return 0, 0, {}
    with it:
        for e in it:
            try:
                if e.is_dir(follow_symlinks=False):
                    node = walk(e.path)
                    subs[e.name] = node
                    total += node[0]
                    files += node[1]
                elif e.is_file(follow_symlinks=False):
                    total += e.stat(follow_symlinks=False).st_size
                    files += 1
            except (PermissionError, OSError):
                continue
    return total, files, subs


def flatten(node, prefix, out, depth):
    total, files, subs = node
    for name, child in sorted(subs.items(), key=lambda kv: -kv[1][0]):
        if child[0] < MIN_BYTES:
            continue
        out.append(f"{'  ' * depth}{name}\t{human(child[0])}\t{child[1]} files")
        if depth < 2:
            flatten(child, prefix + name, out, depth + 1)


def main():
    total, files, subs = walk(ROOT)
    lines = [f"ROOT {ROOT}\ttotal {human(total)}\t{files} files", ""]
    flatten((total, files, subs), "", lines, 1)
    text = "\n".join(lines)
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "c_usage.txt"),
              "w", encoding="utf-8") as fh:
        fh.write(text)
    print(text)


if __name__ == "__main__":
    main()