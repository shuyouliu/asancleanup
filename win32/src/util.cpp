// 阿三清理 - 工具函数：字符串、文件、进程、剪贴板、路径、哈希
#include "common.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "shell32.lib")

// ------------------------------------------------------------------ 字符串
std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n);
    return out;
}

std::string WideToUtf8(const std::wstring& s)
{
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring Trim(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

std::wstring Lower(const std::wstring& s)
{
    std::wstring o = s;
    for (auto& c : o) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    return o;
}

bool StartsWithI(const std::wstring& s, const wchar_t* p)
{
    size_t n = wcslen(p);
    if (s.size() < n) return false;
    return _wcsnicmp(s.c_str(), p, n) == 0;
}

bool EndsWithI(const std::wstring& s, const wchar_t* p)
{
    size_t n = wcslen(p);
    if (s.size() < n) return false;
    return _wcsnicmp(s.c_str() + (s.size() - n), p, n) == 0;
}

std::wstring ReplaceAll(std::wstring s, const std::wstring& from, const std::wstring& to)
{
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::wstring::npos)
    {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep)
{
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : s)
    {
        if (c == sep) { out.push_back(cur); cur.clear(); }
        else cur.push_back(c);
    }
    out.push_back(cur);
    return out;
}

// ------------------------------------------------------------------ 数字与时间
std::wstring FmtInt(long long v)
{
    wchar_t buf[64];
    bool neg = v < 0;
    unsigned long long u = neg ? (unsigned long long)(-v) : (unsigned long long)v;
    wchar_t tmp[64];
    int n = 0;
    do { tmp[n++] = (wchar_t)(L'0' + (u % 10)); u /= 10; } while (u);
    int k = 0;
    if (neg) buf[k++] = L'-';
    for (int i = n - 1; i >= 0; --i)
    {
        buf[k++] = tmp[i];
        if (i > 0 && (i % 3) == 0) buf[k++] = L',';
    }
    buf[k] = 0;
    return buf;
}

std::wstring FmtSize(long long bytes)
{
    double v = (double)bytes;
    const wchar_t* unit = L"B";
    if (v >= 1024.0 * 1024 * 1024 * 1024) { v /= 1024.0 * 1024 * 1024 * 1024; unit = L"TB"; }
    else if (v >= 1024.0 * 1024 * 1024)    { v /= 1024.0 * 1024 * 1024; unit = L"GB"; }
    else if (v >= 1024.0 * 1024)           { v /= 1024.0 * 1024; unit = L"MB"; }
    else if (v >= 1024.0)                  { v /= 1024.0; unit = L"KB"; }
    wchar_t buf[64];
    if (v >= 100.0 || unit[0] == L'B') swprintf(buf, 64, L"%.0f %ls", v, unit);
    else if (v >= 10.0)                swprintf(buf, 64, L"%.1f %ls", v, unit);
    else                               swprintf(buf, 64, L"%.2f %ls", v, unit);
    return buf;
}

std::wstring FmtSizeLong(long long bytes)
{
    return FmtInt(bytes) + L" 字节";
}

std::wstring FmtPct(double v)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.1f%%", v);
    return buf;
}

std::wstring FmtTime(long long ft)
{
    if (ft <= 0) return L"—";
    FILETIME f;
    ULARGE_INTEGER u;
    u.QuadPart = (ULONGLONG)ft;
    f.dwLowDateTime = u.LowPart;
    f.dwHighDateTime = u.HighPart;
    FILETIME local;
    FileTimeToLocalFileTime(&f, &local);
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&local, &st)) return L"—";
    wchar_t buf[64];
    swprintf(buf, 64, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return buf;
}

std::wstring NowStamp()
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[64];
    swprintf(buf, 64, L"%04d-%02d-%02d %02d:%02d:%02d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

// ------------------------------------------------------------------ 文件与路径
bool FileExists(const std::wstring& p)
{
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(LongPath(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExists(const std::wstring& p)
{
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(LongPath(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

long long FileSize(const std::wstring& p)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(LongPath(p).c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((long long)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}

std::wstring PathDir(const std::wstring& p)
{
    size_t i = p.find_last_of(L"\\/");
    if (i == std::wstring::npos) return std::wstring();
    if (i == 2 && p.size() > 1 && p[1] == L':') return p.substr(0, 3);
    return p.substr(0, i);
}

std::wstring PathFile(const std::wstring& p)
{
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? p : p.substr(i + 1);
}

std::wstring PathExt(const std::wstring& p)
{
    std::wstring name = PathFile(p);
    size_t i = name.find_last_of(L'.');
    if (i == std::wstring::npos || i == 0) return std::wstring();
    return Lower(name.substr(i));
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b)
{
    if (a.empty()) return b;
    if (b.empty()) return a;
    wchar_t last = a[a.size() - 1];
    if (last == L'\\' || last == L'/') return a + b;
    return a + L"\\" + b;
}

std::wstring LongPath(const std::wstring& p)
{
    if (p.size() < 240) return p;
    if (p.size() >= 4 && p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\') return p;
    if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\') return L"\\\\?\\UNC\\" + p.substr(2);
    return L"\\\\?\\" + p;
}

std::wstring ShortPath(const std::wstring& p)
{
    if (p.size() >= 4 && p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\') return p.substr(4);
    return p;
}

std::wstring ExpandEnv(const std::wstring& p)
{
    wchar_t buf[1024];
    DWORD n = ExpandEnvironmentStringsW(p.c_str(), buf, 1024);
    if (n == 0 || n > 1024) return p;
    return buf;
}

std::wstring DriveOf(const std::wstring& p)
{
    if (p.size() >= 2 && p[1] == L':') return p.substr(0, 2) + L"\\";
    return std::wstring();
}

std::wstring ShellFolder(int csidl)
{
    wchar_t buf[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, buf))) return buf;
    return std::wstring();
}

std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return PathDir(buf);
}

std::wstring DataDir()
{
    static std::wstring cached;
    if (!cached.empty()) return cached;
    std::wstring p = JoinPath(ExeDir(), L"data");
    if (EnsureDir(p))
    {
        std::wstring probe = JoinPath(p, L".wtest");
        HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            CloseHandle(h);
            DeleteFileW(probe.c_str());
            cached = p;
            return cached;
        }
    }
    std::wstring local = ShellFolder(CSIDL_LOCAL_APPDATA);
    if (local.empty()) local = ExeDir();
    p = JoinPath(JoinPath(local, L"AsanCleanup"), L"data");
    EnsureDir(p);
    cached = p;
    return cached;
}

bool FileReadAll(const std::wstring& p, std::string* out)
{
    HANDLE h = CreateFileW(LongPath(p).c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    bool ok = false;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart <= (LONGLONG)64 * 1024 * 1024)
    {
        out->resize((size_t)sz.QuadPart);
        DWORD read = 0;
        if (sz.QuadPart == 0 || (ReadFile(h, &(*out)[0], (DWORD)sz.QuadPart, &read, nullptr) && read == sz.QuadPart))
            ok = true;
    }
    CloseHandle(h);
    return ok;
}

bool FileWriteAll(const std::wstring& p, const std::string& data)
{
    HANDLE h = CreateFileW(LongPath(p).c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = data.empty() || (WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size());
    CloseHandle(h);
    return ok;
}

bool EnsureDir(const std::wstring& p)
{
    if (p.empty() || DirExists(p)) return true;
    std::wstring parent = PathDir(p);
    if (!parent.empty() && parent != p) EnsureDir(parent);
    return CreateDirectoryW(LongPath(p).c_str(), nullptr) != 0 || DirExists(p);
}

// ------------------------------------------------------------------ 权限
bool IsAdmin()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION el{};
    DWORD cb = sizeof(el);
    bool admin = false;
    if (GetTokenInformation(token, TokenElevation, &el, sizeof(el), &cb)) admin = el.TokenIsElevated != 0;
    CloseHandle(token);
    return admin;
}

bool RelaunchAsAdmin()
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.nShow = SW_SHOWNORMAL;
    sei.fMask = SEE_MASK_NOASYNC;
    if (!ShellExecuteExW(&sei)) return false;
    return true;
}

// ------------------------------------------------------------------ 版本信息
static std::wstring VerField(const std::wstring& path, const wchar_t* field)
{
    DWORD dummy = 0;
    DWORD size = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (!size) return std::wstring();
    std::vector<unsigned char> buf(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, buf.data())) return std::wstring();
    struct LANGANDCODEPAGE { WORD language; WORD codePage; } *lp = nullptr;
    UINT cb = 0;
    if (!VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&lp, &cb) || cb < sizeof(*lp))
        return std::wstring();
    wchar_t sub[128];
    swprintf(sub, 128, L"\\StringFileInfo\\%04x%04x\\%ls", lp[0].language, lp[0].codePage, field);
    wchar_t* val = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), sub, (void**)&val, &len) || !val || len == 0) return std::wstring();
    return Trim(val);
}

std::wstring ExeCompany(const std::wstring& path)
{
    if (!FileExists(path)) return std::wstring();
    return VerField(path, L"CompanyName");
}

std::wstring ExeDescription(const std::wstring& path)
{
    if (!FileExists(path)) return std::wstring();
    return VerField(path, L"FileDescription");
}

// ------------------------------------------------------------------ 目录选择
bool PickFolder(HWND owner, const std::wstring& title, std::wstring* out)
{
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dlg))))
        return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (!title.empty()) dlg->SetTitle(title.c_str());
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner)))
    {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)))
        {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                *out = path;
                CoTaskMemFree(path);
                ok = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

bool RevealInExplorer(const std::wstring& path, bool select)
{
    std::wstring p = ShortPath(path);
    if (p.empty()) return false;
    if (select && FileExists(p))
    {
        std::wstring args = L"/select,\"" + p + L"\"";
        return (INT_PTR)ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL) > 32;
    }
    return (INT_PTR)ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL) > 32;
}

// ------------------------------------------------------------------ 删除
bool MoveToRecycleBin(const std::vector<std::wstring>& paths)
{
    if (paths.empty()) return false;
    std::wstring list;
    for (auto& p : paths)
    {
        std::wstring s = ShortPath(p);
        if (s.empty()) continue;
        list += s;
        list.push_back(L'\0');
    }
    if (list.empty()) return false;
    list.push_back(L'\0');

    std::vector<wchar_t> buf(list.begin(), list.end());
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = buf.data();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    int rc = SHFileOperationW(&op);
    return rc == 0 && !op.fAnyOperationsAborted;
}

bool DeletePermanent(const std::wstring& path)
{
    std::wstring s = ShortPath(path);
    if (s.empty()) return false;
    std::vector<wchar_t> buf(s.begin(), s.end());
    buf.push_back(L'\0');
    buf.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = buf.data();
    op.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    int rc = SHFileOperationW(&op);
    return rc == 0 && !op.fAnyOperationsAborted && !FileExists(s) && !DirExists(s);
}

// ------------------------------------------------------------------ 进程
bool RunHidden(const std::wstring& cmdline, DWORD* exitCode)
{
    std::wstring cmd = cmdline;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (!ok) return false;
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (exitCode) *exitCode = code;
    return true;
}

// ------------------------------------------------------------------ 磁盘空间
bool FormatDriveSpace(const std::wstring& drive, long long* total, long long* freeBytes)
{
    ULARGE_INTEGER avail{}, tot{}, freeb{};
    std::wstring root = drive;
    if (root.empty()) return false;
    if (root.size() == 2 && root[1] == L':') root += L"\\";
    if (!GetDiskFreeSpaceExW(root.c_str(), &avail, &tot, &freeb)) return false;
    if (total) *total = (long long)tot.QuadPart;
    if (freeBytes) *freeBytes = (long long)freeb.QuadPart;
    return true;
}

std::vector<std::wstring> ListDrives()
{
    std::vector<std::wstring> out;
    wchar_t buf[512];
    DWORD n = GetLogicalDriveStringsW(511, buf);
    for (DWORD i = 0; i < n;)
    {
        std::wstring root = buf + i;
        i += (DWORD)root.size() + 1;
        UINT type = GetDriveTypeW(root.c_str());
        if (type == DRIVE_FIXED)
            out.push_back(root);
        else if (type == DRIVE_REMOVABLE)
        {
            wchar_t fs[32] = { 0 };
            if (GetVolumeInformationW(root.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fs, 32))
                out.push_back(root);
        }
    }
    return out;
}

std::wstring DefaultScanRoot()
{
    wchar_t win[MAX_PATH];
    if (GetWindowsDirectoryW(win, MAX_PATH))
    {
        std::wstring d = DriveOf(win);
        if (!d.empty()) return d;
    }
    return L"C:\\";
}

// ------------------------------------------------------------------ 剪贴板
void ClipPutText(const std::wstring& s)
{
    if (!OpenClipboard(g_hwnd)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (h)
    {
        void* p = GlobalLock(h);
        if (p)
        {
            memcpy(p, s.c_str(), bytes);
            GlobalUnlock(h);
            SetClipboardData(CF_UNICODETEXT, h);
        }
    }
    CloseClipboard();
}

bool ClipGetText(std::wstring* out)
{
    if (!OpenClipboard(g_hwnd)) return false;
    bool ok = false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h)
    {
        const wchar_t* p = (const wchar_t*)GlobalLock(h);
        if (p)
        {
            *out = p;
            GlobalUnlock(h);
            ok = true;
        }
    }
    CloseClipboard();
    return ok;
}

// ------------------------------------------------------------------ 扩展名分类
int ExtCat(const std::wstring& ext)
{
    static const wchar_t* video[] = { L".mp4", L".mkv", L".avi", L".mov", L".wmv", L".flv",
                                      L".ts", L".m4v", L".mpg", L".mpeg", L".webm", L".rmvb", nullptr };
    static const wchar_t* image[] = { L".jpg", L".jpeg", L".png", L".gif", L".bmp", L".webp",
                                      L".tif", L".tiff", L".heic", L".raw", L".psd", L".svg", nullptr };
    static const wchar_t* audio[] = { L".mp3", L".wav", L".flac", L".aac", L".m4a", L".ogg",
                                      L".wma", L".ape", L".opus", nullptr };
    static const wchar_t* doc[]   = { L".doc", L".docx", L".xls", L".xlsx", L".ppt", L".pptx",
                                      L".pdf", L".txt", L".md", L".csv", L".rtf", L".one",
                                      L".epub", L".ofd", nullptr };
    static const wchar_t* arc[]   = { L".zip", L".rar", L".7z", L".tar", L".gz", L".bz2",
                                      L".xz", L".iso", L".cab", L".zst", nullptr };
    static const wchar_t* app[]   = { L".exe", L".dll", L".msi", L".sys", L".ocx", L".msix",
                                      L".appx", L".jar", L".so", nullptr };
    static const wchar_t* temp[]  = { L".tmp", L".temp", L".log", L".bak", L".dmp", L".old",
                                      L".chk", L".cache", L".etl", nullptr };

    auto in = [&](const wchar_t** list) {
        for (int i = 0; list[i]; ++i) if (ext == list[i]) return true;
        return false;
    };
    if (in(video)) return 1;
    if (in(image)) return 2;
    if (in(audio)) return 3;
    if (in(doc))   return 4;
    if (in(arc))   return 5;
    if (in(app))   return 6;
    if (in(temp))  return 7;
    return 0;
}

std::wstring HumanCat(int cat)
{
    switch (cat)
    {
    case 1: return L"视频";
    case 2: return L"图片";
    case 3: return L"音频";
    case 4: return L"文档";
    case 5: return L"压缩包";
    case 6: return L"程序";
    case 7: return L"临时/缓存";
    default: return L"其他";
    }
}

D2D1_COLOR_F CatColor(int cat)
{
    switch (cat)
    {
    case 1: return Rgb(214, 106, 84);
    case 2: return Rgb(210, 158, 63);
    case 3: return Rgb(142, 123, 214);
    case 4: return Rgb(79, 152, 218);
    case 5: return Rgb(74, 168, 132);
    case 6: return Rgb(112, 126, 138);
    case 7: return Rgb(192, 92, 126);
    default: return Rgb(96, 110, 118);
    }
}

// ------------------------------------------------------------------ xxHash64
static const uint64_t XP1 = 11400714785074694791ULL;
static const uint64_t XP2 = 14029467366897019727ULL;
static const uint64_t XP3 = 1609587929392839161ULL;
static const uint64_t XP4 = 9650029242287828579ULL;
static const uint64_t XP5 = 2870177450012600261ULL;

static inline uint64_t Rotl64(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static inline uint64_t Read64(const unsigned char* p) { uint64_t v; memcpy(&v, p, 8); return v; }
static inline uint32_t Read32(const unsigned char* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline uint64_t XRound(uint64_t acc, uint64_t input)
{
    acc += input * XP2;
    acc = Rotl64(acc, 31);
    acc *= XP1;
    return acc;
}
static inline uint64_t XMerge(uint64_t acc, uint64_t val)
{
    val = XRound(0, val);
    acc ^= val;
    acc = acc * XP1 + XP4;
    return acc;
}

void Xx64::Init(uint64_t seed)
{
    v[0] = seed + XP1 + XP2;
    v[1] = seed + XP2;
    v[2] = seed;
    v[3] = seed - XP1;
    total = 0;
    buflen = 0;
}

void Xx64::Update(const void* data, size_t len)
{
    const unsigned char* p = (const unsigned char*)data;
    total += len;

    if (buflen + len < 32)
    {
        memcpy(buf + buflen, p, len);
        buflen += len;
        return;
    }
    if (buflen)
    {
        size_t need = 32 - buflen;
        memcpy(buf + buflen, p, need);
        p += need;
        len -= need;
        v[0] = XRound(v[0], Read64(buf));
        v[1] = XRound(v[1], Read64(buf + 8));
        v[2] = XRound(v[2], Read64(buf + 16));
        v[3] = XRound(v[3], Read64(buf + 24));
        buflen = 0;
    }
    while (len >= 32)
    {
        v[0] = XRound(v[0], Read64(p));
        v[1] = XRound(v[1], Read64(p + 8));
        v[2] = XRound(v[2], Read64(p + 16));
        v[3] = XRound(v[3], Read64(p + 24));
        p += 32;
        len -= 32;
    }
    if (len)
    {
        memcpy(buf, p, len);
        buflen = len;
    }
}

uint64_t Xx64::Digest()
{
    uint64_t h;
    if (total >= 32)
    {
        h = Rotl64(v[0], 1) + Rotl64(v[1], 7) + Rotl64(v[2], 12) + Rotl64(v[3], 18);
        h = XMerge(h, v[0]);
        h = XMerge(h, v[1]);
        h = XMerge(h, v[2]);
        h = XMerge(h, v[3]);
    }
    else
    {
        h = XP5;
    }
    h += total;

    const unsigned char* p = buf;
    size_t remaining = buflen;
    while (remaining >= 8)
    {
        h ^= XRound(0, Read64(p));
        h = Rotl64(h, 27) * XP1 + XP4;
        p += 8;
        remaining -= 8;
    }
    if (remaining >= 4)
    {
        h ^= (uint64_t)Read32(p) * XP1;
        h = Rotl64(h, 23) * XP2 + XP3;
        p += 4;
        remaining -= 4;
    }
    while (remaining > 0)
    {
        h ^= (*p) * XP5;
        h = Rotl64(h, 11) * XP1;
        ++p;
        --remaining;
    }

    h ^= h >> 33;
    h *= XP2;
    h ^= h >> 29;
    h *= XP3;
    h ^= h >> 32;
    return h;
}