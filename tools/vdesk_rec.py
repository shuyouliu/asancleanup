# -*- coding: utf-8 -*-
"""在独立隐藏桌面上跑 AsanCleanup 并录制素材：窗口不出现在用户桌面，
输入全部用 PostMessage 投递，不移动真实鼠标、不抢前台。

用法: python tools\\vdesk_rec.py [startup|disk|dupe|all]
"""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
EXE = os.path.join(ROOT, "win32", "bin", "AsanCleanup.exe")
OUT = os.path.join(HERE, "frames")
DESK = "AsanRecDesk"

user32 = ctypes.windll.user32
kernel32 = ctypes.windll.kernel32
gdi32 = ctypes.windll.gdi32

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
CLASS_NAME = "AsanCleanupWnd"

user32.CreateDesktopW.restype = wt.HANDLE
user32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p,
                                  wt.DWORD, wt.DWORD, ctypes.c_void_p]


class STARTUPINFO(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR),
                ("lpTitle", wt.LPWSTR), ("dwX", wt.DWORD), ("dwY", wt.DWORD),
                ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD), ("dwXCountChars", wt.DWORD),
                ("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD),
                ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD), ("cbReserved2", wt.WORD),
                ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE),
                ("hStdOutput", wt.HANDLE), ("hStdError", wt.HANDLE)]


class STARTUPINFOW(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR),
                ("lpTitle", wt.LPWSTR), ("dwX", wt.DWORD), ("dwY", wt.DWORD),
                ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD), ("dwXCountChars", wt.DWORD),
                ("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD),
                ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD), ("cbReserved2", wt.WORD),
                ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE),
                ("hStdOutput", wt.HANDLE), ("hStdError", wt.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [("hProcess", wt.HANDLE), ("hThread", wt.HANDLE),
                ("dwProcessId", wt.DWORD), ("dwThreadId", wt.DWORD)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG),
                ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", wt.LONG),
                ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wt.DWORD * 3)]


def find_on_desk(desk):
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(h, _):
        buf = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(h, buf, 256)
        if buf.value == CLASS_NAME:
            found.append(h)
        return True

    user32.EnumDesktopWindows(desk, cb, 0)
    return found[0] if found else 0


def capture(h, out):
    from PIL import Image
    wr = wt.RECT()
    user32.GetWindowRect(h, ctypes.byref(wr))
    w, hh = wr.right - wr.left, wr.bottom - wr.top
    if w <= 0 or hh <= 0:
        print("bad rect", w, hh)
        return False
    hdc = user32.GetWindowDC(h)
    memdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, hh)
    old = gdi32.SelectObject(memdc, bmp)
    ok = user32.PrintWindow(h, memdc, 2)
    bmi = BITMAPINFO()
    bmi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.bmiHeader.biWidth = w
    bmi.bmiHeader.biHeight = -hh
    bmi.bmiHeader.biPlanes = 1
    bmi.bmiHeader.biBitCount = 32
    bmi.bmiHeader.biCompression = 0
    buf = ctypes.create_string_buffer(w * hh * 4)
    gdi32.GetDIBits(memdc, bmp, 0, hh, buf, ctypes.byref(bmi), 0)
    gdi32.SelectObject(memdc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(memdc)
    user32.ReleaseDC(h, hdc)
    if not ok:
        print("PrintWindow returned 0")
    img = Image.frombuffer("RGBA", (w, hh), buf.raw, "raw", "BGRA", 0, 1).convert("RGB")
    cr = wt.RECT()
    user32.GetClientRect(h, ctypes.byref(cr))
    pt = wt.POINT(0, 0)
    user32.ClientToScreen(h, ctypes.byref(pt))
    left, top = pt.x - wr.left, pt.y - wr.top
    img = img.crop((left, top, left + cr.right, top + cr.bottom))
    img.save(out)
    print("saved", os.path.basename(out), img.size, flush=True)
    return True


def lp(x, y):
    return (int(y) << 16) | (int(x) & 0xFFFF)


def move(h, x, y, wait=0.5):
    user32.PostMessageW(h, WM_MOUSEMOVE, 0, lp(x, y))
    time.sleep(wait)


def click(h, x, y, wait=0.5):
    user32.PostMessageW(h, WM_MOUSEMOVE, 0, lp(x, y))
    time.sleep(0.1)
    user32.PostMessageW(h, WM_LBUTTONDOWN, 1, lp(x, y))
    time.sleep(0.06)
    user32.PostMessageW(h, WM_LBUTTONUP, 0, lp(x, y))
    time.sleep(wait)


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else "all"
    desk = user32.CreateDesktopW(DESK, None, None, 0, 0x02000000, None)  # MAXIMUM_ALLOWED
    if not desk:
        print("CreateDesktop failed", ctypes.get_last_error())
        return 1
    si = STARTUPINFOW()
    si.cb = ctypes.sizeof(STARTUPINFOW)
    si.lpDesktop = DESK
    pi = PROCESS_INFORMATION()
    ok = kernel32.CreateProcessW(EXE, None, None, None, False, 0, None, None,
                                 ctypes.byref(si), ctypes.byref(pi))
    if not ok:
        print("CreateProcess failed", kernel32.GetLastError())
        return 1
    print("pid", pi.dwProcessId, flush=True)

    if not user32.SetThreadDesktop(desk):
        print("SetThreadDesktop failed", kernel32.GetLastError())

    h = 0
    for _ in range(60):
        time.sleep(0.3)
        h = find_on_desk(desk)
        if h:
            break
    if not h:
        print("window not found on desk")
        return 1
    time.sleep(1.2)
    print("hwnd", h, flush=True)

    cr = wt.RECT()
    user32.GetClientRect(h, ctypes.byref(cr))
    print("client", cr.right, cr.bottom, flush=True)
    W, H = cr.right, cr.bottom
    sx, sy = W / 2640.0, H / 1496.0   # 按已知 200% 布局比例换算（若 DPI 不同自动适配）

    def P(x, y):
        return int(x * sx), int(y * sy)

    if what in ("startup", "all"):
        click(h, *P(137, 290), wait=1.0)          # 启动项
        rows = [368, 460, 552, 644, 736, 828]
        for i, y in enumerate(rows):
            move(h, *P(1300, y), wait=0.8)
            capture(h, os.path.join(OUT, "s_a%d.png" % i))
        for y in (460, 552, 736):
            click(h, *P(523, y), wait=0.35)
        move(h, *P(1300, 368), wait=0.5)
        capture(h, os.path.join(OUT, "s_pick.png"))
        for y in (460, 552, 736):
            click(h, *P(523, y), wait=0.35)
        move(h, *P(1300, 368), wait=0.5)
        capture(h, os.path.join(OUT, "s_rest.png"))

    if what in ("disk", "all"):
        click(h, *P(137, 380), wait=1.2)          # 磁盘空间
        for i, t in enumerate((4, 30, 40, 50, 60)):
            time.sleep(t)
            capture(h, os.path.join(OUT, "d%d.png" % i))

    if what in ("dupe", "all"):
        click(h, *P(137, 470), wait=1.0)          # 重复文件
        capture(h, os.path.join(OUT, "u0.png"))
        click(h, *P(2473, 231), wait=1.5)         # 开始查找
        for i, t in enumerate((4, 12, 30, 60, 60)):
            time.sleep(t)
            capture(h, os.path.join(OUT, "u%d.png" % (i + 1)))

    print("done, leaving process", pi.dwProcessId, flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())