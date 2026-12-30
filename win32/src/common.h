// 阿三清理（AsanCleanup）- Win32 + Direct2D 系统清理工具
// 共享声明：主题、界面状态、各页面接口、工具函数
//
// 技术路线与 AsanInfo 一致：纯 Win32 + Direct2D + DirectWrite，MinGW 静态编译，
// 单个 exe，无第三方库、无运行时依赖、无网络、无广告。
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <windowsx.h>
#include <shlobj.h>
#include <shellapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>
#include <cstdint>

// ------------------------------------------------------------------ 产品标识
constexpr wchar_t kAppName[]    = L"阿三清理";
constexpr wchar_t kAppSlug[]    = L"AsanCleanup";
constexpr wchar_t kAppVersion[] = L"1.1.1";
constexpr wchar_t kWndClass[]   = L"AsanCleanupWnd";

constexpr int kSideW      = 212;   // 左侧导航栏宽（DIP）
constexpr int kHeaderH    = 78;    // 页面标题区高
constexpr int kStatusH    = 46;    // 页面底部操作栏高
constexpr int kPadX       = 26;    // 内容左右留白
constexpr int kRowH       = 46;    // 列表行高
constexpr int kBtnH       = 32;    // 按钮高

// ------------------------------------------------------------------ 主题
struct Theme {
    D2D1_COLOR_F bg, side, panel, panel2, line, lineSoft;
    D2D1_COLOR_F fg, fg2, fg3, accent, accentDim, hover, sel;
    D2D1_COLOR_F danger, ok, warn, field, shadow;
};
extern Theme g_th;
void ThemeSet(int mode);   // 0 深色 1 浅色

inline D2D1_COLOR_F Rgb(int r, int g, int b, float a = 1.0f)
{
    return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

// ------------------------------------------------------------------ 字体档位
enum FmtId {
    FT_TITLE = 0,   // 20 半粗：页面标题
    FT_H2,          // 15 半粗：分区标题
    FT_BODY,        // 13 常规
    FT_BODYB,       // 13 半粗
    FT_SMALL,       // 12 常规
    FT_SMALLB,      // 12 半粗
    FT_TINY,        // 11 常规
    FT_NUM,         // 13 常规（等宽数字，用 Consolas 兜底）
    FT_ICON,        // 14 Segoe MDL2 Assets
    FT_ICONBIG,     // 18 Segoe MDL2 Assets
    FT_COUNT
};
extern IDWriteTextFormat* g_fmt[FT_COUNT];
void FontsCreate();

// ------------------------------------------------------------------ 对齐
enum { AL_LEFT = 0, AL_CENTER = 1, AL_RIGHT = 2 };
enum { VL_TOP = 0, VL_MIDDLE = 1, VL_BOTTOM = 2 };

// ------------------------------------------------------------------ 全局
extern HINSTANCE g_hInst;
extern HWND      g_hwnd;
extern float     g_scale;      // 物理像素 / DIP
extern int       g_dpi;
extern int       g_winW, g_winH;   // 客户区（DIP）
extern int       g_page;           // 0 启动项 1 磁盘 2 重复文件
extern D2D1_RECT_F g_content;      // 页面可用区域
extern D2D1_RECT_F g_sidebar;

extern ID2D1Factory*       g_d2d;
extern IDWriteFactory*     g_dw;
extern ID2D1HwndRenderTarget* g_rt;

// ------------------------------------------------------------------ 配置
struct Config {
    int page      = 0;
    int theme     = 0;          // 0 深色 1 浅色
    int x         = INT_MIN;
    int y         = INT_MIN;
    int w         = 1320;
    int h         = 840;
    int maximized = 0;
    int showServices = 1;       // 启动项页面是否显示系统服务（默认显示，才看得全）
    int startupFilter = 0;      // 0 全部 1 注册表 2 启动文件夹 3 计划任务 4 服务
    std::wstring diskRoot;      // 磁盘页上次扫描的根
    std::wstring dupRoot;       // 重复文件页上次扫描的根
    int dupMinMB  = 1;
    int dupType   = 0;          // 0 全部 1 图片 2 视频 3 文档 4 音频 5 压缩包
    int dupScope  = 0;          // 0 整台电脑 1..N 指定分区 -1 自定义文件夹
    int dupSkipSys = 1;         // 跳过 Windows / 回收站 / 系统卷信息等目录
};
extern Config g_cfg;
void        ConfigLoad();
void        ConfigSave();
std::wstring ConfigPath();

// ------------------------------------------------------------------ 界面
struct UiBtn {
    D2D1_RECT_F r{};
    std::wstring text;
    int  id      = 0;
    int  kind    = 0;       // 0 普通 1 主按钮 2 危险 3 幽灵(无底)
    bool enabled = true;
    bool active  = false;   // 选中/开关打开
};

struct UiHover {
    int  btn      = 0;
    int  row      = -1;
    int  sub      = -1;
    int  cursor   = 0;      // 0 箭头 1 手型 2 缩放
};

extern UiHover g_hover;
extern std::wstring g_toast;
extern DWORD g_toastUntil;

void Invalidate();
void Refresh();                    // 立即重画
void Toast(const std::wstring& s);
void DbgLog(const wchar_t* fmt, ...);   // 仅当设置环境变量 ASANCLEANUP_DEBUG 时写 data\debug.log
void CursorApply();

// ------------------------------------------------------------------ 绘制工具
void FillRect(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const D2D1_COLOR_F& c);
void FillRRect(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad, const D2D1_COLOR_F& c);
void StrokeRRect(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad,
                 const D2D1_COLOR_F& c, float w = 1.0f);
void DrawLine(ID2D1RenderTarget* rt, float x1, float y1, float x2, float y2,
              const D2D1_COLOR_F& c, float w = 1.0f);
void DrawText(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const std::wstring& s,
              int fmt, const D2D1_COLOR_F& c, int al = AL_LEFT, int vl = VL_MIDDLE);
void DrawTextWrap(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const std::wstring& s,
                  int fmt, const D2D1_COLOR_F& c, int al = AL_LEFT);
void DrawIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const wchar_t* glyph,
              const D2D1_COLOR_F& c, int fmt = FT_ICON, int al = AL_CENTER);
void DrawBtn(ID2D1RenderTarget* rt, const UiBtn& b, bool hover);
void DrawCheck(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, bool on, bool hover);
void DrawBar(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float ratio,
             const D2D1_COLOR_F& fill, const D2D1_COLOR_F& back);
void DrawVScroll(ID2D1RenderTarget* rt, const D2D1_RECT_F& track, float contentH,
                 float viewH, float offset, bool hover);
bool ScrollThumbRect(const D2D1_RECT_F& track, float contentH, float viewH,
                     float offset, D2D1_RECT_F* out);
float ScrollMax(float contentH, float viewH);
void  DrawSpinner(ID2D1RenderTarget* rt, float cx, float cy, float r, float angle);
void  DrawCard(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad = 10.0f);

inline bool InRect(const D2D1_RECT_F& r, float x, float y)
{
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
inline D2D1_RECT_F RectF(float l, float t, float rr, float b)
{
    return D2D1::RectF(l, t, rr, b);
}

// ------------------------------------------------------------------ 工具（util.cpp）
std::wstring Utf8ToWide(const std::string& s);
std::string  WideToUtf8(const std::wstring& s);
std::wstring Trim(const std::wstring& s);
std::wstring Lower(const std::wstring& s);
bool         StartsWithI(const std::wstring& s, const wchar_t* p);
bool         EndsWithI(const std::wstring& s, const wchar_t* p);
std::wstring ReplaceAll(std::wstring s, const std::wstring& from, const std::wstring& to);
std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep);

std::wstring FmtSize(long long bytes);       // 1.23 GB
std::wstring FmtSizeLong(long long bytes);   // 1,234,567,890 字节
std::wstring FmtInt(long long v);            // 1,234
std::wstring FmtPct(double v);               // 12.3%
std::wstring FmtTime(long long ft);          // FILETIME -> 2026-12-29 14:03
std::wstring NowStamp();

bool FileExists(const std::wstring& p);
bool DirExists(const std::wstring& p);
long long FileSize(const std::wstring& p);
std::wstring PathDir(const std::wstring& p);
std::wstring PathFile(const std::wstring& p);
std::wstring PathExt(const std::wstring& p);     // 小写，含点
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring LongPath(const std::wstring& p);    // >250 字符时加 \\?\ 前缀
std::wstring ShortPath(const std::wstring& p);   // 显示用，去掉 \\?\ 前缀
std::wstring ExpandEnv(const std::wstring& p);
std::wstring DriveOf(const std::wstring& p);
std::wstring ShellFolder(int csidl);
std::wstring ExeDir();
std::wstring DataDir();          // exe 目录下的 data，不可写时退到 %LOCALAPPDATA%\AsanCleanup\data

bool  FileReadAll(const std::wstring& p, std::string* out);
bool  FileWriteAll(const std::wstring& p, const std::string& data);
bool  EnsureDir(const std::wstring& p);
bool  IsAdmin();
bool  RelaunchAsAdmin();
std::wstring ExeCompany(const std::wstring& path);   // 文件版本信息里的公司名
std::wstring ExeDescription(const std::wstring& path);
bool  PickFolder(HWND owner, const std::wstring& title, std::wstring* out);
bool  RevealInExplorer(const std::wstring& path, bool select);
bool  MoveToRecycleBin(const std::vector<std::wstring>& paths);   // 返回是否发起成功
bool  DeletePermanent(const std::wstring& path);
bool  RunHidden(const std::wstring& cmdline, DWORD* exitCode);   // 不弹窗跑进程
bool  FormatDriveSpace(const std::wstring& drive, long long* total, long long* freeBytes);
std::vector<std::wstring> ListDrives();
std::wstring DefaultScanRoot();

void  ClipPutText(const std::wstring& s);
bool  ClipGetText(std::wstring* out);

std::wstring HumanCat(int cat);   // 扩展名分类名
int   ExtCat(const std::wstring& ext);
D2D1_COLOR_F CatColor(int cat);

// xxHash64 流式实现，用于重复文件的内容校验
struct Xx64 {
    uint64_t v[4] = { 0, 0, 0, 0 };
    uint64_t total = 0;
    unsigned char buf[32] = { 0 };
    size_t   buflen = 0;
    void Init(uint64_t seed = 0);
    void Update(const void* data, size_t len);
    uint64_t Digest();
};

// ------------------------------------------------------------------ 页面接口
void PageLayout();                 // 计算当前页矩形
void PagePaint(ID2D1RenderTarget* rt);
bool PageClick(float x, float y, bool right);
bool PageDblClick(float x, float y);
void PageMove(float x, float y);
bool PageWheel(float x, float y, int delta);
bool PageKey(int vk, bool ctrl, bool shift);
void PageTick();
void PageActivate();
void PageDeactivate();
bool PageCaptured();               // 正在拖滚动条
void PageDragTo(float x, float y);
void PageRelease(float x, float y);
void PageLeave();
float UiPageHeader(ID2D1RenderTarget* rt, const wchar_t* title, const std::wstring& sub);
int  TextWidthOf(int fmt, const std::wstring& s);
extern bool g_mouseInContent;

// 操作记录（journal.cpp）
// 每条记录落在 data\journal.tsv，用于「第二天回来看一眼」和「是不是反复」的判断
struct JRec {
    std::wstring ts;      // 2026-12-30 09:12:03
    std::wstring action;  // 移出 / 恢复
    std::wstring kind;    // 注册表 / 启动文件夹 / 计划任务 / 服务
    std::wstring name;    // 项目显示名
    std::wstring detail;  // 命令行或路径
    std::wstring result;  // 失败原因；成功时为空
    bool ok = true;
};
void JournalAdd(const std::wstring& action, const std::wstring& kind, const std::wstring& name,
                const std::wstring& detail, bool ok, const std::wstring& err);
void JournalLoad(std::vector<JRec>* out);
std::wstring JournalKey(const std::wstring& kind, const std::wstring& name);
int  JournalRemoveCount(const std::wstring& key);      // 这个项目被成功移出过几次
std::wstring JournalLastRemove(const std::wstring& key);

void JournalLayout();
void JournalPaint(ID2D1RenderTarget* rt);
void JournalActivate();
void JournalMove(float x, float y);
bool JournalWheel(float x, float y, int delta);
bool JournalClick(float x, float y, bool right);
bool JournalCaptured();
void JournalDragTo(float x, float y);
void JournalRelease(float x, float y);

// 启动项（startup.cpp）
void StartupScan();
int  StartupPageCount();
void StartupLayout();
void StartupPaint(ID2D1RenderTarget* rt);
bool StartupClick(float x, float y, bool right);
bool StartupDblClick(float x, float y);
void StartupMove(float x, float y);
bool StartupWheel(float x, float y, int delta);
bool StartupKey(int vk, bool ctrl, bool shift);
void StartupActivate();
void StartupTick();
bool StartupCaptured();
void StartupDragTo(float x, float y);
void StartupRelease(float x, float y);
int  StartupRecurCount();                 // 移出过、现在又出现的项数
std::wstring StartupRecurNames(int maxN); // 上面这些项的名字，逗号分隔

// 磁盘（disk.cpp）
void DiskLayout();
void DiskPaint(ID2D1RenderTarget* rt);
bool DiskClick(float x, float y, bool right);
bool DiskDblClick(float x, float y);
void DiskMove(float x, float y);
bool DiskWheel(float x, float y, int delta);
bool DiskKey(int vk, bool ctrl, bool shift);
void DiskActivate();
void DiskTick();
bool DiskCaptured();
void DiskDragTo(float x, float y);
void DiskRelease(float x, float y);
void DiskStartScan(const std::wstring& root);
void DiskStopScan();
bool DiskBusy();

// 重复文件（dupe.cpp）
void DupLayout();
void DupPaint(ID2D1RenderTarget* rt);
bool DupClick(float x, float y, bool right);
bool DupDblClick(float x, float y);
void DupMove(float x, float y);
bool DupWheel(float x, float y, int delta);
bool DupKey(int vk, bool ctrl, bool shift);
void DupActivate();
void DupTick();
bool DupCaptured();
void DupDragTo(float x, float y);
void DupRelease(float x, float y);
void DupStartScan();
void DupStopScan();
bool DupBusy();

// ------------------------------------------------------------------ 侧栏（ui.cpp）
void SidebarLayout();
void SidebarPaint(ID2D1RenderTarget* rt);
bool SidebarClick(float x, float y);
void SidebarHover(float x, float y);
void SidebarLeaveHover();
void SetPage(int page);