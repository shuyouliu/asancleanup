# -*- coding: utf-8 -*-
"""v1.1.1 自测：截「操作记录」页与「启动项」页，确认第 4 项侧栏布局没打架。

journal.tsv 用临时假数据（名字故意取得匹配不到任何真启动项，避免污染真实诊断），
拍完就删掉。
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

WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_CLOSE = 0x0200, 0x0201, 0x0202, 0x0010


def lp(x, y):
    return (int(y) << 16) | (int(x) & 0xFFFF)


def click(h, x, y, wait=0.6):
    user32.SendMessageW(h, WM_MOUSEMOVE, 0, lp(x, y))
    time.sleep(0.08)
    user32.SendMessageW(h, WM_LBUTTONDOWN, 1, lp(x, y))
    time.sleep(0.06)
    user32.SendMessageW(h, WM_LBUTTONUP, 0, lp(x, y))
    time.sleep(wait)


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
    backup = os.path.join(OUT, "ini.backup.txt")
    if os.path.exists(INI):
        shutil.copyfile(INI, backup)
    had_journal = os.path.exists(JOURNAL)

    with open(INI, "w", encoding="utf-8") as f:
        f.write("page=3 theme=0 x=40 y=40 w=1700 h=960 maximized=0 showServices=1 "
                "startupFilter=0 diskRoot=C:\\ dupRoot=C:\\ dupMinMB=10 dupType=0 "
                "dupScope=0 dupSkipSys=1\n")

    if not had_journal:
        lines = [
            "2026-12-29 21:14:02\t移出\t计划任务\t__demo_task__\tserver_admin.exe -autorun\t1\t",
            "2026-12-29 21:14:05\t移出\t服务\t__demo_svc__\tserver_runtime.exe -service\t0\t需要管理员权限才能修改服务：__demo_svc__",
            "2026-12-29 21:16:40\t恢复\t注册表\t__demo_run__\tC:\\demo\\x.exe\t1\t",
        ]
        with open(JOURNAL, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")

    proc = subprocess.Popen([EXE], cwd=BIN)
    time.sleep(4.0)
    h = shot.find_window()
    if not h:
        proc.terminate()
        raise SystemExit("window not found")

    set_client(h, 2276, 1280)
    scale = user32.GetDpiForWindow(h) / 96.0 if hasattr(user32, "GetDpiForWindow") else 2.0
    print("scale=%.2f" % scale, flush=True)

    print("journal:", shot.capture(h, os.path.join(OUT, "journal.png"), "client"), flush=True)

    click(h, int(137 * scale), int(190 * scale), wait=1.5)     # 启动项
    print("startup:", shot.capture(h, os.path.join(OUT, "startup.png"), "client"), flush=True)

    user32.PostMessageW(h, WM_CLOSE, 0, 0)
    time.sleep(1.2)
    try:
        proc.wait(timeout=6)
    except Exception:
        proc.terminate()

    if not had_journal and os.path.exists(JOURNAL):
        os.remove(JOURNAL)
    if os.path.exists(backup):
        shutil.copyfile(backup, INI)
    print("done", flush=True)


if __name__ == "__main__":
    main()
