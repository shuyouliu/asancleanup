# -*- coding: utf-8 -*-
"""只验「又回来了」这一列渲染会不会被截断。

临时往 journal.tsv 写一条 aTrustService（真实存在的服务项）的移出记录，
拍完立刻删掉 —— 不能留假记录，否则第二天判断复发时就错账了。
"""
import ctypes
import ctypes.wintypes as wt
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shot  # noqa: E402

user32 = ctypes.windll.user32
try:
    user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
except Exception:
    pass

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "win32", "bin")
EXE = os.path.join(BIN, "AsanCleanup.exe")
INI = os.path.join(BIN, "AsanCleanup.ini")
DATA = os.path.join(BIN, "data")
JOURNAL = os.path.join(DATA, "journal.tsv")
OUT = os.path.join(ROOT, "dist", "smoke")
WM_CLOSE = 0x0010


def set_client(h, w, hgt):
    wr, cr = wt.RECT(), wt.RECT()
    user32.GetWindowRect(h, ctypes.byref(wr))
    user32.GetClientRect(h, ctypes.byref(cr))
    dw = (wr.right - wr.left) - cr.right
    dh = (wr.bottom - wr.top) - cr.bottom
    user32.SetWindowPos(h, 0, wr.left, wr.top, w + dw, hgt + dh, 0x0004 | 0x0010)
    time.sleep(0.8)


def main():
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(DATA, exist_ok=True)
    backup = os.path.join(OUT, "ini.backup2.txt")
    if os.path.exists(INI):
        shutil.copyfile(INI, backup)
    had = os.path.exists(JOURNAL)
    saved = None
    if had:
        saved = JOURNAL + ".real.bak"
        shutil.copyfile(JOURNAL, saved)

    with open(INI, "w", encoding="utf-8") as f:
        f.write("page=0 theme=0 x=40 y=40 w=2276 h=1280 maximized=0 showServices=1 "
                "startupFilter=0 diskRoot=C:\\ dupRoot=C:\\ dupMinMB=10 dupType=0 "
                "dupScope=0 dupSkipSys=1\n")

    rows = [
        "2026-12-28 20:01:10\t移出\t服务\taTrustService\tC:\\Program Files (x86)\\Sangfor\\aTrust\\aTrustAgent\\aTrustService.exe\t1\t",
        "2026-12-29 09:22:31\t移出\t服务\taTrustService\tC:\\Program Files (x86)\\Sangfor\\aTrust\\aTrustAgent\\aTrustService.exe\t1\t",
        "2026-12-29 21:14:05\t移出\t服务\taTrustService\tC:\\Program Files (x86)\\Sangfor\\aTrust\\aTrustAgent\\aTrustService.exe\t1\t",
    ]
    with open(JOURNAL, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(rows) + "\n")

    proc = subprocess.Popen([EXE], cwd=BIN)
    time.sleep(4.0)
    h = shot.find_window()
    if not h:
        proc.terminate()
        raise SystemExit("window not found")
    set_client(h, 2276, 1280)
    time.sleep(1.5)
    print("shot:", shot.capture(h, os.path.join(OUT, "recur.png"), "client"), flush=True)

    user32.PostMessageW(h, WM_CLOSE, 0, 0)
    time.sleep(1.2)
    try:
        proc.wait(timeout=6)
    except Exception:
        proc.terminate()

    os.remove(JOURNAL)
    if saved and os.path.exists(saved):
        shutil.copyfile(saved, JOURNAL)
        os.remove(saved)
    if os.path.exists(backup):
        shutil.copyfile(backup, INI)
    print("journal restored, had=%s" % had, flush=True)


if __name__ == "__main__":
    main()
