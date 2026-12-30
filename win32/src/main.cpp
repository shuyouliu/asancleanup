// 阿三清理 - 窗口、消息循环、配置
#include "common.h"
#include <dwmapi.h>
#include <commctrl.h>
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <algorithm>

#define WM_APP_TICK (WM_APP + 11)

HINSTANCE g_hInst = nullptr;
HWND      g_hwnd  = nullptr;
float     g_scale = 1.0f;
int       g_dpi   = 96;
int       g_winW  = 1320;
int       g_winH  = 840;
int       g_page  = 0;
Config    g_cfg;

static bool  g_rtDead = false;
static UINT_PTR g_timer = 0;

// ------------------------------------------------------------------ 调试日志
void DbgLog(const wchar_t* fmt, ...)
{
    if (!GetEnvironmentVariableW(L"ASANCLEANUP_DEBUG", nullptr, 0)) return;
    wchar_t buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 1023, fmt, ap);
    va_end(ap);
    buf[1023] = 0;
    std::wstring path = JoinPath(DataDir(), L"debug.log");
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string line = WideToUtf8(std::wstring(buf) + L"\r\n");
    DWORD w = 0;
    WriteFile(h, line.data(), (DWORD)line.size(), &w, nullptr);
    CloseHandle(h);
}

// ------------------------------------------------------------------ 配置
std::wstring ConfigPath()
{
    static std::wstring cached;
    if (!cached.empty()) return cached;
    std::wstring dir = ExeDir();
    std::wstring p = JoinPath(dir, L"AsanCleanup.ini");
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE)
    {
        CloseHandle(h);
        cached = p;
        return cached;
    }
    std::wstring local = ShellFolder(CSIDL_LOCAL_APPDATA);
    if (!local.empty())
    {
        std::wstring sub = JoinPath(local, L"AsanCleanup");
        EnsureDir(sub);
        cached = JoinPath(sub, L"AsanCleanup.ini");
    }
    else
    {
        cached = p;
    }
    return cached;
}

void ConfigLoad()
{
    std::string raw;
    if (!FileReadAll(ConfigPath(), &raw)) return;
    std::wstring text = Utf8ToWide(raw);
    for (auto& line : Split(text, L'\n'))
    {
        std::wstring s = Trim(line);
        if (s.empty() || s[0] == L';' || s[0] == L'[') continue;
        size_t eq = s.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring k = Trim(s.substr(0, eq));
        std::wstring v = Trim(s.substr(eq + 1));
        auto num = [&]() { return _wtoi(v.c_str()); };
        if (k == L"page") g_cfg.page = num();
        else if (k == L"theme") g_cfg.theme = num();
        else if (k == L"x") g_cfg.x = num();
        else if (k == L"y") g_cfg.y = num();
        else if (k == L"w") g_cfg.w = num();
        else if (k == L"h") g_cfg.h = num();
        else if (k == L"maximized") g_cfg.maximized = num();
        else if (k == L"showServices") g_cfg.showServices = num();
        else if (k == L"startupFilter") g_cfg.startupFilter = num();
        else if (k == L"diskRoot") g_cfg.diskRoot = v;
        else if (k == L"dupRoot") g_cfg.dupRoot = v;
        else if (k == L"dupMinMB") g_cfg.dupMinMB = num();
        else if (k == L"dupType") g_cfg.dupType = num();
        else if (k == L"dupScope") g_cfg.dupScope = num();
        else if (k == L"dupSkipSys") g_cfg.dupSkipSys = num();
    }
    if (g_cfg.page < 0 || g_cfg.page > 3) g_cfg.page = 0;
    if (g_cfg.w < 900) g_cfg.w = 1320;
    if (g_cfg.h < 600) g_cfg.h = 840;
}

void ConfigSave()
{
    wchar_t buf[2048];
    std::wstring out;
    swprintf(buf, 2048,
             L"[ui]\npage=%d\ntheme=%d\nx=%d\ny=%d\nw=%d\nh=%d\nmaximized=%d\n"
             L"[startup]\nshowServices=%d\nstartupFilter=%d\n"
             L"[disk]\ndiskRoot=%ls\n"
             L"[dup]\ndupRoot=%ls\ndupMinMB=%d\ndupType=%d\ndupScope=%d\ndupSkipSys=%d\n",
             g_cfg.page, g_cfg.theme, g_cfg.x, g_cfg.y, g_cfg.w, g_cfg.h, g_cfg.maximized,
             g_cfg.showServices, g_cfg.startupFilter,
             g_cfg.diskRoot.c_str(), g_cfg.dupRoot.c_str(), g_cfg.dupMinMB, g_cfg.dupType,
             g_cfg.dupScope, g_cfg.dupSkipSys);
    out = buf;
    FileWriteAll(ConfigPath(), WideToUtf8(out));
}

static void CaptureWindowState()
{
    if (!g_hwnd) return;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    GetWindowPlacement(g_hwnd, &wp);
    g_cfg.maximized = (wp.showCmd == SW_SHOWMAXIMIZED) ? 1 : 0;
    if (!g_cfg.maximized && !IsIconic(g_hwnd) && !IsZoomed(g_hwnd))
    {
        RECT r;
        GetWindowRect(g_hwnd, &r);
        g_cfg.x = r.left;
        g_cfg.y = r.top;
        g_cfg.w = r.right - r.left;
        g_cfg.h = r.bottom - r.top;
    }
}

// ------------------------------------------------------------------ 渲染目标
static void ReleaseRT()
{
    if (g_rt) { g_rt->Release(); g_rt = nullptr; }
}

static bool EnsureRT(int pxW, int pxH)
{
    if (pxW <= 0 || pxH <= 0) return false;
    if (g_rt)
    {
        D2D1_SIZE_U sz = g_rt->GetPixelSize();
        if ((int)sz.width != pxW || (int)sz.height != pxH) g_rt->Resize(D2D1::SizeU(pxW, pxH));
        g_rt->SetDpi((float)g_dpi, (float)g_dpi);
        return true;
    }
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_UNKNOWN),
        (float)g_dpi, (float)g_dpi);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
        g_hwnd, D2D1::SizeU(pxW, pxH), D2D1_PRESENT_OPTIONS_NONE);
    HRESULT hr = g_d2d->CreateHwndRenderTarget(props, hp, &g_rt);
    DbgLog(L"EnsureRT %dx%d hr=0x%08X", pxW, pxH, (unsigned)hr);
    if (FAILED(hr)) return false;
    g_rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    g_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    return true;
}

void Invalidate()
{
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

void Refresh()
{
    if (g_hwnd) { InvalidateRect(g_hwnd, nullptr, FALSE); UpdateWindow(g_hwnd); }
}

void CursorApply()
{
    LPCWSTR id = IDC_ARROW;
    if (g_hover.cursor == 1) id = IDC_HAND;
    else if (g_hover.cursor == 2) id = IDC_SIZENS;
    SetCursor(LoadCursorW(nullptr, id));
}

// ------------------------------------------------------------------ 布局
static void ComputeLayout()
{
    g_dpi = (int)GetDpiForWindow(g_hwnd);
    if (g_dpi <= 0) g_dpi = 96;
    g_scale = g_dpi / 96.0f;

    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int pxW = rc.right - rc.left;
    int pxH = rc.bottom - rc.top;
    g_winW = (int)lroundf(pxW / g_scale);
    g_winH = (int)lroundf(pxH / g_scale);
    if (g_winW < 900) g_winW = 900;
    if (g_winH < 600) g_winH = 600;

    g_sidebar = D2D1::RectF(0, 0, (float)kSideW, (float)g_winH);
    g_content = D2D1::RectF((float)kSideW + kPadX, 22.0f,
                            (float)g_winW - kPadX, (float)g_winH - 18.0f);
    SidebarLayout();
    PageLayout();
}

// ------------------------------------------------------------------ 绘制
static void DrawToast(ID2D1RenderTarget* rt)
{
    if (g_toast.empty()) return;
    if (GetTickCount() > g_toastUntil) { g_toast.clear(); return; }
    float w = (float)TextWidthOf(FT_BODY, g_toast) + 44.0f;
    if (w > g_winW - 80) w = (float)g_winW - 80;
    float h = 40.0f;
    float x = (g_winW - w) * 0.5f;
    float y = g_winH - 92.0f;
    D2D1_RECT_F r = D2D1::RectF(x, y, x + w, y + h);
    FillRRect(rt, D2D1::RectF(r.left + 2, r.top + 4, r.right + 2, r.bottom + 4), h * 0.5f, Rgb(0, 0, 0, 0.28f));
    FillRRect(rt, r, h * 0.5f, Rgb(38, 48, 54, 0.97f));
    StrokeRRect(rt, r, h * 0.5f, Rgb(70, 84, 92, 0.7f));
    DrawText(rt, r, g_toast, FT_BODY, Rgb(230, 238, 241), AL_CENTER);
}

static void Render()
{
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int pxW = rc.right - rc.left;
    int pxH = rc.bottom - rc.top;
    if (g_rtDead || !EnsureRT(pxW, pxH))
    {
        ReleaseRT();
        g_rtDead = true;
        return;
    }
    g_rt->BeginDraw();
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    g_rt->Clear(g_th.bg);

    SidebarPaint(g_rt);

    g_rt->PushAxisAlignedClip(g_content, D2D1_ANTIALIAS_MODE_ALIASED);
    PagePaint(g_rt);
    g_rt->PopAxisAlignedClip();

    DrawToast(g_rt);

    HRESULT hr = g_rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET)
    {
        DbgLog(L"EndDraw recreate target");
        ReleaseRT();
        g_rtDead = true;
        Invalidate();
    }
    else if (FAILED(hr))
    {
        DbgLog(L"EndDraw hr=0x%08X", (unsigned)hr);
    }
}

// ------------------------------------------------------------------ 消息
static LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        g_hwnd = hwnd;
        ConfigLoad();
        ThemeSet(g_cfg.theme);
        HRESULT hd = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d);
        HRESULT hw = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                         (IUnknown**)&g_dw);
        DbgLog(L"WM_CREATE d2d=0x%08X dwrite=0x%08X", (unsigned)hd, (unsigned)hw);
        if (FAILED(hd) || FAILED(hw)) return -1;
        FontsCreate();
        g_page = g_cfg.page;
        BOOL dark = g_cfg.theme == 0;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
        g_timer = SetTimer(hwnd, 1, 120, nullptr);
        PageActivate();
        return 0;
    }
    case WM_SIZE:
        ComputeLayout();
        DbgLog(L"WM_SIZE wp=%d client=%dx%d dip=%dx%d", (int)wp,
               (int)(g_winW * g_scale), (int)(g_winH * g_scale), g_winW, g_winH);
        if (g_rt && wp != SIZE_MINIMIZED)
        {
            RECT rc;
            GetClientRect(hwnd, &rc);
            g_rt->Resize(D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top));
        }
        Invalidate();
        return 0;
    case WM_DPICHANGED:
    {
        RECT* pr = (RECT*)lp;
        SetWindowPos(hwnd, nullptr, pr->left, pr->top, pr->right - pr->left,
                     pr->bottom - pr->top, SWP_NOZORDER | SWP_NOACTIVATE);
        ComputeLayout();
        Invalidate();
        return 0;
    }
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        g_rtDead = false;
        Render();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO:
    {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = (LONG)(980 * g_scale);
        mm->ptMinTrackSize.y = (LONG)(640 * g_scale);
        return 0;
    }
    case WM_MOUSEMOVE:
    {
        float x = GET_X_LPARAM(lp) / g_scale;
        float y = GET_Y_LPARAM(lp) / g_scale;
        static bool tracking = false;
        if (!tracking)
        {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            tracking = true;
        }
        if (PageCaptured()) PageDragTo(x, y);
        else
        {
            g_mouseInContent = InRect(g_content, x, y);
            if (x < kSideW) SidebarHover(x, y);
            else { SidebarLeaveHover(); PageMove(x, y); }
        }
        CursorApply();
        return 0;
    }
    case WM_MOUSELEAVE:
        PageLeave();
        SidebarLeaveHover();
        Invalidate();
        return 0;
    case WM_LBUTTONDOWN:
    {
        SetFocus(hwnd);
        float x = GET_X_LPARAM(lp) / g_scale;
        float y = GET_Y_LPARAM(lp) / g_scale;
        if (x < kSideW) { SidebarClick(x, y); Invalidate(); return 0; }
        PageClick(x, y, false);
        Invalidate();
        return 0;
    }
    case WM_LBUTTONDBLCLK:
    {
        float x = GET_X_LPARAM(lp) / g_scale;
        float y = GET_Y_LPARAM(lp) / g_scale;
        if (x >= kSideW) { PageDblClick(x, y); Invalidate(); }
        return 0;
    }
    case WM_LBUTTONUP:
    {
        float x = GET_X_LPARAM(lp) / g_scale;
        float y = GET_Y_LPARAM(lp) / g_scale;
        PageRelease(x, y);
        Invalidate();
        return 0;
    }
    case WM_RBUTTONUP:
    {
        float x = GET_X_LPARAM(lp) / g_scale;
        float y = GET_Y_LPARAM(lp) / g_scale;
        if (x >= kSideW) { PageClick(x, y, true); Invalidate(); }
        return 0;
    }
    case WM_MOUSEWHEEL:
    {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        float x = pt.x / g_scale;
        float y = pt.y / g_scale;
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (x >= kSideW)
        {
            if (PageWheel(x, y, delta)) Invalidate();
        }
        return 0;
    }
    case WM_KEYDOWN:
    {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (PageKey((int)wp, ctrl, shift)) Invalidate();
        if (wp == VK_ESCAPE) { /* 交给页面处理 */ }
        return 0;
    }
    case WM_TIMER:
        PageTick();
        return 0;
    case WM_APP_TICK:
        PageTick();
        return 0;
    case WM_CLOSE:
        CaptureWindowState();
        ConfigSave();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_timer) KillTimer(hwnd, 1);
        PageDeactivate();
        ConfigSave();
        ReleaseRT();
        if (g_dw) { g_dw->Release(); g_dw = nullptr; }
        if (g_d2d) { g_d2d->Release(); g_d2d = nullptr; }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ 入口
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow)
{
    g_hInst = hInst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWndClass;
    if (!RegisterClassExW(&wc)) return 1;

    // 默认窗口尺寸以 DIP 设计，创建时换算为物理像素，并按主显示器工作区夹取
    UINT dpi = 96;
    {
        HDC dc = GetDC(nullptr);
        if (dc) { dpi = (UINT)GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(nullptr, dc); }
    }
    const double sc = dpi / 96.0;

    RECT work{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi))
        work = mi.rcWork;

    int clientW = (int)(1320 * sc);
    int clientH = (int)(840 * sc);
    int capW = (int)((work.right - work.left) * 0.94);
    int capH = (int)((work.bottom - work.top) * 0.92);
    if (clientW > capW) clientW = capW;
    if (clientH > capH) clientH = capH;

    RECT wr{ 0, 0, clientW, clientH };
    AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    HWND hwnd = CreateWindowExW(0, kWndClass, kAppName,
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, h, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    // 恢复上次窗口位置（尺寸明显异常时忽略，回落到默认尺寸）
    bool restore = g_cfg.x != INT_MIN && g_cfg.y != INT_MIN &&
                   g_cfg.w > (int)(700 * sc) && g_cfg.h > (int)(500 * sc);
    if (restore)
    {
        int rw = g_cfg.w > capW ? capW : g_cfg.w;
        int rh = g_cfg.h > capH ? capH : g_cfg.h;
        SetWindowPos(hwnd, nullptr, g_cfg.x, g_cfg.y, rw, rh, SWP_NOZORDER);
    }
    if (g_cfg.maximized) ShowWindow(hwnd, SW_SHOWMAXIMIZED);
    else ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return (int)msg.wParam;
}
