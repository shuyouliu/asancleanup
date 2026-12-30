// 阿三清理 - 左侧导航、页面调度、通用提示
#include "common.h"
#include <dwmapi.h>
#include <cmath>
#include <algorithm>

D2D1_RECT_F g_content{};
D2D1_RECT_F g_sidebar{};
UiHover     g_hover;
std::wstring g_toast;
DWORD        g_toastUntil = 0;
bool         g_mouseInContent = false;

static D2D1_RECT_F g_nav[4]{};
static D2D1_RECT_F g_settingsBtn{};
static D2D1_RECT_F g_adminBtn{};
static int         g_navHover = -1;
static bool        g_settingsHover = false;
static bool        g_adminHover = false;

struct NavDef { const wchar_t* label; const wchar_t* glyph; const wchar_t* desc; };
static const NavDef kNav[4] = {
    { L"启动项",   L"\uE945", L"谁在开机时自动跑" },
    { L"磁盘空间", L"\uEDA2", L"哪块最占地方" },
    { L"重复文件", L"\uE8C8", L"同样的东西存了几份" },
    { L"操作记录", L"\uE7C3", L"动过什么、有没有回来" },
};

void Toast(const std::wstring& s)
{
    g_toast = s;
    g_toastUntil = GetTickCount() + 2800;
    Invalidate();
}

int TextWidthOf(int fmt, const std::wstring& s)
{
    if (s.empty() || !g_dw || !g_fmt[fmt]) return 0;
    IDWriteTextLayout* lay = nullptr;
    if (FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), g_fmt[fmt], 6000.0f, 200.0f, &lay)))
        return 0;
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    lay->Release();
    return (int)ceilf(m.widthIncludingTrailingWhitespace);
}

float UiPageHeader(ID2D1RenderTarget* rt, const wchar_t* title, const std::wstring& sub)
{
    float top = g_content.top;
    DrawText(rt, D2D1::RectF(g_content.left, top, g_content.left + 460, top + 30),
             title, FT_TITLE, g_th.fg, AL_LEFT, VL_TOP);
    if (!sub.empty())
        DrawText(rt, D2D1::RectF(g_content.left, top + 32, g_content.right, top + 54),
                 sub, FT_SMALL, g_th.fg2, AL_LEFT, VL_TOP);
    return top + kHeaderH;
}

// ------------------------------------------------------------------ 侧栏
void SidebarLayout()
{
    float x = 20.0f;
    float w = (float)kSideW - 40.0f;
    for (int i = 0; i < 4; ++i)
    {
        float y = 118.0f + i * 48.0f;
        g_nav[i] = D2D1::RectF(10.0f, y, (float)kSideW - 10.0f, y + 44.0f);
    }
    g_settingsBtn = D2D1::RectF(10.0f, g_winH - 50.0f, (float)kSideW - 10.0f, g_winH - 14.0f);
    // 和「普通权限」卡片里的两行文字错开：标题 -158~-138，说明 -136~-116，按钮 -110~-76
    g_adminBtn = D2D1::RectF(20.0f, g_winH - 110.0f, (float)kSideW - 20.0f, g_winH - 76.0f);
}

void SidebarPaint(ID2D1RenderTarget* rt)
{
    FillRect(rt, g_sidebar, g_th.side);
    DrawLine(rt, g_sidebar.right - 0.5f, 0, g_sidebar.right - 0.5f, g_sidebar.bottom, g_th.lineSoft);

    // 品牌区
    D2D1_RECT_F mark = D2D1::RectF(20, 22, 22 + 36, 22 + 36);
    FillRRect(rt, mark, 11.0f, g_th.accent);
    DrawText(rt, mark, L"\uE945", FT_ICONBIG, Rgb(6, 40, 36), AL_CENTER);
    DrawText(rt, D2D1::RectF(66, 20, 206, 42), kAppName, FT_H2, g_th.fg, AL_LEFT);
    DrawText(rt, D2D1::RectF(66, 42, 206, 58), std::wstring(L"v") + kAppVersion, FT_TINY, g_th.fg3, AL_LEFT);

    DrawLine(rt, 20, 82, (float)kSideW - 20, 82, g_th.lineSoft);
    DrawText(rt, D2D1::RectF(22, 90, 200, 108), L"清理", FT_TINY, g_th.fg3, AL_LEFT);

    for (int i = 0; i < 4; ++i)
    {
        bool on = (g_page == i);
        D2D1_RECT_F r = g_nav[i];
        if (on)
        {
            FillRRect(rt, r, 9.0f, g_th.accentDim);
            FillRRect(rt, D2D1::RectF(r.left, r.top + 12, r.left + 3, r.bottom - 12), 2.0f, g_th.accent);
        }
        else if (g_navHover == i)
        {
            FillRRect(rt, r, 9.0f, g_th.hover);
        }
        D2D1_COLOR_F fg = on ? g_th.accent : (g_navHover == i ? g_th.fg : g_th.fg2);
        DrawText(rt, D2D1::RectF(r.left + 16, r.top, r.left + 40, r.bottom), kNav[i].glyph, FT_ICON, fg, AL_LEFT);
        DrawText(rt, D2D1::RectF(r.left + 44, r.top + 6, r.right - 8, r.top + 26), kNav[i].label, FT_BODY, fg, AL_LEFT);
        DrawText(rt, D2D1::RectF(r.left + 44, r.top + 24, r.right - 8, r.top + 40), kNav[i].desc, FT_TINY, g_th.fg3, AL_LEFT);
    }

    // 底部：权限状态 + 设置
    bool admin = IsAdmin();
    D2D1_RECT_F card = D2D1::RectF(10, g_winH - 160, (float)kSideW - 10, g_winH - 62);
    FillRRect(rt, card, 10.0f, g_th.panel);
    D2D1_COLOR_F dot = admin ? g_th.ok : g_th.warn;
    FillRRect(rt, D2D1::RectF(22, g_winH - 152, 30, g_winH - 144), 4.0f, dot);
    DrawText(rt, D2D1::RectF(38, g_winH - 158, (float)kSideW - 16, g_winH - 138),
             admin ? L"管理员权限" : L"普通权限", FT_SMALLB, admin ? g_th.ok : g_th.warn, AL_LEFT);
    DrawText(rt, D2D1::RectF(22, g_winH - 136, (float)kSideW - 16, g_winH - 116),
             admin ? L"可清理全部项目" : L"服务、计划任务需提权", FT_TINY, g_th.fg3, AL_LEFT);
    if (!admin)
    {
        UiBtn b;
        b.r = g_adminBtn;
        b.text = L"以管理员身份重启";
        b.kind = 3;
        DrawBtn(rt, b, g_adminHover);
    }

    UiBtn sb;
    sb.r = g_settingsBtn;
    sb.text = L"设置  \uE713";
    sb.kind = 3;
    DrawBtn(rt, sb, g_settingsHover);
}

void SidebarHover(float x, float y)
{
    int oldNav = g_navHover;
    bool oldS = g_settingsHover, oldA = g_adminHover;
    g_navHover = -1;
    g_settingsHover = false;
    g_adminHover = false;
    for (int i = 0; i < 4; ++i)
        if (InRect(g_nav[i], x, y)) g_navHover = i;
    if (InRect(g_settingsBtn, x, y)) g_settingsHover = true;
    if (!IsAdmin() && InRect(g_adminBtn, x, y)) g_adminHover = true;

    g_hover.cursor = (g_navHover >= 0 || g_settingsHover || g_adminHover) ? 1 : 0;
    if (oldNav != g_navHover || oldS != g_settingsHover || oldA != g_adminHover) Invalidate();
}

void SidebarLeaveHover()
{
    if (g_navHover != -1 || g_settingsHover || g_adminHover)
    {
        g_navHover = -1;
        g_settingsHover = false;
        g_adminHover = false;
        Invalidate();
    }
    if (g_hover.cursor) g_hover.cursor = 0;
}

void SetPage(int page)
{
    if (page < 0 || page > 3 || page == g_page) return;
    PageDeactivate();
    g_page = page;
    g_cfg.page = page;
    g_navHover = -1;
    PageActivate();
    PageLayout();      // 换页必须重排，否则新页的按钮/输入框位置全是空的
    Invalidate();
}

static void ShowSettingsMenu()
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, g_cfg.theme == 0 ? L"切换到浅色主题" : L"切换到深色主题");
    AppendMenuW(m, MF_STRING, 2, L"打开配置文件所在目录");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 3, L"关于 " );
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == 1)
    {
        ThemeSet(g_cfg.theme == 0 ? 1 : 0);
        BOOL dark = g_cfg.theme == 0;
        DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof(dark));
        ConfigSave();
        Refresh();
    }
    else if (cmd == 2)
    {
        RevealInExplorer(ConfigPath(), true);
    }
    else if (cmd == 3)
    {
        std::wstring msg = std::wstring(kAppName) + L" " + kAppVersion +
            L"\n\n系统清理工具：启动项管理、磁盘占用分析、重复文件查找。\n"
            L"纯 Win32 + Direct2D 实现，单文件、无第三方库、无网络。\n\n"
            L"所有删除操作默认走回收站，可撤销。\n\n"
            L"开源协议：MIT\n项目主页：gitee.com/shuyouliu/ah-san-system-cleanup\n"
            L"镜像仓库：github.com/shuyouliu/asancleanup";
        MessageBoxW(g_hwnd, msg.c_str(), L"关于", MB_OK | MB_ICONINFORMATION);
    }
}

bool SidebarClick(float x, float y)
{
    for (int i = 0; i < 4; ++i)
    {
        if (InRect(g_nav[i], x, y)) { SetPage(i); return true; }
    }
    if (InRect(g_settingsBtn, x, y)) { ShowSettingsMenu(); return true; }
    if (!IsAdmin() && InRect(g_adminBtn, x, y))
    {
        if (MessageBoxW(g_hwnd, L"以管理员身份重新启动后，才能清理系统级启动项和受保护目录。\n\n现在重启吗？",
                        L"提升权限", MB_YESNO | MB_ICONQUESTION) == IDYES)
        {
            ConfigSave();
            if (RelaunchAsAdmin()) { PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
            else MessageBoxW(g_hwnd, L"提权被取消或失败。", L"提示", MB_OK | MB_ICONWARNING);
        }
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ 页面调度
void PageLayout()
{
    switch (g_page)
    {
    case 0: StartupLayout(); break;
    case 1: DiskLayout(); break;
    case 2: DupLayout(); break;
    default: JournalLayout(); break;
    }
}

void PagePaint(ID2D1RenderTarget* rt)
{
    switch (g_page)
    {
    case 0: StartupPaint(rt); break;
    case 1: DiskPaint(rt); break;
    case 2: DupPaint(rt); break;
    default: JournalPaint(rt); break;
    }
}

bool PageClick(float x, float y, bool right)
{
    switch (g_page)
    {
    case 0: return StartupClick(x, y, right);
    case 1: return DiskClick(x, y, right);
    case 2: return DupClick(x, y, right);
    default: return JournalClick(x, y, right);
    }
}

bool PageDblClick(float x, float y)
{
    switch (g_page)
    {
    case 0: return StartupDblClick(x, y);
    case 1: return DiskDblClick(x, y);
    case 2: return DupDblClick(x, y);
    default: return false;
    }
}

void PageMove(float x, float y)
{
    switch (g_page)
    {
    case 0: StartupMove(x, y); break;
    case 1: DiskMove(x, y); break;
    case 2: DupMove(x, y); break;
    default: JournalMove(x, y); break;
    }
}

bool PageWheel(float x, float y, int delta)
{
    switch (g_page)
    {
    case 0: return StartupWheel(x, y, delta);
    case 1: return DiskWheel(x, y, delta);
    case 2: return DupWheel(x, y, delta);
    default: return JournalWheel(x, y, delta);
    }
}

bool PageKey(int vk, bool ctrl, bool shift)
{
    switch (g_page)
    {
    case 0: return StartupKey(vk, ctrl, shift);
    case 1: return DiskKey(vk, ctrl, shift);
    case 2: return DupKey(vk, ctrl, shift);
    default: return false;
    }
}

void PageTick()
{
    // 后台扫描不管当前在哪一页都要推进，否则切页回来像卡住
    StartupTick();
    DiskTick();
    DupTick();
}

void PageActivate()
{
    switch (g_page)
    {
    case 0: StartupActivate(); break;
    case 1: DiskActivate(); break;
    case 2: DupActivate(); break;
    default: JournalActivate(); break;
    }
}

void PageDeactivate()
{
    switch (g_page)
    {
    case 0: break;
    case 1: break;
    default: break;
    }
}

bool PageCaptured()
{
    switch (g_page)
    {
    case 0: return StartupCaptured();
    case 1: return DiskCaptured();
    case 2: return DupCaptured();
    default: return JournalCaptured();
    }
}

void PageDragTo(float x, float y)
{
    switch (g_page)
    {
    case 0: StartupDragTo(x, y); break;
    case 1: DiskDragTo(x, y); break;
    case 2: DupDragTo(x, y); break;
    default: JournalDragTo(x, y); break;
    }
}

void PageRelease(float x, float y)
{
    switch (g_page)
    {
    case 0: StartupRelease(x, y); break;
    case 1: DiskRelease(x, y); break;
    case 2: DupRelease(x, y); break;
    default: JournalRelease(x, y); break;
    }
}

void PageLeave()
{
    // 悬停状态统一清一遍
    switch (g_page)
    {
    case 0: StartupMove(-1000.0f, -1000.0f); break;
    case 1: DiskMove(-1000.0f, -1000.0f); break;
    case 2: DupMove(-1000.0f, -1000.0f); break;
    default: JournalMove(-1000.0f, -1000.0f); break;
    }
}