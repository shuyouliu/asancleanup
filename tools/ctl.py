# -*- coding: utf-8 -*-
"""开发期窗口控制：关闭窗口 / 点击 / 按键（用于界面走查）。"""
import ctypes
import ctypes.wintypes as wt
import sys
import time

user32 = ctypes.windll.user32
try:
    user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
except Exception:
    pass

CLASS_NAME = "AsanCleanupWnd"


def hwnd_of():
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(h, _):
        buf = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(h, buf, 256)
        if buf.value == CLASS_NAME:
            found.append(h)
        return True

    user32.EnumWindows(cb, 0)
    return found[0] if found else 0


def client_origin(h):
    pt = wt.POINT(0, 0)
    user32.ClientToScreen(h, ctypes.byref(pt))
    return pt.x, pt.y


def click(h, x, y):
    ox, oy = client_origin(h)
    user32.SetCursorPos(ox + int(x), oy + int(y))
    time.sleep(0.15)
    user32.mouse_event(0x0002, 0, 0, 0, 0)
    time.sleep(0.06)
    user32.mouse_event(0x0004, 0, 0, 0, 0)


def main():
    cmd = sys.argv[1]
    h = hwnd_of()
    if not h:
        print("window not found")
        return 1
    if cmd == "close":
        user32.PostMessageW(h, 0x0010, 0, 0)  # WM_CLOSE
    elif cmd == "front":
        user32.ShowWindow(h, 9)
        user32.SetForegroundWindow(h)
    elif cmd == "click":
        x, y = float(sys.argv[2]), float(sys.argv[3])
        user32.ShowWindow(h, 9)
        user32.SetForegroundWindow(h)
        time.sleep(0.3)
        click(h, x, y)
    elif cmd == "move":
        x, y = float(sys.argv[2]), float(sys.argv[3])
        ox, oy = client_origin(h)
        user32.SetCursorPos(ox + int(x), oy + int(y))
    elif cmd == "key":
        vk = int(sys.argv[2]) if sys.argv[2].isdigit() else ord(sys.argv[2].upper())
        user32.PostMessageW(h, 0x0100, vk, 0)  # WM_KEYDOWN
        user32.PostMessageW(h, 0x0101, vk, 0)
    time.sleep(0.3)
    return 0


if __name__ == "__main__":
    sys.exit(main())