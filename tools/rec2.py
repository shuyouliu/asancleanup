# -*- coding: utf-8 -*-
"""后台录制：不移动鼠标、不抢前台、不改窗口位置，直接给窗口投递鼠标消息。

用法: python tools\\rec2.py startup|disk|dupe|final|shot 名称
"""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shot  # noqa: E402

user32 = ctypes.windll.user32
try:
    user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))  # PER_MONITOR_AWARE_V2
except Exception:
    pass

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "frames")

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202


def hwnd():
    user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
    h = shot.find_window()
    if not h:
        raise SystemExit("window not found")
    return h


def lp(x, y):
    return (int(y) << 16) | (int(x) & 0xFFFF)


def move(h, x, y, wait=0.45):
    user32.PostMessageW(h, WM_MOUSEMOVE, 0, lp(x, y))
    time.sleep(wait)


def click(h, x, y, wait=0.5):
    # 用 SendMessage 保证 按下/抬起 的顺序和送达，避免 PostMessage 丢消息导致漏点
    user32.SendMessageW(h, WM_MOUSEMOVE, 0, lp(x, y))
    time.sleep(0.08)
    user32.SendMessageW(h, WM_LBUTTONDOWN, 1, lp(x, y))
    time.sleep(0.06)
    user32.SendMessageW(h, WM_LBUTTONUP, 0, lp(x, y))
    time.sleep(wait)


def grab(h, name):
    p = os.path.join(OUT, name)
    shot.capture(h, p, "client")
    return p


def seq_startup():
    h = hwnd()
    click(h, 137, 290, 0.9)                      # 侧栏「启动项」
    rows = [368, 460, 552, 644, 736, 828]
    for i, y in enumerate(rows):
        move(h, 1300, y, 0.75)
        grab(h, "s_a%d.png" % i)
    for y in (460, 552, 736):                    # 勾选三项（仅界面状态）
        click(h, 523, y, 0.3)
    move(h, 1300, 368, 0.5)
    grab(h, "s_pick.png")
    for y in (460, 552, 736):                    # 取消勾选
        click(h, 523, y, 0.3)
    move(h, 1300, 368, 0.5)
    grab(h, "s_rest.png")
    print("startup done")


def seq_disk():
    h = hwnd()
    click(h, 137, 380, 1.0)                      # 侧栏「磁盘空间」
    time.sleep(2.0)
    grab(h, "d0.png")
    time.sleep(5.0)
    grab(h, "d1.png")
    print("disk done")


def seq_dupe(stage):
    h = hwnd()
    if stage == "open":
        click(h, 137, 470, 1.0)                  # 侧栏「重复文件」
        grab(h, "u0.png")
        click(h, 2473, 231, 1.0)                 # 开始查找
        for i, t in enumerate((3, 10, 25, 55)):
            time.sleep(t)
            grab(h, "u%d.png" % (i + 1))
        print("dupe progress captured")
    else:
        grab(h, "u9.png")
        print("dupe final captured")


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else "startup"
    if what == "startup":
        seq_startup()
    elif what == "disk":
        seq_disk()
    elif what == "dupe":
        seq_dupe(sys.argv[2] if len(sys.argv) > 2 else "open")
    elif what == "shot":
        grab(hwnd(), sys.argv[2])