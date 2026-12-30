// 阿三清理 - 启动项：扫描 注册表 Run/RunOnce、启动文件夹、登录触发的计划任务、自动启动服务
// 所有改动都先备份，用户随时能恢复；永久删除需要二次确认。
#include "common.h"
#include <shobjidl.h>
#include <shellapi.h>
#include <winsvc.h>
#include <tlhelp32.h>
#include <shlwapi.h>
#include <cstdio>
#include <algorithm>

// ------------------------------------------------------------------ 数据
enum { SK_RUN = 0, SK_FOLDER, SK_TASK, SK_SERVICE };

// 与操作记录里的「类型」列保持同一套叫法，才能对上账
static const wchar_t* KindCn(int kind)
{
    switch (kind)
    {
    case SK_FOLDER:  return L"启动文件夹";
    case SK_TASK:    return L"计划任务";
    case SK_SERVICE: return L"服务";
    }
    return L"注册表";
}

struct SItem {
    std::wstring id;
    std::wstring name;
    std::wstring cmd;
    std::wstring exe;
    std::wstring publisher;
    std::wstring source;
    std::wstring keyPath;
    std::wstring valueName;
    std::wstring filePath;
    std::wstring taskName;
    std::wstring svcName;
    int  kind      = SK_RUN;
    int  hive      = 0;          // 0 HKCU 1 HKLM
    int  view      = 0;          // 0 64 位视图 1 32 位视图
    DWORD regType  = REG_SZ;
    bool exists    = true;       // 目标文件/项还在
    bool enabled   = true;
    bool needsAdmin = false;
    bool backupOnly = false;     // 是我们移出的，可以从备份里恢复
    bool selected  = false;
    bool running   = false;      // 相关的进程/服务现在是否在跑
    std::wstring descr;          // 这是干什么的
    int  advice    = 0;          // 0 看需求 / 1 可移出 / 2 建议保留 / 3 系统级慎动
    int  recurs    = 0;          // 被我们成功移出过几次，>0 且现在还在 = 又回来了
};

struct BRec {
    int kind = SK_RUN;
    int hive = 0;
    int view = 0;
    DWORD type = REG_SZ;
    int origStart = 2;
    std::wstring keyPath, valueName, data, filePath, backupPath, taskName, svcName, when;
};

static std::vector<SItem> g_items;
static std::vector<BRec>  g_bak;
static std::vector<int>   g_view;     // 过滤后的下标
static int   g_selCount = 0;
static float g_scroll = 0;
static int   g_hoverRow = -1;
static int   g_hoverBtn = 0;
static bool  g_dragScroll = false;
static float g_dragY0 = 0, g_dragOff0 = 0;
static std::wstring g_scanMsg = L"未扫描";

static D2D1_RECT_F g_list{}, g_track{};
static std::vector<UiBtn> g_topBtns, g_botBtns;
static std::vector<D2D1_RECT_F> g_chips;
static std::vector<std::wstring> g_chipNames;
static std::vector<D2D1_RECT_F> g_rowActs;   // 与可见行一一对应
static std::vector<int>        g_rowIdx;
static int   g_focusRow = -1;               // 详情条正在说明哪一行
static D2D1_RECT_F g_detail{};

// ------------------------------------------------------------------ 备份文件
static std::wstring BakPath()
{
    return JoinPath(DataDir(), L"startup-backup.tsv");
}

static std::wstring Esc(const std::wstring& s)
{
    std::wstring o;
    o.reserve(s.size());
    for (wchar_t c : s)
    {
        if (c == L'\\') o += L"\\\\";
        else if (c == L'\t') o += L"\\t";
        else if (c == L'\n') o += L"\\n";
        else if (c == L'\r') continue;
        else o.push_back(c);
    }
    return o;
}

static std::wstring Unesc(const std::wstring& s)
{
    std::wstring o;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == L'\\' && i + 1 < s.size())
        {
            wchar_t n = s[++i];
            if (n == L't') o.push_back(L'\t');
            else if (n == L'n') o.push_back(L'\n');
            else o.push_back(n);
        }
        else o.push_back(s[i]);
    }
    return o;
}

static void BakLoad()
{
    g_bak.clear();
    std::string raw;
    if (!FileReadAll(BakPath(), &raw)) return;
    std::wstring text = Utf8ToWide(raw);
    for (auto& line : Split(text, L'\n'))
    {
        if (line.empty()) continue;
        std::vector<std::wstring> f = Split(line, L'\t');
        if (f.size() < 12) continue;
        BRec r;
        r.kind = _wtoi(f[0].c_str());
        r.hive = _wtoi(f[1].c_str());
        r.view = _wtoi(f[2].c_str());
        r.type = (DWORD)_wtoi(f[3].c_str());
        r.origStart = _wtoi(f[4].c_str());
        r.keyPath = Unesc(f[5]);
        r.valueName = Unesc(f[6]);
        r.data = Unesc(f[7]);
        r.filePath = Unesc(f[8]);
        r.backupPath = Unesc(f[9]);
        r.taskName = Unesc(f[10]);
        r.svcName = Unesc(f[11]);
        if (f.size() > 12) r.when = Unesc(f[12]);
        g_bak.push_back(r);
    }
}

static void BakSave()
{
    std::wstring out;
    for (auto& r : g_bak)
    {
        wchar_t head[128];
        swprintf(head, 128, L"%d\t%d\t%d\t%u\t%d\t", r.kind, r.hive, r.view, (unsigned)r.type, r.origStart);
        out += head;
        out += Esc(r.keyPath) + L"\t" + Esc(r.valueName) + L"\t" + Esc(r.data) + L"\t" +
               Esc(r.filePath) + L"\t" + Esc(r.backupPath) + L"\t" + Esc(r.taskName) + L"\t" +
               Esc(r.svcName) + L"\t" + Esc(r.when) + L"\n";
    }
    EnsureDir(DataDir());
    FileWriteAll(BakPath(), WideToUtf8(out));
}

static std::wstring ItemId(const SItem& it)
{
    wchar_t buf[64];
    switch (it.kind)
    {
    case SK_RUN:
        swprintf(buf, 64, L"R|%d|%d|", it.hive, it.view);
        return std::wstring(buf) + it.keyPath + L"|" + it.valueName;
    case SK_FOLDER:
        return L"F|" + Lower(it.filePath);
    case SK_TASK:
        return L"T|" + Lower(it.taskName);
    default:
        return L"S|" + Lower(it.svcName);
    }
}

// ------------------------------------------------------------------ 命令解析
static std::wstring ExtractExe(const std::wstring& cmd)
{
    std::wstring s = Trim(cmd);
    if (s.empty()) return std::wstring();
    if (s[0] == L'"')
    {
        size_t e = s.find(L'"', 1);
        if (e != std::wstring::npos) return s.substr(1, e - 1);
        return s.substr(1);
    }
    std::wstring low = Lower(s);
    size_t best = std::wstring::npos;
    size_t len = 0;
    const wchar_t* exts[] = { L".exe", L".com", L".bat", L".cmd", L".lnk", L".url", nullptr };
    for (int i = 0; exts[i]; ++i)
    {
        size_t p = low.find(exts[i]);
        if (p != std::wstring::npos)
        {
            size_t end = p + wcslen(exts[i]);
            if (best == std::wstring::npos || end < best)
            {
                best = end;
                len = end;
            }
        }
    }
    if (best != std::wstring::npos) return s.substr(0, len);
    size_t sp = s.find(L' ');
    return sp == std::wstring::npos ? s : s.substr(0, sp);
}

static bool ResolveLnk(const std::wstring& lnk, std::wstring* target, std::wstring* args)
{
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl))))
        return false;
    IPersistFile* pf = nullptr;
    if (FAILED(sl->QueryInterface(IID_PPV_ARGS(&pf))))
    {
        sl->Release();
        return false;
    }
    bool ok = false;
    if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ)))
    {
        wchar_t buf[1024];
        WIN32_FIND_DATAW fd;
        if (SUCCEEDED(sl->GetPath(buf, 1024, &fd, SLGP_UNCPRIORITY)) && buf[0])
        {
            *target = buf;
            ok = true;
        }
        if (SUCCEEDED(sl->GetArguments(buf, 1024))) *args = buf;
    }
    pf->Release();
    sl->Release();
    return ok;
}

// ------------------------------------------------------------------ 扫描
// ------------------------------------------------------ 这是干什么的 / 能不能移出
// 内置一份常见程序的说明表：名字里含 key，就用这句说明和建议
struct KEntry { const wchar_t* key; const wchar_t* what; int advice; };

// advice: 1 可以移出  2 建议保留  3 系统级，慎动  0 看需求
static const KEntry kKnow[] = {
    { L"kepserverex", L"KEPServerEX 工业通讯服务，给上位机/PLC 做 OPC 数据采集。查数、连设备都要它。", 2 },
    { L"kepserver",   L"KEPServerEX 工业通讯服务，给上位机/PLC 做 OPC 数据采集。", 2 },
    { L"kepware",     L"Kepware 工业通讯组件，工程机常驻。", 2 },
    { L"atrust",      L"深信服零信任 VPN 客户端，连公司内网才需要。", 0 },
    { L"sangfor",     L"深信服相关组件，连公司内网才需要。", 0 },
    { L"awesun",      L"向日葵远程控制，需要远程办公就留着。", 0 },
    { L"sunlogin",    L"向日葵远程控制，需要远程办公就留着。", 0 },
    { L"gameviewer",  L"游戏远程串流服务，不串流时可以移出。", 1 },
    { L"flexnet",     L"FlexNet 授权服务，工业软件/CAD 的许可证管理，用那些软件就得留。", 2 },
    { L"lmadmin",     L"FlexNet 授权管理端，许可证服务器。", 2 },
    { L"eaio_service",L"网易/EA 类游戏反作弊或加速的常驻服务，不玩对应游戏可移出。", 1 },
    { L"securityhealth", L"Windows 安全中心托盘程序，建议保留。", 3 },
    { L"onedrive",    L"微软 OneDrive 网盘同步，不用就移出。", 1 },
    { L"jusched",     L"Java 更新检查程序，可移出，需要时手动更新。", 1 },
    { L"sunjavaupdate", L"Java 更新检查程序，可移出。", 1 },
    { L"intelgraphics", L"Intel 显卡控制面板，一般保留。", 2 },
    { L"igfxtray",    L"Intel 显卡托盘图标，可移出。", 1 },
    { L"realtek",     L"声卡/网卡驱动配套程序，建议保留。", 2 },
    { L"nvidia",      L"NVIDIA 显卡相关组件，建议保留。", 2 },
    { L"doubao",      L"豆包客户端，自启只是为了快一点，可以移出后手动打开。", 1 },
    { L"wechat",      L"微信，自启非必需，可移出后手动打开。", 1 },
    { L"weixin",      L"微信，自启非必需。", 1 },
    { L"dingtalk",    L"钉钉，自启非必需。", 1 },
    { L"feishu",      L"飞书，自启非必需。", 1 },
    { L"lark",        L"飞书，自启非必需。", 1 },
    { L"qq",          L"QQ 相关组件，自启非必需。", 1 },
    { L"steam",       L"Steam 游戏平台，自启非必需。", 1 },
    { L"epicgames",   L"Epic 游戏平台，自启非必需。", 1 },
    { L"vmware",      L"VMware 虚拟机网络/授权服务，不用虚拟机可移出。", 0 },
    { L"virtualbox",  L"VirtualBox 虚拟机驱动服务，不用虚拟机可移出。", 0 },
    { L"docker",      L"Docker 容器后台，不用容器可移出。", 0 },
    { L"wsl",         L"WSL 子系统相关组件，不用 Linux 子系统可移出。", 0 },
    { L"mysql",       L"MySQL 数据库服务，有项目在用就保留。", 2 },
    { L"postgres",    L"PostgreSQL 数据库服务，有项目在用就保留。", 2 },
    { L"sqlserver",   L"SQL Server 数据库服务，有项目在用就保留。", 2 },
    { L"tomcat",      L"Tomcat Web 服务，有项目在用就保留。", 2 },
    { L"nginx",       L"Nginx Web 服务，有项目在用就保留。", 2 },
    { L"clash",       L"代理客户端，需要时才开。", 1 },
    { L"v2ray",       L"代理客户端，需要时才开。", 1 },
    { L"singbox",     L"代理客户端，需要时才开。", 1 },
    { L"update",      L"某个软件的自动更新程序，移出不影响软件本身，需要时手动更新。", 1 },
    { L"updater",     L"某个软件的自动更新程序，移出不影响软件本身。", 1 },
    { L"hvigor",      L"鸿蒙 DevEco 构建守护进程，不开发鸿蒙可移出。", 1 },
    { L"deveco",      L"鸿蒙 DevEco Studio 相关组件。", 0 },
    { L"jetbrains",   L"JetBrains 工具箱/授权服务，不用 IDE 时可移出。", 0 },
    { L"qoder",       L"Qoder 编辑器相关组件。", 0 },
    { L"powertoys",   L"微软 PowerToys 工具集，自启非必需。", 1 },
    { L"acrobat",     L"Adobe Acrobat 更新/助手，可移出。", 1 },
    { L"adobe",       L"Adobe 相关组件，多为更新助手，可移出。", 1 },
    { L"baidunetdisk",L"百度网盘，自启非必需。", 1 },
    { L"aliyundrive", L"阿里云盘，自启非必需。", 1 },
    { L"thunder",     L"迅雷下载，自启非必需。", 1 },
    { L"wps",         L"WPS 办公组件，自启非必需。", 1 },
    { L"office",      L"Office 相关组件，自启非必需。", 1 },
    { L"teams",       L"Teams，自启非必需。", 1 },
    { L"zoom",        L"Zoom，自启非必需。", 1 },
};

static std::vector<std::wstring> g_procs;

static void LoadProcs()
{
    g_procs.clear();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe))
    {
        do
        {
            std::wstring n = Lower(pe.szExeFile);
            if (!n.empty()) g_procs.push_back(n);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

static bool ProcRunning(const std::wstring& exe)
{
    if (exe.empty()) return false;
    size_t p = exe.find_last_of(L'\\');
    std::wstring base = Lower(p == std::wstring::npos ? exe : exe.substr(p + 1));
    if (base.empty()) return false;
    for (auto& n : g_procs) if (n == base) return true;
    return false;
}

static bool ServiceRunning(const std::wstring& name)
{
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    bool on = false;
    SC_HANDLE s = OpenServiceW(scm, name.c_str(), SERVICE_QUERY_STATUS);
    if (s)
    {
        SERVICE_STATUS_PROCESS st;
        DWORD need = 0;
        if (QueryServiceStatusEx(s, SC_STATUS_PROCESS_INFO, (LPBYTE)&st, sizeof(st), &need))
            on = (st.dwCurrentState == SERVICE_RUNNING || st.dwCurrentState == SERVICE_START_PENDING);
        CloseServiceHandle(s);
    }
    CloseServiceHandle(scm);
    return on;
}

// "@%SystemRoot%\system32\xxx.dll,-100" 这种资源串要解一下才能给人看
static std::wstring ResolveIndirect(const std::wstring& s)
{
    if (s.empty()) return s;
    if (s[0] != L'@') return s;
    wchar_t buf[1024] = { 0 };
    if (SUCCEEDED(SHLoadIndirectString(s.c_str(), buf, 1024, nullptr))) return Trim(buf);
    return std::wstring();
}

static std::wstring ServiceDescr(const std::wstring& name)
{
    std::wstring sub = L"SYSTEM\\CurrentControlSet\\Services\\" + name;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS)
        return std::wstring();
    wchar_t buf[2048] = { 0 };
    DWORD cb = sizeof(buf), type = 0;
    std::wstring out;
    if (RegQueryValueExW(k, L"Description", nullptr, &type, (BYTE*)buf, &cb) == ERROR_SUCCESS && cb > 2)
        out = ResolveIndirect(Trim(buf));
    RegCloseKey(k);
    return out;
}

static void DescribeAll()
{
    LoadProcs();
    for (auto& it : g_items)
    {
        // 1) 现在在不在跑
        if (it.kind == SK_SERVICE)
            it.running = it.backupOnly ? false : ServiceRunning(it.svcName);
        else
            it.running = it.backupOnly ? false : ProcRunning(it.exe);

        // 2) 内置说明表
        std::wstring hay = Lower(it.name + L"|" + it.valueName + L"|" + it.svcName + L"|" + it.exe);
        for (int i = 0; i < (int)(sizeof(kKnow) / sizeof(kKnow[0])); ++i)
        {
            if (hay.find(kKnow[i].key) == std::wstring::npos) continue;
            it.descr = kKnow[i].what;
            it.advice = kKnow[i].advice;
            break;
        }

        // 3) 服务/任务自带的官方说明，补在后面（只要中文的，英文原文照抄反而看不懂）
        if (it.kind == SK_SERVICE)
        {
            std::wstring d = ServiceDescr(it.svcName);
            bool cjk = false;
            for (wchar_t ch : d) if (ch >= 0x4E00 && ch <= 0x9FFF) { cjk = true; break; }
            if (cjk && !d.empty())
            {
                if (it.descr.empty()) it.descr = d;
                else if (it.descr.find(d) == std::wstring::npos && d.size() < 120)
                    it.descr += L"（" + d + L"）";
            }
        }

        // 4) 还是没有，就用文件自身的产品描述
        if (it.descr.empty() && !it.exe.empty() && FileExists(it.exe))
            it.descr = ExeDescription(it.exe);

        if (it.descr.empty())
        {
            switch (it.kind)
            {
            case SK_RUN:     it.descr = L"写在这两个 Run 键里的程序，登录 Windows 时自动启动。"; break;
            case SK_FOLDER:  it.descr = L"启动文件夹里的快捷方式，登录 Windows 时自动运行。"; break;
            case SK_TASK:    it.descr = L"计划任务，在用户登录或系统开机时触发。"; break;
            case SK_SERVICE: it.descr = L"随系统自动启动的后台服务，没有界面。"; break;
            }
        }

        // 5) 文件都没了，直接建议清掉
        if (!it.exists && !it.backupOnly) it.advice = 1;
    }
}

static void AddItem(SItem&& it)
{
    it.id = ItemId(it);
    if (!it.exe.empty() && FileExists(it.exe))
        it.publisher = ExeCompany(it.exe);
    g_items.push_back(std::move(it));
}

static void ScanRunKey(HKEY root, const wchar_t* sub, REGSAM view, int hiveTag, bool once)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ | view, &k) != ERROR_SUCCESS) return;

    std::vector<wchar_t> name(1024);
    std::vector<BYTE> data(65536);
    for (DWORD i = 0;; ++i)
    {
        DWORD nlen = (DWORD)name.size();
        DWORD dlen = (DWORD)data.size();
        DWORD type = 0;
        LONG r = RegEnumValueW(k, i, name.data(), &nlen, nullptr, &type, data.data(), &dlen);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;

        std::wstring cmd;
        if ((type == REG_SZ || type == REG_EXPAND_SZ) && dlen >= sizeof(wchar_t))
            cmd = std::wstring((wchar_t*)data.data(), dlen / sizeof(wchar_t) - 1);
        else if (type == REG_MULTI_SZ && dlen >= sizeof(wchar_t))
            cmd = (wchar_t*)data.data();
        else
            continue;
        cmd = Trim(cmd);
        if (cmd.empty()) continue;

        SItem it;
        it.kind = SK_RUN;
        it.hive = hiveTag;
        it.view = (view == KEY_WOW64_32KEY) ? 1 : 0;
        it.keyPath = sub;
        it.valueName = name.data();
        it.name = it.valueName;
        it.cmd = ExpandEnv(cmd);
        it.regType = type;
        it.exe = ExtractExe(it.cmd);
        it.source = (hiveTag == 0 ? L"HKCU\\" : L"HKLM\\") + it.keyPath;
        if (it.view == 1) it.source += L" (32位)";
        it.exists = it.exe.empty() ? true : FileExists(it.exe);
        it.needsAdmin = (hiveTag == 1);
        if (once) it.source += L" · 仅运行一次";
        AddItem(std::move(it));
    }
    RegCloseKey(k);
}

static void ScanStartupFolder(const std::wstring& dir, const wchar_t* label)
{
    if (dir.empty()) return;
    std::wstring pattern = JoinPath(dir, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(LongPath(pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0) continue;
        std::wstring full = JoinPath(dir, fd.cFileName);
        SItem it;
        it.kind = SK_FOLDER;
        it.filePath = full;
        it.name = PathFile(full);
        size_t dot = it.name.find_last_of(L'.');
        if (dot != std::wstring::npos) it.name = it.name.substr(0, dot);
        it.source = label;
        it.cmd.clear();
        if (EndsWithI(full, L".lnk"))
        {
            std::wstring target, args;
            if (ResolveLnk(full, &target, &args))
            {
                it.cmd = L"\"" + target + L"\"";
                if (!args.empty()) it.cmd += L" " + args;
                it.exe = target;
            }
        }
        else
        {
            it.exe = full;
            it.cmd = full;
        }
        it.exists = it.exe.empty() ? true : FileExists(it.exe);
        it.needsAdmin = StartsWithI(full, L"C:\\ProgramData");
        AddItem(std::move(it));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static bool XmlField(const std::wstring& xml, const wchar_t* tag, std::wstring* out)
{
    std::wstring open = std::wstring(L"<") + tag + L">";
    std::wstring close = std::wstring(L"</") + tag + L">";
    size_t a = xml.find(open);
    if (a == std::wstring::npos) return false;
    a += open.size();
    size_t b = xml.find(close, a);
    if (b == std::wstring::npos) return false;
    *out = xml.substr(a, b - a);
    return true;
}

static void ScanTasksDir(const std::wstring& dir, const std::wstring& prefix)
{
    std::wstring pattern = JoinPath(dir, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(LongPath(pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (fd.cFileName[0] == L'.') continue;
        std::wstring full = JoinPath(dir, fd.cFileName);
        std::wstring rel = prefix.empty() ? fd.cFileName : prefix + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            ScanTasksDir(full, rel);
            continue;
        }

        std::string raw;
        if (!FileReadAll(full, &raw) || raw.size() < 20) continue;
        std::wstring xml;
        if ((unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE)
            xml.assign((const wchar_t*)(raw.data() + 2), (raw.size() - 2) / sizeof(wchar_t));
        else
            xml = Utf8ToWide(raw);

        if (xml.find(L"<LogonTrigger") == std::wstring::npos &&
            xml.find(L"<BootTrigger") == std::wstring::npos) continue;

        std::wstring command;
        if (!XmlField(xml, L"Command", &command)) continue;
        command = Trim(command);
        if (command.empty()) continue;
        std::wstring lowCmd = Lower(command);
        // 系统自带任务太多，默认只列第三方
        if (StartsWithI(lowCmd, L"c:\\windows\\") || StartsWithI(lowCmd, L"%windir%") ||
            StartsWithI(lowCmd, L"\"c:\\windows\\"))
            continue;

        SItem it;
        it.kind = SK_TASK;
        it.taskName = rel;
        it.name = rel;
        size_t pos = it.name.find_last_of(L'\\');
        if (pos != std::wstring::npos) it.name = it.name.substr(pos + 1);
        std::wstring args;
        XmlField(xml, L"Arguments", &args);
        it.cmd = L"\"" + command + L"\"";
        if (!args.empty()) it.cmd += L" " + args;
        it.exe = ExpandEnv(command);
        it.source = L"计划任务 · " + rel;
        it.exists = FileExists(it.exe);
        it.needsAdmin = true;
        std::wstring td;
        if (XmlField(xml, L"Description", &td)) it.descr = Trim(td);
        std::wstring en;
        it.enabled = !(XmlField(xml, L"Enabled", &en) && Trim(en) == L"false");
        AddItem(std::move(it));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void ScanServices()
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services", 0,
                      KEY_READ, &k) != ERROR_SUCCESS)
        return;
    wchar_t name[512];
    for (DWORD i = 0;; ++i)
    {
        DWORD nlen = 512;
        if (RegEnumKeyExW(k, i, name, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        HKEY s = nullptr;
        if (RegOpenKeyExW(k, name, 0, KEY_READ, &s) != ERROR_SUCCESS) continue;
        DWORD start = 4, type = 0, sz = sizeof(DWORD);
        RegQueryValueExW(s, L"Start", nullptr, nullptr, (BYTE*)&start, &sz);
        sz = sizeof(DWORD);
        RegQueryValueExW(s, L"Type", nullptr, nullptr, (BYTE*)&type, &sz);
        // 只要自动启动的 win32 服务；内核驱动 / 文件系统驱动（type 0x1、0x2）一律不碰
        if (start != 2 || (type & 0x30) == 0) { RegCloseKey(s); continue; }

        wchar_t img[2048] = { 0 };
        DWORD cb = sizeof(img);
        RegQueryValueExW(s, L"ImagePath", nullptr, nullptr, (BYTE*)img, &cb);
        wchar_t disp[512] = { 0 };
        cb = sizeof(disp);
        RegQueryValueExW(s, L"DisplayName", nullptr, nullptr, (BYTE*)disp, &cb);
        RegCloseKey(s);

        std::wstring path = ExpandEnv(img);
        if (path.find(L"svchost.exe") != std::wstring::npos) continue;   // 共享宿主，不单独管
        if (path.find(L"%lsystemRoot%") != std::wstring::npos) continue;  // 系统服务，交给系统
        if (StartsWithI(path, L"C:\\Windows\\") || StartsWithI(path, L"\"C:\\Windows\\")) continue;
        if (StartsWithI(path, L"\\SystemRoot\\") || StartsWithI(path, L"\"\\SystemRoot\\")) continue;

        SItem it;
        it.kind = SK_SERVICE;
        it.svcName = name;
        // 显示名可能是 "@%lsystemroot%\...,-123" 这种未解析的资源引用，那种就直接用服务名
        std::wstring dn = Trim(disp);
        it.name = (dn.empty() || dn[0] == L'@') ? std::wstring(name) : dn;
        it.cmd = path;
        it.exe = ExtractExe(path);
        it.source = L"服务 · " + std::wstring(name);
        it.exists = FileExists(it.exe);
        it.needsAdmin = true;
        AddItem(std::move(it));
    }
    RegCloseKey(k);
}

static void BuildView();

void StartupScan()
{
    g_items.clear();
    g_scanMsg = L"正在扫描…";

    const REGSAM v64 = KEY_WOW64_64KEY;
    const REGSAM v32 = KEY_WOW64_32KEY;
    const wchar_t* runPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    const wchar_t* oncePath = L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";

    ScanRunKey(HKEY_CURRENT_USER, runPath, v64, 0, false);
    ScanRunKey(HKEY_CURRENT_USER, oncePath, v64, 0, true);
    ScanRunKey(HKEY_LOCAL_MACHINE, runPath, v64, 1, false);
    ScanRunKey(HKEY_LOCAL_MACHINE, oncePath, v64, 1, true);
    ScanRunKey(HKEY_LOCAL_MACHINE, runPath, v32, 1, false);
    ScanRunKey(HKEY_LOCAL_MACHINE, oncePath, v32, 1, true);

    ScanStartupFolder(ShellFolder(CSIDL_STARTUP), L"启动文件夹 · 当前用户");
    ScanStartupFolder(ShellFolder(CSIDL_COMMON_STARTUP), L"启动文件夹 · 所有用户");

    std::wstring tasks = JoinPath(ShellFolder(CSIDL_WINDOWS), L"System32\\Tasks");
    ScanTasksDir(tasks, L"");

    if (g_cfg.showServices) ScanServices();

    // 备份里还留着、但当前已经不在的项，标成「已移出」
    BakLoad();
    for (auto& r : g_bak)
    {
        SItem probe;
        probe.kind = r.kind;
        probe.hive = r.hive;
        probe.view = r.view;
        probe.keyPath = r.keyPath;
        probe.valueName = r.valueName;
        probe.filePath = r.filePath;
        probe.taskName = r.taskName;
        probe.svcName = r.svcName;
        std::wstring id = ItemId(probe);
        bool found = false;
        for (auto& it : g_items)
            if (it.id == id) { found = true; break; }
        if (found) continue;

        SItem it = probe;
        it.id = id;
        it.backupOnly = true;
        it.enabled = false;
        it.needsAdmin = (r.hive == 1) || r.kind == SK_TASK || r.kind == SK_SERVICE;
        if (r.kind == SK_RUN)
        {
            it.name = r.valueName;
            it.cmd = r.data;
            it.exe = ExtractExe(ExpandEnv(r.data));
            it.source = (r.hive == 0 ? L"HKCU\\" : L"HKLM\\") + r.keyPath;
        }
        else if (r.kind == SK_FOLDER)
        {
            it.name = PathFile(r.filePath);
            size_t dot = it.name.find_last_of(L'.');
            if (dot != std::wstring::npos) it.name = it.name.substr(0, dot);
            it.source = L"启动文件夹 · 已移出";
            it.cmd = r.filePath;
            it.exe = r.filePath;
        }
        else if (r.kind == SK_TASK)
        {
            it.name = r.taskName;
            it.source = L"计划任务 · " + r.taskName;
            it.cmd = r.data;
        }
        else
        {
            it.name = r.svcName;
            it.source = L"服务 · " + r.svcName;
        }
        it.exists = it.exe.empty() ? true : FileExists(it.exe);
        g_items.push_back(it);
    }

    // 排序：失效的排最前（最容易安全清理），然后按类型、名称
    std::sort(g_items.begin(), g_items.end(), [](const SItem& a, const SItem& b) {
        if (a.backupOnly != b.backupOnly) return a.backupOnly;
        if (a.exists != b.exists) return !a.exists;
        if (a.kind != b.kind) return a.kind < b.kind;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });

    DescribeAll();

    // 这个项目以前被我们移出过几次？>0 而现在又出现了，就是「又回来了」
    for (auto& it : g_items)
        it.recurs = JournalRemoveCount(JournalKey(KindCn(it.kind), it.name));

    g_selCount = 0;
    g_scroll = 0;
    g_focusRow = -1;
    wchar_t buf[256];
    int invalid = 0, recur = 0;
    for (auto& it : g_items)
    {
        if (!it.exists) ++invalid;
        if (it.recurs > 0 && !it.backupOnly) ++recur;
    }
    if (recur > 0)
        swprintf(buf, 256, L"%d 项 · 失效 %d 项 · 又回来了 %d 项", (int)g_items.size(), invalid, recur);
    else
        swprintf(buf, 256, L"%d 项 · 其中 %d 项指向的文件已不存在", (int)g_items.size(), invalid);
    g_scanMsg = buf;
    BuildView();
}

// ------------------------------------------------------------------ 复发统计
int StartupRecurCount()
{
    int n = 0;
    for (auto& it : g_items)
        if (it.recurs > 0 && !it.backupOnly) ++n;
    return n;
}

std::wstring StartupRecurNames(int maxN)
{
    std::wstring s;
    int n = 0;
    for (auto& it : g_items)
    {
        if (it.recurs <= 0 || it.backupOnly) continue;
        if (n >= maxN) { s += L" 等"; break; }
        if (!s.empty()) s += L"、";
        s += it.name;
        ++n;
    }
    return s;
}

// ------------------------------------------------------------------ 过滤
static void BuildView()
{
    if (g_cfg.startupFilter == 4 && !g_cfg.showServices) g_cfg.startupFilter = 0;
    g_view.clear();
    int f = g_cfg.startupFilter;
    for (int i = 0; i < (int)g_items.size(); ++i)
    {
        if (f == 1 && g_items[i].kind != SK_RUN) continue;
        if (f == 2 && g_items[i].kind != SK_FOLDER) continue;
        if (f == 3 && g_items[i].kind != SK_TASK) continue;
        if (f == 4 && g_items[i].kind != SK_SERVICE) continue;
        g_view.push_back(i);
    }
}

static void CountSel()
{
    g_selCount = 0;
    for (auto& it : g_items) if (it.selected) ++g_selCount;
}

// ------------------------------------------------------------------ 备份操作
static bool BakFind(const std::wstring& id, BRec* out)
{
    for (auto& r : g_bak)
    {
        SItem probe;
        probe.kind = r.kind;
        probe.hive = r.hive;
        probe.view = r.view;
        probe.keyPath = r.keyPath;
        probe.valueName = r.valueName;
        probe.filePath = r.filePath;
        probe.taskName = r.taskName;
        probe.svcName = r.svcName;
        if (ItemId(probe) == id) { *out = r; return true; }
    }
    return false;
}

// ------------------------------------------------------------------ 服务
// 改注册表只能让服务下次开机不自动起；已经跑着的实例要单独停
static void StopServiceNow(const std::wstring& name)
{
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return;
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (svc)
    {
        SERVICE_STATUS st{};
        if (ControlService(svc, SERVICE_CONTROL_STOP, &st))
        {
            for (int i = 0; i < 40; ++i)
            {
                Sleep(150);
                if (!QueryServiceStatus(svc, &st)) break;
                if (st.dwCurrentState == SERVICE_STOPPED) break;
            }
        }
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
}

static bool DisableItem(SItem& it, std::wstring* err)
{
    if (it.backupOnly) return true;
    BRec r;
    r.kind = it.kind;
    r.hive = it.hive;
    r.view = it.view;
    r.when = NowStamp();

    if (it.kind == SK_RUN)
    {
        HKEY root = it.hive == 0 ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
        REGSAM view = it.view == 1 ? KEY_WOW64_32KEY : KEY_WOW64_64KEY;
        HKEY k = nullptr;
        if (RegOpenKeyExW(root, it.keyPath.c_str(), 0, KEY_READ | view, &k) != ERROR_SUCCESS)
        {
            *err = L"打不开注册表项：HKCU/HKLM\\" + it.keyPath;
            return false;
        }
        DWORD type = 0;
        BYTE data[65536];
        DWORD dlen = sizeof(data);
        LONG q = RegQueryValueExW(k, it.valueName.c_str(), nullptr, &type, data, &dlen);
        RegCloseKey(k);
        if (q != ERROR_SUCCESS) { *err = L"读取注册表值失败：" + it.valueName; return false; }

        r.type = type;
        if (type == REG_SZ || type == REG_EXPAND_SZ)
            r.data = std::wstring((wchar_t*)data, dlen / sizeof(wchar_t) - 1);
        else
            r.data = it.cmd;

        if (RegOpenKeyExW(root, it.keyPath.c_str(), 0, KEY_SET_VALUE | view, &k) != ERROR_SUCCESS)
        {
            *err = L"需要管理员权限才能修改 HKLM 启动项";
            return false;
        }
        LONG d = RegDeleteValueW(k, it.valueName.c_str());
        RegCloseKey(k);
        if (d != ERROR_SUCCESS) { *err = L"删除注册表值失败（错误码 " + std::to_wstring(d) + L"）"; return false; }
        r.keyPath = it.keyPath;
        r.valueName = it.valueName;
    }
    else if (it.kind == SK_FOLDER)
    {
        std::wstring bakDir = JoinPath(DataDir(), L"startup-backup");
        EnsureDir(bakDir);
        wchar_t stamp[64];
        SYSTEMTIME st;
        GetLocalTime(&st);
        swprintf(stamp, 64, L"%04d%02d%02d-%02d%02d%02d_", st.wYear, st.wMonth, st.wDay,
                 st.wHour, st.wMinute, st.wSecond);
        std::wstring dest = JoinPath(bakDir, std::wstring(stamp) + PathFile(it.filePath));
        if (!MoveFileW(LongPath(it.filePath).c_str(), LongPath(dest).c_str()))
        {
            *err = L"移动失败，可能没有权限：" + it.filePath;
            return false;
        }
        r.filePath = it.filePath;
        r.backupPath = dest;
    }
    else if (it.kind == SK_TASK)
    {
        std::wstring cmd = L"schtasks /Change /TN \"" + it.taskName + L"\" /DISABLE";
        DWORD code = 1;
        RunHidden(cmd, &code);
        if (code != 0) { *err = L"计划任务禁用失败（可能需要管理员）：" + it.taskName; return false; }
        r.taskName = it.taskName;
    }
    else
    {
        HKEY k = nullptr;
        std::wstring sub = L"SYSTEM\\CurrentControlSet\\Services\\" + it.svcName;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub.c_str(), 0, KEY_READ | KEY_SET_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS)
        {
            *err = L"需要管理员权限才能修改服务：" + it.svcName;
            return false;
        }
        DWORD start = 2, sz = sizeof(DWORD);
        RegQueryValueExW(k, L"Start", nullptr, nullptr, (BYTE*)&start, &sz);
        // 改成「手动」而不是「禁用」：手动启动的服务随时能自己 sc start 起来，
        // 禁用以后连手动都起不来，等哪天要用（比如连 PLC）还得先改回来。
        DWORD off = 3;
        LONG s = RegSetValueExW(k, L"Start", 0, REG_DWORD, (BYTE*)&off, sizeof(off));
        RegCloseKey(k);
        if (s != ERROR_SUCCESS) { *err = L"修改服务启动类型失败：" + it.svcName; return false; }
        // 已经跑着的实例顺手停掉，否则这次开机它还在
        StopServiceNow(it.svcName);
        r.svcName = it.svcName;
        r.origStart = (int)start;
    }

    g_bak.push_back(r);
    BakSave();
    return true;
}

static bool RestoreItem(SItem& it, std::wstring* err)
{
    BRec r;
    if (!BakFind(it.id, &r)) { *err = L"没有找到备份记录"; return false; }

    if (r.kind == SK_RUN)
    {
        HKEY root = r.hive == 0 ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
        REGSAM view = r.view == 1 ? KEY_WOW64_32KEY : KEY_WOW64_64KEY;
        HKEY k = nullptr;
        if (RegOpenKeyExW(root, r.keyPath.c_str(), 0, KEY_SET_VALUE | view, &k) != ERROR_SUCCESS)
        {
            *err = L"需要管理员权限才能恢复 HKLM 启动项";
            return false;
        }
        DWORD type = (r.type == REG_EXPAND_SZ) ? REG_EXPAND_SZ : REG_SZ;
        LONG s = RegSetValueExW(k, r.valueName.c_str(), 0, type,
                                (const BYTE*)r.data.c_str(),
                                (DWORD)((r.data.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
        if (s != ERROR_SUCCESS) { *err = L"写回注册表失败"; return false; }
    }
    else if (r.kind == SK_FOLDER)
    {
        if (!FileExists(r.backupPath)) { *err = L"备份文件不见了：" + r.backupPath; return false; }
        if (!MoveFileW(LongPath(r.backupPath).c_str(), LongPath(r.filePath).c_str()))
        {
            *err = L"恢复文件失败：" + r.filePath;
            return false;
        }
    }
    else if (r.kind == SK_TASK)
    {
        DWORD code = 1;
        RunHidden(L"schtasks /Change /TN \"" + r.taskName + L"\" /ENABLE", &code);
        if (code != 0) { *err = L"计划任务启用失败（可能需要管理员）"; return false; }
    }
    else
    {
        HKEY k = nullptr;
        std::wstring sub = L"SYSTEM\\CurrentControlSet\\Services\\" + r.svcName;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub.c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS)
        {
            *err = L"需要管理员权限才能恢复服务";
            return false;
        }
        DWORD start = (DWORD)r.origStart;
        LONG s = RegSetValueExW(k, L"Start", 0, REG_DWORD, (BYTE*)&start, sizeof(start));
        RegCloseKey(k);
        if (s != ERROR_SUCCESS) { *err = L"恢复服务启动类型失败"; return false; }
    }

    for (size_t i = 0; i < g_bak.size(); ++i)
    {
        SItem probe;
        probe.kind = g_bak[i].kind;
        probe.hive = g_bak[i].hive;
        probe.view = g_bak[i].view;
        probe.keyPath = g_bak[i].keyPath;
        probe.valueName = g_bak[i].valueName;
        probe.filePath = g_bak[i].filePath;
        probe.taskName = g_bak[i].taskName;
        probe.svcName = g_bak[i].svcName;
        if (ItemId(probe) == it.id) { g_bak.erase(g_bak.begin() + i); break; }
    }
    BakSave();
    return true;
}

// ------------------------------------------------------------------ 动作
// 带记账的包装：不管成没成，都写一条到 data\journal.tsv
static bool DisableItemLogged(SItem& it, std::wstring* err)
{
    bool ok = DisableItem(it, err);
    JournalAdd(L"移出", KindCn(it.kind), it.name, it.cmd.empty() ? it.source : it.cmd, ok, *err);
    return ok;
}

static bool RestoreItemLogged(SItem& it, std::wstring* err)
{
    bool ok = RestoreItem(it, err);
    JournalAdd(L"恢复", KindCn(it.kind), it.name, it.cmd.empty() ? it.source : it.cmd, ok, *err);
    return ok;
}

static void DoDisableSelected()
{
    std::vector<int> idx;
    for (int i = 0; i < (int)g_items.size(); ++i)
        if (g_items[i].selected && !g_items[i].backupOnly) idx.push_back(i);
    if (idx.empty()) { Toast(L"先勾选要移出的项目"); return; }

    wchar_t q[512];
    swprintf(q, 512, L"把 %d 项移出启动？\n\n注册表值、启动文件夹里的文件都会先备份到 data 目录，随时可以恢复。\n"
                     L"服务会改成「手动启动」并停掉当前实例 —— 改服务必须管理员权限。",
             (int)idx.size());
    if (MessageBoxW(g_hwnd, q, L"确认移出启动", MB_YESNO | MB_ICONQUESTION) != IDYES) return;

    int okCount = 0;
    std::wstring firstErr;
    for (int i : idx)
    {
        std::wstring err;
        if (DisableItemLogged(g_items[i], &err)) ++okCount;
        else if (firstErr.empty()) firstErr = err;
    }
    StartupScan();
    if (firstErr.empty())
    {
        wchar_t t[128];
        swprintf(t, 128, L"已移出 %d 项，可在「已移出」里恢复", okCount);
        Toast(t);
    }
    else
    {
        // 权限不够是最常见的失败原因，而且 Toast 一闪就没了，容易被当成成功。
        // 这里直接问一句，顺手把程序提权重开，再试一遍。
        bool perm = firstErr.find(L"管理员") != std::wstring::npos ||
                    firstErr.find(L"权限")   != std::wstring::npos;
        if (perm && !IsAdmin())
        {
            wchar_t q[512];
            swprintf(q, 512,
                     L"成功 %d 项，失败 %d 项。\n\n失败原因：%ls\n\n"
                     L"改动服务、计划任务和 HKLM 启动项都需要管理员权限。\n"
                     L"现在以管理员身份重新打开，再试一次吗？（会保留当前选择）",
                     okCount, (int)idx.size() - okCount, firstErr.c_str());
            if (MessageBoxW(g_hwnd, q, L"需要管理员权限", MB_YESNO | MB_ICONWARNING) == IDYES)
            {
                RelaunchAsAdmin();
                return;
            }
        }
        wchar_t t[512];
        swprintf(t, 512, L"成功 %d 项，失败 %d 项：%ls", okCount, (int)idx.size() - okCount, firstErr.c_str());
        Toast(t);
    }
}

static void DoRestoreSelected()
{
    std::vector<int> idx;
    for (int i = 0; i < (int)g_items.size(); ++i)
    {
        if (!g_items[i].selected) continue;
        BRec r;
        if (BakFind(g_items[i].id, &r)) idx.push_back(i);
    }
    if (idx.empty()) { Toast(L"选中的项目没有可恢复的备份"); return; }

    int okCount = 0;
    std::wstring firstErr;
    for (int i : idx)
    {
        std::wstring err;
        if (RestoreItemLogged(g_items[i], &err)) ++okCount;
        else if (firstErr.empty()) firstErr = err;
    }
    StartupScan();
    if (firstErr.empty())
    {
        wchar_t t[128];
        swprintf(t, 128, L"已恢复 %d 项，下次开机会重新启动", okCount);
        Toast(t);
    }
    else
    {
        bool perm = firstErr.find(L"管理员") != std::wstring::npos ||
                    firstErr.find(L"权限")   != std::wstring::npos;
        if (perm && !IsAdmin())
        {
            wchar_t q[512];
            swprintf(q, 512,
                     L"成功 %d 项，失败 %d 项。\n\n失败原因：%ls\n\n"
                     L"现在以管理员身份重新打开，再试一次吗？",
                     okCount, (int)idx.size() - okCount, firstErr.c_str());
            if (MessageBoxW(g_hwnd, q, L"需要管理员权限", MB_YESNO | MB_ICONWARNING) == IDYES)
            {
                RelaunchAsAdmin();
                return;
            }
        }
        wchar_t t[512];
        swprintf(t, 512, L"成功 %d 项，失败 %d 项：%ls", okCount, (int)idx.size() - okCount, firstErr.c_str());
        Toast(t);
    }
}

static void DoDeleteSelected()
{
    std::vector<int> idx;
    for (int i = 0; i < (int)g_items.size(); ++i)
        if (g_items[i].selected) idx.push_back(i);
    if (idx.empty()) { Toast(L"先勾选要删除的项目"); return; }

    wchar_t q[512];
    swprintf(q, 512,
             L"永久删除 %d 项？\n\n这一步不备份、不进回收站，删掉就没了。\n"
             L"只是不想让它自启的话，用「移出启动」更稳妥。", (int)idx.size());
    if (MessageBoxW(g_hwnd, q, L"永久删除启动项", MB_YESNO | MB_ICONWARNING) != IDYES) return;

    int okCount = 0;
    for (int i : idx)
    {
        SItem& it = g_items[i];
        if (it.backupOnly)
        {
            BRec r;
            if (BakFind(it.id, &r))
            {
                if (r.kind == SK_FOLDER && !r.backupPath.empty()) DeletePermanent(r.backupPath);
                for (size_t k = 0; k < g_bak.size(); ++k)
                {
                    SItem probe;
                    probe.kind = g_bak[k].kind; probe.hive = g_bak[k].hive; probe.view = g_bak[k].view;
                    probe.keyPath = g_bak[k].keyPath; probe.valueName = g_bak[k].valueName;
                    probe.filePath = g_bak[k].filePath; probe.taskName = g_bak[k].taskName;
                    probe.svcName = g_bak[k].svcName;
                    if (ItemId(probe) == it.id) { g_bak.erase(g_bak.begin() + k); break; }
                }
                BakSave();
                ++okCount;
            }
            continue;
        }

        if (it.kind == SK_RUN)
        {
            HKEY root = it.hive == 0 ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
            REGSAM view = it.view == 1 ? KEY_WOW64_32KEY : KEY_WOW64_64KEY;
            HKEY k = nullptr;
            if (RegOpenKeyExW(root, it.keyPath.c_str(), 0, KEY_SET_VALUE | view, &k) == ERROR_SUCCESS)
            {
                if (RegDeleteValueW(k, it.valueName.c_str()) == ERROR_SUCCESS) ++okCount;
                RegCloseKey(k);
            }
        }
        else if (it.kind == SK_FOLDER)
        {
            if (DeletePermanent(it.filePath)) ++okCount;
        }
        else if (it.kind == SK_TASK)
        {
            DWORD code = 1;
            RunHidden(L"schtasks /Delete /TN \"" + it.taskName + L"\" /F", &code);
            if (code == 0) ++okCount;
        }
        else
        {
            std::wstring err;
            if (DisableItemLogged(it, &err)) ++okCount;
        }
    }
    StartupScan();
    wchar_t t[128];
    swprintf(t, 128, L"已永久删除 %d 项", okCount);
    Toast(t);
}

static void ToggleSelectAllInvalid()
{
    bool anyUnselected = false;
    for (int i : g_view)
        if (!g_items[i].exists && !g_items[i].selected) anyUnselected = true;
    for (int i : g_view)
    {
        if (!g_items[i].exists) g_items[i].selected = anyUnselected;
    }
    CountSel();
    Toast(anyUnselected ? L"已选中所有失效项" : L"已取消失效项选择");
}

// ------------------------------------------------------------------ 布局
void StartupLayout()
{
    float left = g_content.left;
    float right = g_content.right;

    g_topBtns.clear();
    UiBtn rescan;
    rescan.r = D2D1::RectF(right - 112, g_content.top, right, g_content.top + kBtnH);
    rescan.text = L"重新扫描";
    rescan.id = 10;
    g_topBtns.push_back(rescan);

    UiBtn svc;
    svc.r = D2D1::RectF(right - 248, g_content.top, right - 124, g_content.top + kBtnH);
    svc.text = g_cfg.showServices ? L"隐藏服务" : L"显示服务";
    svc.id = 11;
    svc.kind = 3;
    g_topBtns.push_back(svc);

    float chipY = g_content.top + kHeaderH - 6;
    g_chips.clear();
    g_chipNames.clear();
    float x = left;
    int count = g_cfg.showServices ? 5 : 4;
    const wchar_t* names[5] = { L"全部", L"注册表", L"启动文件夹", L"计划任务", L"自动服务" };
    for (int i = 0; i < count; ++i)
    {
        int w = TextWidthOf(FT_SMALL, names[i]) + 28;
        g_chips.push_back(D2D1::RectF(x, chipY, x + w, chipY + 30));
        g_chipNames.push_back(names[i]);
        x += w + 8;
    }

    g_list = D2D1::RectF(left, chipY + 44, right, g_content.bottom - 160);
    g_track = D2D1::RectF(right - 10, g_list.top + 40, right - 2, g_list.bottom - 4);
    g_detail = D2D1::RectF(left, g_content.bottom - 152, right, g_content.bottom - 58);

    float botY = g_content.bottom - 40;
    g_botBtns.clear();
    UiBtn b;
    b.r = D2D1::RectF(right - 116, botY, right, botY + 34);
    b.text = L"移出启动";
    b.id = 20;
    b.kind = 1;
    b.enabled = g_selCount > 0;
    g_botBtns.push_back(b);

    b.r = D2D1::RectF(right - 234, botY, right - 124, botY + 34);
    b.text = L"恢复启动";
    b.id = 21;
    b.kind = 0;
    b.enabled = g_selCount > 0;
    g_botBtns.push_back(b);

    b.r = D2D1::RectF(right - 336, botY, right - 242, botY + 34);
    b.text = L"永久删除";
    b.id = 22;
    b.kind = 2;
    b.enabled = g_selCount > 0;
    g_botBtns.push_back(b);

    b.r = D2D1::RectF(right - 456, botY, right - 344, botY + 34);
    b.text = L"选中失效项";
    b.id = 23;
    b.kind = 3;
    b.enabled = true;
    g_botBtns.push_back(b);
}

// ------------------------------------------------------------------ 绘制
static const wchar_t* AdviceWord(int a)
{
    switch (a)
    {
    case 1: return L"可移出";
    case 2: return L"建议保留";
    case 3: return L"系统级慎动";
    }
    return L"看需求";
}

static D2D1_COLOR_F AdviceColor(int a)
{
    switch (a)
    {
    case 1: return g_th.ok;
    case 2: return g_th.accent;
    case 3: return g_th.warn;
    }
    return g_th.fg2;
}

static void PaintRow(ID2D1RenderTarget* rt, const SItem& it, const D2D1_RECT_F& r, bool hover,
                     bool hoverAction)
{
    float w = r.right - r.left;
    if (it.selected) FillRect(rt, r, g_th.sel);
    else if (hover) FillRect(rt, r, g_th.hover);

    D2D1_RECT_F chk = D2D1::RectF(r.left + 14, r.top + (kRowH - 16) * 0.5f + 3,
                                  r.left + 30, r.top + (kRowH - 16) * 0.5f + 19);
    DrawCheck(rt, chk, it.selected, hover);

    float nameX = r.left + 44;
    float nameW = w * 0.28f;
    D2D1_COLOR_F nameCol = it.backupOnly ? g_th.fg2 : g_th.fg;
    DrawText(rt, D2D1::RectF(nameX, r.top + 7, nameX + nameW, r.top + 27), it.name, FT_BODYB, nameCol, AL_LEFT);

    // 建议色点：绿=可移出，蓝=建议保留，橙=系统级慎动，灰=看需求
    {
        D2D1_ELLIPSE dot = D2D1::Ellipse(D2D1::Point2F(nameX + nameW + 6, r.top + 17), 4.0f, 4.0f);
        ID2D1SolidColorBrush* br = nullptr;
        rt->CreateSolidColorBrush(AdviceColor(it.advice), &br);
        if (br) { rt->FillEllipse(dot, br); br->Release(); }
    }

    std::wstring sub;
    if (!it.publisher.empty()) sub = it.publisher;
    else if (!it.exe.empty()) sub = it.exe;
    else sub = it.cmd;
    D2D1_COLOR_F subCol = it.exists ? g_th.fg3 : g_th.warn;
    if (!it.exists) sub = L"文件已不存在 · " + sub;
    DrawText(rt, D2D1::RectF(nameX, r.top + 26, nameX + nameW, r.top + 44), sub, FT_TINY, subCol, AL_LEFT);

    float srcX = nameX + nameW + 20;
    float srcW = w * 0.22f;
    DrawText(rt, D2D1::RectF(srcX, r.top + 7, srcX + srcW, r.top + 25), it.source, FT_SMALL, g_th.fg2, AL_LEFT);
    std::wstring status;
    if (it.backupOnly) status = L"已移出";
    else if (!it.exists) status = L"已失效";
    else if (!it.enabled) status = L"已禁用";
    else if (it.running) status = L"正在运行";
    else status = L"未运行";
    std::wstring tag = std::wstring(AdviceWord(it.advice)) + L" · " + status;
    D2D1_COLOR_F tagCol = it.backupOnly ? g_th.accent
                        : !it.exists  ? g_th.warn
                        : it.advice == 1 ? g_th.ok
                        : g_th.fg3;
    // 移出去过、现在又在列表里 = 它自己又回来了，得让人一眼看到。
    // 这一列只有 22% 宽，所以回来的时候把「看需求/可移出」让位给复发提示（颜色点还在）。
    if (it.recurs > 0 && !it.backupOnly)
    {
        wchar_t rb[64];
        swprintf(rb, 64, L"又回来了 %d 次 · %ls", it.recurs, status.c_str());
        tag = rb;
        tagCol = Rgb(240, 150, 70);
    }
    DrawText(rt, D2D1::RectF(srcX, r.top + 25, srcX + srcW, r.top + 43), tag, FT_TINY, tagCol, AL_LEFT);

    float cmdX = srcX + srcW + 8;
    float cmdW = r.right - cmdX - 92;
    DrawText(rt, D2D1::RectF(cmdX, r.top, cmdX + cmdW, r.bottom), it.cmd, FT_TINY, g_th.fg3, AL_LEFT);

    UiBtn act;
    act.r = D2D1::RectF(r.right - 84, r.top + (kRowH - 26) * 0.5f + 3, r.right - 14, r.top + (kRowH - 26) * 0.5f + 29);
    act.text = it.backupOnly ? L"恢复" : L"移出";
    act.kind = 3;
    DrawBtn(rt, act, hoverAction);
}

void StartupPaint(ID2D1RenderTarget* rt)
{
    wchar_t head[512];
    int invalid = 0, removed = 0, recur = 0;
    for (auto& it : g_items)
    {
        if (!it.exists) ++invalid;
        if (it.backupOnly) ++removed;
        if (it.recurs > 0 && !it.backupOnly) ++recur;
    }
    if (recur > 0)
        swprintf(head, 512, L"共 %d 项 · 失效 %d · 已移出 %d · 又回来了 %d · 已选 %d",
                 (int)g_items.size(), invalid, removed, recur, g_selCount);
    else
        swprintf(head, 512, L"共 %d 项 · 失效 %d · 已移出 %d · 已选 %d",
                 (int)g_items.size(), invalid, removed, g_selCount);

    UiPageHeader(rt, L"启动项", head);

    for (auto& b : g_topBtns) DrawBtn(rt, b, g_hoverBtn == b.id);

    for (size_t i = 0; i < g_chips.size(); ++i)
    {
        bool on = (g_cfg.startupFilter == (int)i);
        D2D1_RECT_F r = g_chips[i];
        FillRRect(rt, r, 15.0f, on ? g_th.accentDim : (g_hoverBtn == 200 + (int)i ? g_th.hover : g_th.panel));
        if (!on) StrokeRRect(rt, r, 15.0f, g_th.lineSoft);
        DrawText(rt, r, g_chipNames[i], FT_SMALL, on ? g_th.accent : g_th.fg2, AL_CENTER);
    }

    DrawCard(rt, g_list, 10.0f);

    // 表头
    D2D1_RECT_F h = D2D1::RectF(g_list.left + 44, g_list.top + 8, g_list.right - 100, g_list.top + 34);
    DrawText(rt, D2D1::RectF(g_list.left + 14, g_list.top + 8, g_list.left + 44, g_list.top + 34), L"", FT_SMALL, g_th.fg3);
    DrawText(rt, h, L"名称 / 发布者", FT_TINY, g_th.fg3, AL_LEFT);
    DrawText(rt, D2D1::RectF(g_list.left + (g_list.right - g_list.left) * 0.30f + 54, g_list.top + 8,
                             g_list.left + (g_list.right - g_list.left) * 0.52f, g_list.top + 34),
             L"来源 / 状态", FT_TINY, g_th.fg3, AL_LEFT);
    DrawText(rt, D2D1::RectF(g_list.left + (g_list.right - g_list.left) * 0.52f + 60, g_list.top + 8,
                             g_list.right - 100, g_list.top + 34), L"命令行", FT_TINY, g_th.fg3, AL_LEFT);
    DrawLine(rt, g_list.left + 12, g_list.top + 36, g_list.right - 12, g_list.top + 36, g_th.lineSoft);

    // 行
    float viewTop = g_list.top + 38;
    float viewH = g_list.bottom - viewTop - 2;
    int total = (int)g_view.size();
    float contentH = total * (float)kRowH;
    float maxScroll = ScrollMax(contentH, viewH);
    if (g_scroll > maxScroll) g_scroll = maxScroll;
    if (g_scroll < 0) g_scroll = 0;

    int first = (int)(g_scroll / kRowH);
    if (first < 0) first = 0;
    g_rowIdx.clear();
    g_rowActs.clear();

    rt->PushAxisAlignedClip(D2D1::RectF(g_list.left + 1, viewTop, g_list.right - 12, g_list.bottom - 1),
                            D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = first; i < total; ++i)
    {
        float y = viewTop + i * (float)kRowH - g_scroll;
        if (y > g_list.bottom) break;
        if (y + kRowH < viewTop) continue;
        D2D1_RECT_F r = D2D1::RectF(g_list.left + 2, y, g_list.right - 12, y + kRowH);
        bool hover = (g_hoverRow == i);
        PaintRow(rt, g_items[g_view[i]], r, hover, hover && g_hoverBtn == 100);
        DrawLine(rt, g_list.left + 14, y + kRowH - 0.5f, g_list.right - 14, y + kRowH - 0.5f, g_th.lineSoft);
        g_rowIdx.push_back(i);
        g_rowActs.push_back(D2D1::RectF(r.right - 84, r.top + (kRowH - 26) * 0.5f + 3,
                                        r.right - 14, r.top + (kRowH - 26) * 0.5f + 29));
    }
    rt->PopAxisAlignedClip();

    if (total == 0)
    {
        DrawText(rt, D2D1::RectF(g_list.left, g_list.top + 60, g_list.right, g_list.top + 120),
                 L"这个分类下没有项目", FT_BODY, g_th.fg3, AL_CENTER);
    }

    DrawVScroll(rt, g_track, contentH, viewH, g_scroll, g_dragScroll);

    // 说明条：这一项是做什么的、能不能移出
    DrawCard(rt, g_detail, 10.0f);
    const SItem* f = nullptr;
    if (g_focusRow >= 0 && g_focusRow < (int)g_view.size()) f = &g_items[g_view[g_focusRow]];
    else if (g_hoverRow >= 0 && g_hoverRow < (int)g_view.size()) f = &g_items[g_view[g_hoverRow]];

    if (!f)
    {
        DrawText(rt, D2D1::RectF(g_detail.left + 16, g_detail.top, g_detail.right - 16, g_detail.bottom),
                 L"把鼠标停在某一项上，这里会说明它是做什么用的、建议留下还是移出。所有移出操作都会先备份，随时可以恢复。",
                 FT_SMALL, g_th.fg3, AL_LEFT);
    }
    else
    {
        float dw = g_detail.right - g_detail.left;
        DrawText(rt, D2D1::RectF(g_detail.left + 16, g_detail.top + 8, g_detail.left + dw * 0.62f, g_detail.top + 32),
                 f->name, FT_H2, g_th.fg, AL_LEFT);
        std::wstring who = f->publisher.empty() ? f->source : (f->publisher + L" · " + f->source);
        if (f->recurs > 0 && !f->backupOnly)
        {
            // 同一项反复回来，说明有别的东西在把它写回去（安装包、自动更新、服务自愈）
            wchar_t rb[160];
            std::wstring last = JournalLastRemove(JournalKey(KindCn(f->kind), f->name));
            swprintf(rb, 160, L"移出过 %d 次又回来了，上次移出：%ls —— 可能是软件自己在写回，建议在软件设置里关掉自启",
                     f->recurs, last.empty() ? L"未知" : last.c_str());
            who = rb;
        }
        DrawText(rt, D2D1::RectF(g_detail.left + 16, g_detail.top + 58, g_detail.right - 200, g_detail.top + 80),
                 f->backupOnly ? L"已被本工具移出，点「恢复启动」可以还原" : who, FT_TINY,
                 (f->recurs > 0 && !f->backupOnly) ? Rgb(240, 150, 70) : g_th.fg3, AL_LEFT);
        DrawText(rt, D2D1::RectF(g_detail.left + 16, g_detail.top + 30, g_detail.right - 200, g_detail.top + 56),
                 f->descr, FT_SMALL, g_th.fg2, AL_LEFT);

        // 右侧：建议标签 + 运行状态
        std::wstring adv = AdviceWord(f->advice);
        float aw = TextWidthOf(FT_SMALL, adv) + 28;
        D2D1_RECT_F chip = D2D1::RectF(g_detail.right - aw - 16, g_detail.top + 12, g_detail.right - 16, g_detail.top + 40);
        FillRRect(rt, chip, 14.0f, g_th.panel);
        StrokeRRect(rt, chip, 14.0f, AdviceColor(f->advice));
        DrawText(rt, chip, adv, FT_SMALL, AdviceColor(f->advice), AL_CENTER);

        std::wstring st = f->backupOnly ? L"已移出" : (f->running ? L"当前正在运行" : L"当前未运行");
        DrawText(rt, D2D1::RectF(g_detail.right - 200, g_detail.top + 46, g_detail.right - 16, g_detail.top + 68),
                 st, FT_TINY, f->running ? g_th.ok : g_th.fg3, AL_RIGHT);
    }

    // 底部
    std::wstring selText;
    if (g_selCount == 0) selText = L"勾选项目后可以移出启动、恢复或永久删除";
    else
    {
        wchar_t b[128];
        swprintf(b, 128, L"已选 %d 项", g_selCount);
        selText = b;
    }
    DrawText(rt, D2D1::RectF(g_content.left, g_content.bottom - 40, g_content.right - 480, g_content.bottom - 6),
             selText, FT_SMALL, g_selCount ? g_th.fg : g_th.fg3, AL_LEFT);
    for (auto& b : g_botBtns) DrawBtn(rt, b, g_hoverBtn == b.id);
}

// ------------------------------------------------------------------ 交互
static int RowAt(float x, float y, bool* onAction)
{
    if (onAction) *onAction = false;
    float viewTop = g_list.top + 38;
    if (y < viewTop || y > g_list.bottom) return -1;
    float rel = y - viewTop + g_scroll;
    int idx = (int)(rel / kRowH);
    if (idx < 0 || idx >= (int)g_view.size()) return -1;
    if (x < g_list.left || x > g_list.right - 12) return -1;
    if (onAction)
    {
        float bx = g_list.right - 84;
        float by = viewTop + idx * (float)kRowH - g_scroll + (kRowH - 26) * 0.5f + 3;
        if (x >= bx && x <= bx + 70 && y >= by && y <= by + 26) *onAction = true;
    }
    return idx;
}

static void ShowRowMenu(int viewIdx, float x, float y)
{
    if (viewIdx < 0 || viewIdx >= (int)g_view.size()) return;
    SItem& it = g_items[g_view[viewIdx]];
    HMENU m = CreatePopupMenu();
    BRec r;
    bool hasBak = BakFind(it.id, &r);
    if (it.backupOnly || hasBak)
        AppendMenuW(m, MF_STRING, 2, L"恢复启动");
    if (!it.backupOnly)
        AppendMenuW(m, MF_STRING, 1, L"移出启动（可恢复）");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 3, L"打开文件所在位置");
    AppendMenuW(m, MF_STRING, 4, L"复制命令");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 5, L"永久删除");

    POINT pt;
    GetCursorPos(&pt);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, (int)pt.x, (int)pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == 0) return;

    if (cmd == 1)
    {
        if (it.backupOnly) return;
        std::wstring err;
        if (DisableItemLogged(it, &err)) { StartupScan(); Toast(L"已移出，可在「已移出」里恢复"); }
        else
        {
            StartupScan();
            Toast(err);
        }
    }
    else if (cmd == 2)
    {
        std::wstring err;
        if (RestoreItemLogged(it, &err)) { StartupScan(); Toast(L"已恢复启动"); }
        else Toast(err);
    }
    else if (cmd == 3)
    {
        std::wstring target = it.kind == SK_FOLDER ? it.filePath : it.exe;
        if (target.empty() || (!FileExists(target) && !DirExists(target)))
        {
            if (it.kind == SK_RUN || it.kind == SK_FOLDER)
                target = it.keyPath;
        }
        if (!target.empty()) RevealInExplorer(target, it.kind != SK_RUN);
        else Toast(L"这条记录没有可打开的文件");
    }
    else if (cmd == 4)
    {
        ClipPutText(it.cmd);
        Toast(L"命令已复制");
    }
    else if (cmd == 5)
    {
        it.selected = true;
        CountSel();
        DoDeleteSelected();
    }
}

bool StartupClick(float x, float y, bool right)
{
    for (auto& b : g_topBtns)
    {
        if (InRect(b.r, x, y))
        {
            if (b.id == 10) { StartupScan(); Toast(L"已重新扫描启动项"); }
            else if (b.id == 11)
            {
                g_cfg.showServices = g_cfg.showServices ? 0 : 1;
                StartupScan();
            }
            return true;
        }
    }
    for (size_t i = 0; i < g_chips.size(); ++i)
    {
        if (InRect(g_chips[i], x, y))
        {
            g_cfg.startupFilter = (int)i;
            BuildView();
            g_scroll = 0;
            return true;
        }
    }
    for (auto& b : g_botBtns)
    {
        if (InRect(b.r, x, y) && b.enabled)
        {
            if (b.id == 20) DoDisableSelected();
            else if (b.id == 21) DoRestoreSelected();
            else if (b.id == 22) DoDeleteSelected();
            else if (b.id == 23) ToggleSelectAllInvalid();
            return true;
        }
    }

    bool onAction = false;
    int idx = RowAt(x, y, &onAction);
    if (idx >= 0)
    {
        SItem& it = g_items[g_view[idx]];
        if (right)
        {
            ShowRowMenu(idx, x, y);
            return true;
        }
        if (onAction)
        {
            std::wstring err;
            if (it.backupOnly)
            {
                if (RestoreItemLogged(it, &err)) { StartupScan(); Toast(L"已恢复启动"); }
                else { StartupScan(); Toast(err); }
            }
            else
            {
                if (DisableItemLogged(it, &err)) { StartupScan(); Toast(L"已移出，可在「已移出」里恢复"); }
                else
                {
                    StartupScan();
                    // 行内按钮点完只弹 Toast，权限类失败会一闪而过，容易被当成成功
                    bool perm = err.find(L"管理员") != std::wstring::npos ||
                                err.find(L"权限")   != std::wstring::npos;
                    if (perm && !IsAdmin())
                    {
                        std::wstring q = err + L"\n\n以管理员身份重新打开，再试一次吗？";
                        if (MessageBoxW(g_hwnd, q.c_str(), L"需要管理员权限",
                                        MB_YESNO | MB_ICONWARNING) == IDYES)
                        {
                            RelaunchAsAdmin();
                            return true;
                        }
                    }
                    Toast(err);
                }
            }
            return true;
        }
        it.selected = !it.selected;
        g_focusRow = idx;
        CountSel();
        return true;
    }

    // 滚动条
    float viewH = g_list.bottom - (g_list.top + 38) - 2;
    float contentH = g_view.size() * (float)kRowH;
    D2D1_RECT_F thumb;
    if (x >= g_track.left - 6 && x <= g_track.right + 4 &&
        ScrollThumbRect(g_track, contentH, viewH, g_scroll, &thumb))
    {
        if (y >= thumb.top && y <= thumb.bottom)
        {
            g_dragScroll = true;
            g_dragY0 = y;
            g_dragOff0 = g_scroll;
            return true;
        }
        if (y >= g_track.top && y <= g_track.bottom)
        {
            float maxS = ScrollMax(contentH, viewH);
            g_scroll = (y < thumb.top) ? g_scroll - viewH * 0.9f : g_scroll + viewH * 0.9f;
            if (g_scroll < 0) g_scroll = 0;
            if (g_scroll > maxS) g_scroll = maxS;
            return true;
        }
    }
    return false;
}

bool StartupDblClick(float x, float y)
{
    bool onAction = false;
    int idx = RowAt(x, y, &onAction);
    if (idx < 0) return false;
    SItem& it = g_items[g_view[idx]];
    std::wstring target = it.kind == SK_FOLDER ? it.filePath : it.exe;
    if (!target.empty() && FileExists(target)) { RevealInExplorer(target, true); return true; }
    return false;
}

void StartupMove(float x, float y)
{
    int oldRow = g_hoverRow;
    int oldBtn = g_hoverBtn;
    g_hoverRow = -1;
    g_hoverBtn = 0;

    for (auto& b : g_topBtns) if (InRect(b.r, x, y)) g_hoverBtn = b.id;
    for (auto& b : g_botBtns) if (InRect(b.r, x, y)) g_hoverBtn = b.id;
    for (size_t i = 0; i < g_chips.size(); ++i)
        if (InRect(g_chips[i], x, y)) g_hoverBtn = 200 + (int)i;

    bool onAction = false;
    int idx = RowAt(x, y, &onAction);
    if (idx >= 0)
    {
        g_focusRow = idx;
        g_hoverRow = idx;
        if (onAction) g_hoverBtn = 100;
    }
    g_hover.cursor = (g_hoverBtn || g_hoverRow >= 0) ? 1 : 0;

    if (oldRow != g_hoverRow || oldBtn != g_hoverBtn) Invalidate();
}

bool StartupWheel(float x, float y, int delta)
{
    if (!InRect(g_list, x, y) && !InRect(g_track, x, y)) return false;
    float viewH = g_list.bottom - (g_list.top + 38) - 2;
    float contentH = g_view.size() * (float)kRowH;
    float maxS = ScrollMax(contentH, viewH);
    if (maxS <= 0) return false;
    g_scroll -= delta / 120.0f * 120.0f;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > maxS) g_scroll = maxS;
    return true;
}

bool StartupKey(int vk, bool ctrl, bool shift)
{
    if (vk == VK_F5) { StartupScan(); Toast(L"已重新扫描"); return true; }
    if (vk == VK_DELETE && g_selCount > 0) { DoDeleteSelected(); return true; }
    if (ctrl && vk == 'A')
    {
        for (int i : g_view) g_items[i].selected = true;
        CountSel();
        return true;
    }
    if (vk == VK_DOWN || vk == VK_UP)
    {
        float viewH = g_list.bottom - (g_list.top + 38) - 2;
        g_scroll += (vk == VK_DOWN ? 1 : -1) * 46.0f;
        float maxS = ScrollMax(g_view.size() * (float)kRowH, viewH);
        if (g_scroll < 0) g_scroll = 0;
        if (g_scroll > maxS) g_scroll = maxS;
        return true;
    }
    return false;
}

void StartupActivate()
{
    if (g_items.empty()) StartupScan();
}

void StartupTick() {}

bool StartupCaptured() { return g_dragScroll; }

void StartupDragTo(float x, float y)
{
    if (!g_dragScroll) return;
    float viewH = g_list.bottom - (g_list.top + 38) - 2;
    float contentH = g_view.size() * (float)kRowH;
    float maxS = ScrollMax(contentH, viewH);
    float trackH = g_track.bottom - g_track.top;
    float thumbH = trackH * (viewH / contentH);
    if (thumbH < 26) thumbH = 26;
    if (trackH - thumbH <= 0) return;
    g_scroll = g_dragOff0 + (y - g_dragY0) / (trackH - thumbH) * maxS;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > maxS) g_scroll = maxS;
    Invalidate();
}

void StartupRelease(float x, float y)
{
    if (!g_dragScroll) return;
    // 点击轨道空白处翻页
    g_dragScroll = false;
    Invalidate();
}