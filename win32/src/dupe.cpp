// 阿三清理 - 重复文件：先按大小分桶，再对候选做 xxHash64 内容校验
// 大文件读取全部走 1MB 块流式哈希，几十 GB 也不会吃内存。
#include "common.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

struct DupFile {
    std::wstring path;
    long long    size = 0;
    long long    ft   = 0;
    bool         selected = false;
};

struct DupGroup {
    long long size = 0;
    long long waste = 0;
    bool expanded = true;
    std::vector<DupFile> files;
};

struct Cand {
    std::wstring path;
    long long    size = 0;
    long long    ft = 0;
    uint64_t     hash = 0;
    bool         ok = false;
};

struct DupJob {
    std::vector<DupGroup> groups;
    std::vector<Cand>     cands;
    CRITICAL_SECTION      lock;
    volatile LONG done = 0;
    volatile LONG cancel = 0;
    volatile LONG stage = 0;      // 0 枚举 1 校验 2 完成
    volatile LONG64 scanned = 0;
    volatile LONG64 bytes = 0;
    volatile LONG64 hashDone = 0;
    volatile LONG64 hashTotal = 0;
    volatile LONG64 hashNext = 0;     // 哈希阶段的共享游标
    int minMB = 0;                // 本次实际生效的最小体积
    wchar_t phase[128] = { 0 };
};

static DupJob* g_job = nullptr;
static std::vector<DupGroup> g_groups;
static std::vector<std::wstring> g_roots;      // 本次扫描的根（整机时是所有固定分区）
static bool  g_busy = false;
static DWORD g_start = 0;
static float g_scroll = 0;
static bool  g_dragScroll = false;
static float g_dragY0 = 0, g_dragOff0 = 0;
static int   g_hoverBtn = 0;
static int   g_hoverRow = -1;

static D2D1_RECT_F g_list{}, g_track{}, g_rootBox{};
static std::vector<UiBtn> g_btns;
static std::vector<D2D1_RECT_F> g_chips;
static std::vector<int> g_chipIds;
static std::vector<int> g_chipKind;   // 0 最小体积 1 类型

struct RowRef { float y; float h; int g; int f; };   // f=-1 分组头
static std::vector<RowRef> g_rows;

static long long SelBytes()
{
    long long b = 0;
    for (auto& g : g_groups)
        for (auto& f : g.files)
            if (f.selected) b += f.size;
    return b;
}

static int SelCount()
{
    int n = 0;
    for (auto& g : g_groups)
        for (auto& f : g.files)
            if (f.selected) ++n;
    return n;
}

static long long TotalWaste()
{
    long long b = 0;
    for (auto& g : g_groups) b += g.waste;
    return b;
}

// ------------------------------------------------------------------ 扫描
static bool TypeMatch(const std::wstring& path, int filter)
{
    if (filter == 0) return true;
    int cat = ExtCat(PathExt(path));
    int want = filter == 1 ? 2 : filter == 2 ? 1 : filter == 3 ? 4 : filter == 4 ? 3 : 5;
    return cat == want;
}

// 整机扫描时只跳过明显与"用户数据重复"无关的目录和系统大文件
static std::vector<std::wstring> FixedDrives()
{
    std::vector<std::wstring> out;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i)
    {
        if (!(mask & (1u << i))) continue;
        std::wstring d(1, (wchar_t)(L'A' + i));
        d += L":\\";
        if (GetDriveTypeW(d.c_str()) == DRIVE_FIXED) out.push_back(d);
    }
    return out;
}

static std::vector<std::wstring> ScopeRoots()
{
    std::vector<std::wstring> drv = FixedDrives();
    if (g_cfg.dupScope == -1)
    {
        if (!g_cfg.dupRoot.empty() && DirExists(g_cfg.dupRoot))
            return std::vector<std::wstring>{ g_cfg.dupRoot };
        return drv;
    }
    if (g_cfg.dupScope >= 1 && g_cfg.dupScope <= (int)drv.size())
        return std::vector<std::wstring>{ drv[g_cfg.dupScope - 1] };
    return drv;   // 0 = 整台电脑
}

static std::wstring ScopeLabel()
{
    if (g_cfg.dupScope == -1 && !g_cfg.dupRoot.empty()) return ShortPath(g_cfg.dupRoot);
    std::vector<std::wstring> drv = FixedDrives();
    if (g_cfg.dupScope >= 1 && g_cfg.dupScope <= (int)drv.size())
        return drv[g_cfg.dupScope - 1] + L" 整个分区";
    std::wstring s = L"整台电脑";
    if (!drv.empty())
    {
        s += L"（";
        for (size_t i = 0; i < drv.size(); ++i)
        {
            if (i) s += L" ";
            s += drv[i].substr(0, 2);
        }
        s += L"）";
    }
    return s;
}

static bool SkipDirName(const std::wstring& name)
{
    // 这些目录里的"重复"大多是程序自己故意放的副本，删了会把软件弄坏
    static const wchar_t* skip[] = { L"Windows", L"$Recycle.Bin", L"System Volume Information",
                                     L"Recovery", L"WinSxS", L"Program Files",
                                     L"Program Files (x86)", L"ProgramData", L"PerfLogs",
                                     L"MSOCache", L"Windows.old", nullptr };
    for (int i = 0; skip[i]; ++i)
        if (_wcsicmp(name.c_str(), skip[i]) == 0) return true;
    return false;
}

static bool SkipFileName(const std::wstring& name)
{
    static const wchar_t* skip[] = { L"pagefile.sys", L"hiberfil.sys", L"swapfile.sys",
                                     L"DumpStack.log.tmp", nullptr };
    for (int i = 0; skip[i]; ++i)
        if (_wcsicmp(name.c_str(), skip[i]) == 0) return true;
    return false;
}

static void EnumDir(DupJob* job, const std::wstring& dir, long long minSize, int typeFilter, int depth)
{
    if (job->cancel || depth > 64) return;
    if (job->scanned > 4000000) return;   // 整机扫也不会无限吃内存

    std::wstring pattern = dir;
    if (!pattern.empty() && pattern.back() != L'\\') pattern += L'\\';
    pattern += L'*';

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(LongPath(pattern).c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (job->cancel) break;
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 ||
            (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        std::wstring full = pattern.substr(0, pattern.size() - 1) + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (g_cfg.dupSkipSys && SkipDirName(fd.cFileName)) continue;
            EnumDir(job, full, minSize, typeFilter, depth + 1);
            continue;
        }
        long long sz = ((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (sz < minSize || sz <= 0) continue;
        if (!TypeMatch(full, typeFilter)) continue;
        if (g_cfg.dupSkipSys && SkipFileName(fd.cFileName)) continue;

        Cand c;
        c.path = full;
        c.size = sz;
        ULARGE_INTEGER u;
        u.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        u.HighPart = fd.ftLastWriteTime.dwHighDateTime;
        c.ft = (long long)u.QuadPart;
        job->cands.push_back(c);
        InterlockedIncrement64(&job->scanned);
        InterlockedExchangeAdd64(&job->bytes, sz);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static bool HashFile(const std::wstring& path, uint64_t* out)
{
    HANDLE h = CreateFileW(LongPath(path).c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    Xx64 xx;
    xx.Init();
    const DWORD kBuf = 1 << 20;
    static thread_local std::vector<unsigned char> buf;
    if (buf.empty()) buf.resize(kBuf);
    bool ok = true;
    for (;;)
    {
        DWORD read = 0;
        if (!ReadFile(h, buf.data(), kBuf, &read, nullptr)) { ok = false; break; }
        if (read == 0) break;
        xx.Update(buf.data(), read);
    }
    CloseHandle(h);
    if (!ok) return false;
    *out = xx.Digest();
    return true;
}

struct HashCtx { DupJob* job; LONG64 next; };

static DWORD WINAPI HashWorker(LPVOID p)
{
    HashCtx* ctx = (HashCtx*)p;
    DupJob* job = ctx->job;
    for (;;)
    {
        if (job->cancel) break;
        LONG64 i = InterlockedIncrement64(&job->hashNext) - 1;   // 所有线程共用一个游标
        if (i >= (LONG64)job->cands.size()) break;
        Cand& c = job->cands[(size_t)i];
        uint64_t hv = 0;
        c.ok = HashFile(c.path, &hv);
        c.hash = hv;
        InterlockedIncrement64(&job->hashDone);
    }
    return 0;
}

static DWORD WINAPI DupThread(LPVOID p)
{
    DupJob* job = (DupJob*)p;
    lstrcpynW(job->phase, L"正在枚举文件…", 120);
    job->stage = 0;
    long long minSize = (long long)job->minMB * 1024 * 1024;
    for (size_t i = 0; i < g_roots.size(); ++i)
    {
        if (job->cancel) break;
        EnumDir(job, g_roots[i], minSize, g_cfg.dupType, 0);
    }

    if (!job->cancel)
    {
        lstrcpynW(job->phase, L"按大小分桶…", 120);
        std::sort(job->cands.begin(), job->cands.end(),
                  [](const Cand& a, const Cand& b) { return a.size < b.size; });

        // 只保留「同样大小至少两份」的候选
        std::vector<Cand> keep;
        size_t i = 0;
        while (i < job->cands.size())
        {
            size_t j = i;
            while (j < job->cands.size() && job->cands[j].size == job->cands[i].size) ++j;
            if (j - i >= 2)
                for (size_t k = i; k < j; ++k) keep.push_back(job->cands[k]);
            i = j;
        }
        job->cands.swap(keep);
        job->stage = 1;
        InterlockedExchange64(&job->hashTotal, (LONG64)job->cands.size());

        lstrcpynW(job->phase, L"逐块校验文件内容…", 120);
        int threads = (int)std::min<unsigned>(8, std::max<unsigned>(2, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));
        std::vector<HashCtx> ctxs(threads);
        std::vector<HANDLE> hs;
        for (int t = 0; t < threads; ++t)
        {
            ctxs[t].job = job;
            ctxs[t].next = 0;
            HANDLE h = CreateThread(nullptr, 0, HashWorker, &ctxs[t], 0, nullptr);
            if (h) hs.push_back(h);
        }
        if (!hs.empty()) WaitForMultipleObjects((DWORD)hs.size(), hs.data(), TRUE, INFINITE);
        for (HANDLE h : hs) CloseHandle(h);

        // 按 (大小, 哈希) 归组
        if (!job->cancel)
        {
            std::sort(job->cands.begin(), job->cands.end(), [](const Cand& a, const Cand& b) {
                if (a.size != b.size) return a.size < b.size;
                return a.hash < b.hash;
            });
            size_t k = 0;
            while (k < job->cands.size())
            {
                size_t e = k;
                while (e < job->cands.size() && job->cands[e].size == job->cands[k].size &&
                       job->cands[e].hash == job->cands[k].hash && job->cands[e].ok && job->cands[k].ok)
                    ++e;
                if (e - k >= 2)
                {
                    DupGroup g;
                    g.size = job->cands[k].size;
                    for (size_t m = k; m < e; ++m)
                    {
                        DupFile f;
                        f.path = job->cands[m].path;
                        f.size = job->cands[m].size;
                        f.ft = job->cands[m].ft;
                        g.files.push_back(f);
                    }
                    g.waste = g.size * (long long)(g.files.size() - 1);
                    g.expanded = true;
                    job->groups.push_back(g);
                }
                k = e > k ? e : k + 1;
            }
            std::sort(job->groups.begin(), job->groups.end(),
                      [](const DupGroup& a, const DupGroup& b) { return a.waste > b.waste; });
        }
    }

    lstrcpynW(job->phase, job->cancel ? L"已停止" : L"完成", 120);
    job->stage = 2;
    InterlockedExchange(&job->done, 1);
    return 0;
}

void DupStartScan()
{
    if (g_busy) return;
    g_roots = ScopeRoots();
    if (g_roots.empty())
    {
        Toast(L"没有找到可扫描的分区");
        return;
    }
    if (g_job) { delete g_job; g_job = nullptr; }
    g_job = new DupJob();
    // 整台电脑 + 「全部体积」会把几十万个碎文件都拉去校验，得好几十分钟，没意义；
    // 这种情况自动从 1 MB 起算，并在标题上说明。
    g_job->minMB = g_cfg.dupMinMB;
    if (g_cfg.dupScope == 0 && g_job->minMB == 0) g_job->minMB = 1;
    g_groups.clear();
    g_rows.clear();
    g_scroll = 0;
    g_busy = true;
    g_start = GetTickCount();
    lstrcpynW(g_job->phase, L"准备中…", 120);
    HANDLE th = CreateThread(nullptr, 0, DupThread, g_job, 0, nullptr);
    if (th) CloseHandle(th);
    else { g_busy = false; Toast(L"扫描线程创建失败"); }
}

void DupStopScan()
{
    if (g_job) g_job->cancel = 1;
}

bool DupBusy() { return g_busy; }

// ------------------------------------------------------------------ 布局
static const wchar_t* kMinNames[] = { L"全部", L"≥ 1 MB", L"≥ 10 MB", L"≥ 100 MB" };
static const int kMinValues[] = { 0, 1, 10, 100 };
static const wchar_t* kTypeNames[] = { L"全部类型", L"图片", L"视频", L"文档", L"音频", L"压缩包" };

void DupLayout()
{
    float left = g_content.left;
    float right = g_content.right;
    float top = g_content.top + kHeaderH;

    float row1 = g_content.top + kHeaderH;          // 页头下面才是路径行，别压住标题
    float row2 = row1 + 42;                          // 选项行

    g_btns.clear();
    UiBtn b;
    b.r = D2D1::RectF(right - 118, row1, right, row1 + kBtnH);
    b.text = g_busy ? L"停止" : L"开始查找";
    b.id = 1;
    b.kind = g_busy ? 2 : 1;
    g_btns.push_back(b);

    b.r = D2D1::RectF(right - 246, row1, right - 128, row1 + kBtnH);
    b.text = L"选择文件夹";
    b.id = 2;
    b.kind = 0;
    g_btns.push_back(b);

    g_rootBox = D2D1::RectF(left, row1 + 1, right - 256, row1 + 35);

    // 第二行：扫哪里（整台电脑 / 单个分区 / 自定义目录）+ 是否跳过系统目录
    g_chips.clear();
    g_chipIds.clear();
    g_chipKind.clear();
    float row2y = row2 + 2;
    float sx = left + TextWidthOf(FT_SMALL, L"扫描范围") + 10;
    {
        std::vector<std::wstring> drv = FixedDrives();
        std::wstring label = L"整台电脑";
        int w = TextWidthOf(FT_SMALL, label) + 24;
        g_chips.push_back(D2D1::RectF(sx, row2y, sx + w, row2y + 28));
        g_chipIds.push_back(0);
        g_chipKind.push_back(2);
        sx += w + 6;
        for (size_t i = 0; i < drv.size(); ++i)
        {
            std::wstring dn = drv[i].substr(0, 2);
            w = TextWidthOf(FT_SMALL, dn) + 24;
            g_chips.push_back(D2D1::RectF(sx, row2y, sx + w, row2y + 28));
            g_chipIds.push_back((int)i + 1);
            g_chipKind.push_back(2);
            sx += w + 6;
        }
        w = TextWidthOf(FT_SMALL, L"跳过系统与程序目录") + 24;
        g_chips.push_back(D2D1::RectF(sx + 18, row2y, sx + 18 + w, row2y + 28));
        g_chipIds.push_back(1);
        g_chipKind.push_back(3);
    }

    float x = left + TextWidthOf(FT_SMALL, L"最小体积") + 10;
    float y = row2 + 44;
    for (int i = 0; i < 4; ++i)
    {
        int w = TextWidthOf(FT_SMALL, kMinNames[i]) + 24;
        g_chips.push_back(D2D1::RectF(x, y, x + w, y + 28));
        g_chipIds.push_back(kMinValues[i]);
        g_chipKind.push_back(0);
        x += w + 6;
    }
    x += 26;
    for (int i = 0; i < 6; ++i)
    {
        int w = TextWidthOf(FT_SMALL, kTypeNames[i]) + 24;
        g_chips.push_back(D2D1::RectF(x, y, x + w, y + 28));
        g_chipIds.push_back(i);
        g_chipKind.push_back(1);
        x += w + 6;
    }

    g_list = D2D1::RectF(left, y + 42, right, g_content.bottom - 52);
    g_track = D2D1::RectF(right - 10, g_list.top + 4, right - 2, g_list.bottom - 4);
}

// ------------------------------------------------------------------ 行
static void BuildRows()
{
    g_rows.clear();
    float y = 0;
    for (int gi = 0; gi < (int)g_groups.size(); ++gi)
    {
        RowRef h;
        h.y = y;
        h.h = 48;
        h.g = gi;
        h.f = -1;
        g_rows.push_back(h);
        y += h.h;
        if (g_groups[gi].expanded)
        {
            for (int fi = 0; fi < (int)g_groups[gi].files.size(); ++fi)
            {
                RowRef r;
                r.y = y;
                r.h = 36;
                r.g = gi;
                r.f = fi;
                g_rows.push_back(r);
                y += r.h;
            }
        }
    }
}

static float RowsHeight()
{
    if (g_rows.empty()) return 0;
    const RowRef& last = g_rows.back();
    return last.y + last.h;
}

// ------------------------------------------------------------------ 绘制
void DupPaint(ID2D1RenderTarget* rt)
{
    wchar_t sub[512];
    if (g_busy && g_job)
    {
        long long scanned = g_job->scanned;
        long long bytes = g_job->bytes;
        swprintf(sub, 512, L"%ls · 候选 %ls 个 · %ls 待比", g_job->phase,
                 FmtInt(scanned).c_str(), FmtSize(bytes).c_str());
    }
    else if (!g_groups.empty())
    {
        long long files = 0;
        for (auto& g : g_groups) files += (long long)g.files.size();
        swprintf(sub, 512, L"%d 组重复 · 涉及 %ls 个文件 · 最多可释放 %ls",
                 (int)g_groups.size(), FmtInt(files).c_str(), FmtSize(TotalWaste()).c_str());
    }
    else
    {
        lstrcpynW(sub, L"同样的文件存了好几份？按内容比一遍，把多出来的那份清掉", 500);
    }
    UiPageHeader(rt, L"重复文件", sub);

    for (auto& b : g_btns) DrawBtn(rt, b, g_hoverBtn == b.id);

    // 路径框：显示当前扫描范围
    FillRRect(rt, g_rootBox, 8.0f, g_th.field);
    StrokeRRect(rt, g_rootBox, 8.0f, g_th.lineSoft);
    DrawText(rt, D2D1::RectF(g_rootBox.left + 12, g_rootBox.top, g_rootBox.right - 12, g_rootBox.bottom),
             ScopeLabel(), FT_SMALL, g_th.fg2, AL_LEFT);

    // 第二行：扫描范围
    DrawText(rt, D2D1::RectF(g_content.left, g_content.top + kHeaderH + 44, g_content.left + 64,
                             g_content.top + kHeaderH + 72),
             L"扫描范围", FT_SMALL, g_th.fg3, AL_LEFT);
    // 第三行：体积与类型
    DrawText(rt, D2D1::RectF(g_content.left, g_content.top + kHeaderH + 86, g_content.left + 60,
                             g_content.top + kHeaderH + 114),
             L"最小体积", FT_SMALL, g_th.fg3, AL_LEFT);
    for (size_t i = 0; i < g_chips.size(); ++i)
    {
        bool on = false;
        std::wstring label;
        if (g_chipKind[i] == 0)
        {
            on = (g_cfg.dupMinMB == g_chipIds[i]);
            label = kMinNames[0];
            for (int k = 0; k < 4; ++k) if (kMinValues[k] == g_chipIds[i]) label = kMinNames[k];
        }
        else if (g_chipKind[i] == 1)
        {
            on = (g_cfg.dupType == g_chipIds[i]);
            label = kTypeNames[(g_chipIds[i] >= 0 && g_chipIds[i] < 6) ? g_chipIds[i] : 0];
        }
        else if (g_chipKind[i] == 2)
        {
            on = (g_cfg.dupScope == g_chipIds[i]);
            if (g_chipIds[i] == 0) label = L"整台电脑";
            else
            {
                std::vector<std::wstring> drv = FixedDrives();
                int di = g_chipIds[i] - 1;
                label = (di >= 0 && di < (int)drv.size()) ? drv[di].substr(0, 2) : L"?";
            }
        }
        else { on = (g_cfg.dupSkipSys != 0); label = L"跳过系统与程序目录"; }

        D2D1_RECT_F r = g_chips[i];
        FillRRect(rt, r, 14.0f, on ? g_th.accentDim : g_th.panel);
        if (!on) StrokeRRect(rt, r, 14.0f, g_th.lineSoft);
        DrawText(rt, r, label, FT_SMALL, on ? g_th.accent : g_th.fg2, AL_CENTER);
    }

    // 结果
    if (g_busy)
    {
        D2D1_RECT_F card = D2D1::RectF(g_list.left, g_list.top, g_list.right, g_list.bottom);
        DrawCard(rt, card, 10.0f);
        float cx = (card.left + card.right) * 0.5f;
        DrawSpinner(rt, cx, card.top + 120, 18.0f, (float)(GetTickCount() % 1200) / 1200.0f * 6.2832f);
        DrawText(rt, D2D1::RectF(card.left, card.top + 148, card.right, card.top + 176),
                 g_job ? g_job->phase : L"准备中", FT_H2, g_th.fg, AL_CENTER);

        wchar_t line[256];
        if (g_job && g_job->hashTotal > 0)
        {
            long long done = g_job->hashDone, total = g_job->hashTotal;
            double pct = total > 0 ? (double)done * 100.0 / (double)total : 0;
            swprintf(line, 256, L"校验 %ls / %ls 个候选文件（%ls）",
                     FmtInt(done).c_str(), FmtInt(total).c_str(), FmtPct(pct).c_str());
            DrawText(rt, D2D1::RectF(card.left + 60, card.top + 184, card.right - 60, card.top + 206),
                     line, FT_SMALL, g_th.fg2, AL_CENTER);
            DrawBar(rt, D2D1::RectF(card.left + 80, card.top + 216, card.right - 80, card.top + 224),
                    (float)(total ? (double)done / (double)total : 0), g_th.accent, g_th.lineSoft);
        }
        else if (g_job)
        {
            swprintf(line, 256, L"已找到 %ls 个候选文件 · %ls",
                     FmtInt(g_job->scanned).c_str(), FmtSize(g_job->bytes).c_str());
            DrawText(rt, D2D1::RectF(card.left + 60, card.top + 184, card.right - 60, card.top + 210),
                     line, FT_SMALL, g_th.fg2, AL_CENTER);
        }
        if (g_job && g_job->minMB != g_cfg.dupMinMB)
        {
            wchar_t note[256];
            swprintf(note, 256, L"整台电脑扫描时自动跳过 %d MB 以下的碎文件；勾着「跳过系统与程序目录」时，"
                                L"Windows、Program Files、ProgramData、Windows.old 这些位置不参与比较。", g_job->minMB);
            DrawText(rt, D2D1::RectF(card.left + 60, card.top + 240, card.right - 60, card.top + 266),
                     note, FT_TINY, g_th.fg3, AL_CENTER);
        }
        return;
    }

    FillRRect(rt, g_list, 10.0f, g_th.panel);
    StrokeRRect(rt, g_list, 10.0f, g_th.lineSoft);

    if (g_groups.empty())
    {
        DrawText(rt, g_list, L"还没有结果。选好扫描范围，点右上角「开始查找」。", FT_BODY, g_th.fg3, AL_CENTER);
        return;
    }

    BuildRows();
    float viewH = g_list.bottom - g_list.top - 6;
    float contentH = RowsHeight();
    float maxS = ScrollMax(contentH, viewH);
    if (g_scroll > maxS) g_scroll = maxS;
    if (g_scroll < 0) g_scroll = 0;

    rt->PushAxisAlignedClip(D2D1::RectF(g_list.left + 1, g_list.top + 2, g_list.right - 12, g_list.bottom - 2),
                            D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < (int)g_rows.size(); ++i)
    {
        const RowRef& r = g_rows[i];
        float y = g_list.top + 4 + r.y - g_scroll;
        if (y + r.h < g_list.top || y > g_list.bottom) continue;
        DupGroup& g = g_groups[r.g];

        if (r.f < 0)
        {
            D2D1_RECT_F rr = D2D1::RectF(g_list.left + 2, y, g_list.right - 12, y + r.h);
            if (i == g_hoverRow) FillRect(rt, rr, g_th.hover);
            DrawText(rt, D2D1::RectF(rr.left + 14, rr.top, rr.left + 30, rr.top + r.h),
                     g.expanded ? L"\uE70D" : L"\uE76C", FT_TINY, g_th.fg3, AL_CENTER);
            wchar_t t[256];
            swprintf(t, 256, L"%d 份相同 · 可释放 %ls", (int)g.files.size(), FmtSize(g.waste).c_str());
            DrawText(rt, D2D1::RectF(rr.left + 34, rr.top + 6, rr.right - 320, rr.top + 26),
                     t, FT_BODYB, g_th.fg, AL_LEFT);
            DrawText(rt, D2D1::RectF(rr.left + 34, rr.top + 25, rr.right - 320, rr.top + 44),
                     L"每个文件 " + FmtSize(g.size), FT_TINY, g_th.fg3, AL_LEFT);

            UiBtn kb;
            kb.r = D2D1::RectF(rr.right - 300, rr.top + 11, rr.right - 214, rr.top + 37);
            kb.text = L"保留最新";
            kb.kind = 3;
            DrawBtn(rt, kb, g_hoverBtn == 900 + r.g);
            kb.r = D2D1::RectF(rr.right - 208, rr.top + 11, rr.right - 122, rr.top + 37);
            kb.text = L"保留最旧";
            DrawBtn(rt, kb, g_hoverBtn == 1000 + r.g);
            DrawLine(rt, g_list.left + 12, y + r.h - 0.5f, g_list.right - 12, y + r.h - 0.5f, g_th.lineSoft);
        }
        else
        {
            DupFile& f = g.files[r.f];
            D2D1_RECT_F rr = D2D1::RectF(g_list.left + 2, y, g_list.right - 12, y + r.h);
            if (f.selected) FillRect(rt, rr, g_th.sel);
            else if (i == g_hoverRow) FillRect(rt, rr, g_th.hover);
            D2D1_RECT_F chk = D2D1::RectF(rr.left + 40, rr.top + 10, rr.left + 56, rr.top + 26);
            DrawCheck(rt, chk, f.selected, i == g_hoverRow);
            DrawText(rt, D2D1::RectF(rr.left + 66, rr.top, rr.right - 260, rr.bottom),
                     ShortPath(f.path), FT_SMALL, g_th.fg2, AL_LEFT);
            DrawText(rt, D2D1::RectF(rr.right - 260, rr.top, rr.right - 140, rr.bottom),
                     FmtTime(f.ft), FT_TINY, g_th.fg3, AL_LEFT);
            DrawText(rt, D2D1::RectF(rr.right - 136, rr.top, rr.right - 14, rr.bottom),
                     FmtSize(f.size), FT_TINY, g_th.fg3, AL_RIGHT);
        }
    }
    rt->PopAxisAlignedClip();

    DrawVScroll(rt, g_track, contentH, viewH, g_scroll, g_dragScroll);

    // 底部操作
    int sel = SelCount();
    std::wstring tip;
    if (sel == 0) tip = L"勾选要清掉的那几份，默认建议每组留一份";
    else
    {
        wchar_t b[256];
        swprintf(b, 256, L"已选 %d 个文件 · 可释放 %ls", sel, FmtSize(SelBytes()).c_str());
        tip = b;
    }
    DrawText(rt, D2D1::RectF(g_content.left, g_content.bottom - 42, g_content.right - 300, g_content.bottom - 8),
             tip, FT_SMALL, sel ? g_th.fg : g_th.fg3, AL_LEFT);

    UiBtn del;
    del.r = D2D1::RectF(g_content.right - 150, g_content.bottom - 44, g_content.right, g_content.bottom - 8);
    del.text = L"移到回收站";
    del.kind = 2;
    del.enabled = sel > 0;
    DrawBtn(rt, del, g_hoverBtn == 1);

    UiBtn clr;
    clr.r = D2D1::RectF(g_content.right - 268, g_content.bottom - 44, g_content.right - 160, g_content.bottom - 8);
    clr.text = L"取消选择";
    clr.kind = 0;
    clr.enabled = sel > 0;
    DrawBtn(rt, clr, g_hoverBtn == 2);
}

// ------------------------------------------------------------------ 交互
static int RowAt(float x, float y)
{
    if (!InRect(g_list, x, y)) return -1;
    float rel = y - (g_list.top + 4) + g_scroll;
    for (int i = 0; i < (int)g_rows.size(); ++i)
        if (rel >= g_rows[i].y && rel < g_rows[i].y + g_rows[i].h) return i;
    return -1;
}

static void SelectGroupKeepLatest(int gi, bool latest)
{
    if (gi < 0 || gi >= (int)g_groups.size()) return;
    DupGroup& g = g_groups[gi];
    int keep = 0;
    for (int i = 1; i < (int)g.files.size(); ++i)
    {
        bool newer = g.files[i].ft > g.files[keep].ft;
        if (latest ? newer : !newer) keep = i;
    }
    for (int i = 0; i < (int)g.files.size(); ++i) g.files[i].selected = (i != keep);
    g.expanded = true;
    BuildRows();
}

static void DeleteSelected()
{
    std::vector<std::wstring> paths;
    long long bytes = 0;
    for (auto& g : g_groups)
        for (auto& f : g.files)
            if (f.selected) { paths.push_back(f.path); bytes += f.size; }
    if (paths.empty()) { Toast(L"先勾选要清掉的文件"); return; }

    wchar_t q[512];
    swprintf(q, 512, L"把 %d 个文件移到回收站？\n\n共 %ls。回收站清空之前都可以还原。",
             (int)paths.size(), FmtSize(bytes).c_str());
    if (MessageBoxW(g_hwnd, q, L"清理重复文件", MB_YESNO | MB_ICONQUESTION) != IDYES) return;

    if (!MoveToRecycleBin(paths))
    {
        Toast(L"删除失败：部分文件可能正在使用或没有权限");
        return;
    }

    for (auto& g : g_groups)
    {
        std::vector<DupFile> remain;
        for (auto& f : g.files)
            if (!f.selected) remain.push_back(f);
        g.files.swap(remain);
        g.waste = g.files.size() > 1 ? g.size * (long long)(g.files.size() - 1) : 0;
    }
    g_groups.erase(std::remove_if(g_groups.begin(), g_groups.end(),
                                  [](const DupGroup& g) { return g.files.size() < 2; }),
                   g_groups.end());
    BuildRows();
    Toast(L"已移到回收站");
}

static void ShowDupMenu(float x, float y)
{
    int ri = RowAt(x, y);
    if (ri < 0) return;
    const RowRef& row = g_rows[ri];
    HMENU m = CreatePopupMenu();
    if (row.f >= 0)
    {
        AppendMenuW(m, MF_STRING, 1, L"在资源管理器中显示");
        AppendMenuW(m, MF_STRING, 2, L"复制完整路径");
        AppendMenuW(m, MF_STRING, 3, L"只勾选这一个");
    }
    else
    {
        AppendMenuW(m, MF_STRING, 3, L"勾选这一组里除最新以外");
        AppendMenuW(m, MF_STRING, 4, L"勾选这一组里除最旧以外");
        AppendMenuW(m, MF_STRING, 5, L"取消这一组的选择");
    }
    POINT pt;
    GetCursorPos(&pt);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, (int)pt.x, (int)pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == 0) return;

    if (cmd == 1 && row.f >= 0)
    {
        RevealInExplorer(g_groups[row.g].files[row.f].path, true);
    }
    else if (cmd == 2 && row.f >= 0)
    {
        ClipPutText(g_groups[row.g].files[row.f].path);
        Toast(L"路径已复制");
    }
    else if (cmd == 3 && row.f >= 0)
    {
        for (auto& f : g_groups[row.g].files) f.selected = false;
        g_groups[row.g].files[row.f].selected = true;
    }
    else if (cmd == 3 && row.f < 0) SelectGroupKeepLatest(row.g, true);
    else if (cmd == 4 && row.f < 0) SelectGroupKeepLatest(row.g, false);
    else if (cmd == 5 && row.f < 0)
    {
        for (auto& f : g_groups[row.g].files) f.selected = false;
    }
}

bool DupClick(float x, float y, bool right)
{
    for (auto& b : g_btns)
    {
        if (InRect(b.r, x, y))
        {
            if (b.id == 1)
            {
                if (g_busy) { DupStopScan(); Toast(L"正在停止…"); }
                else DupStartScan();
            }
            else if (b.id == 2)
            {
                std::wstring dir;
                if (PickFolder(g_hwnd, L"选择要检查重复文件的文件夹", &dir))
                {
                    g_cfg.dupScope = -1;
                    g_cfg.dupRoot = dir;
                    g_groups.clear();
                    g_rows.clear();
                    g_scroll = 0;
                }
            }
            return true;
        }
    }
    for (size_t i = 0; i < g_chips.size(); ++i)
    {
        if (InRect(g_chips[i], x, y))
        {
            if (g_chipKind[i] == 0) g_cfg.dupMinMB = g_chipIds[i];
            else if (g_chipKind[i] == 1) g_cfg.dupType = g_chipIds[i];
            else if (g_chipKind[i] == 2) g_cfg.dupScope = g_chipIds[i];
            else g_cfg.dupSkipSys = g_cfg.dupSkipSys ? 0 : 1;
            return true;
        }
    }
    if (right) { ShowDupMenu(x, y); return true; }

    // 底部按钮
    D2D1_RECT_F del = D2D1::RectF(g_content.right - 150, g_content.bottom - 44,
                                  g_content.right, g_content.bottom - 8);
    if (InRect(del, x, y)) { DeleteSelected(); return true; }
    D2D1_RECT_F clr = D2D1::RectF(g_content.right - 268, g_content.bottom - 44,
                                  g_content.right - 160, g_content.bottom - 8);
    if (InRect(clr, x, y))
    {
        for (auto& g : g_groups) for (auto& f : g.files) f.selected = false;
        return true;
    }

    int ri = RowAt(x, y);
    if (ri >= 0)
    {
        BuildRows();
        const RowRef& row = g_rows[ri];
        if (row.f < 0)
        {
            DupGroup& g = g_groups[row.g];
            // 分组头上的「保留最新/最旧」按钮
            float y0 = g_list.top + 4 + row.y - g_scroll;
            D2D1_RECT_F kb1 = D2D1::RectF(g_list.right - 312, y0 + 11, g_list.right - 226, y0 + 37);
            D2D1_RECT_F kb2 = D2D1::RectF(g_list.right - 220, y0 + 11, g_list.right - 134, y0 + 37);
            if (InRect(kb1, x, y)) { SelectGroupKeepLatest(row.g, true); return true; }
            if (InRect(kb2, x, y)) { SelectGroupKeepLatest(row.g, false); return true; }
            g.expanded = !g.expanded;
            BuildRows();
            return true;
        }
        DupFile& f = g_groups[row.g].files[row.f];
        f.selected = !f.selected;
        return true;
    }

    // 滚动条
    float viewH = g_list.bottom - g_list.top - 6;
    float contentH = RowsHeight();
    D2D1_RECT_F thumb;
    if (x >= g_track.left - 6 && ScrollThumbRect(g_track, contentH, viewH, g_scroll, &thumb) &&
        y >= thumb.top && y <= thumb.bottom)
    {
        g_dragScroll = true;
        g_dragY0 = y;
        g_dragOff0 = g_scroll;
        return true;
    }
    return false;
}

bool DupDblClick(float x, float y)
{
    int ri = RowAt(x, y);
    if (ri < 0 || ri >= (int)g_rows.size()) return false;
    const RowRef& row = g_rows[ri];
    if (row.f < 0) return false;
    RevealInExplorer(g_groups[row.g].files[row.f].path, true);
    return true;
}

void DupMove(float x, float y)
{
    int oldBtn = g_hoverBtn, oldRow = g_hoverRow;
    g_hoverBtn = 0;
    for (auto& b : g_btns) if (InRect(b.r, x, y)) g_hoverBtn = b.id;
    for (size_t i = 0; i < g_chips.size(); ++i) if (InRect(g_chips[i], x, y)) g_hoverBtn = 500 + (int)i;

    D2D1_RECT_F del = D2D1::RectF(g_content.right - 150, g_content.bottom - 44,
                                  g_content.right, g_content.bottom - 8);
    if (InRect(del, x, y)) g_hoverBtn = 1;
    D2D1_RECT_F clr = D2D1::RectF(g_content.right - 268, g_content.bottom - 44,
                                  g_content.right - 160, g_content.bottom - 8);
    if (InRect(clr, x, y)) g_hoverBtn = 2;

    g_hoverRow = RowAt(x, y);
    // 分组头按钮的悬停
    if (g_hoverRow >= 0 && g_hoverRow < (int)g_rows.size() && g_rows[g_hoverRow].f < 0)
    {
        float y0 = g_list.top + 4 + g_rows[g_hoverRow].y - g_scroll;
        if (y >= y0 + 11 && y <= y0 + 37)
        {
            if (x >= g_list.right - 312 && x <= g_list.right - 226) g_hoverBtn = 900 + g_rows[g_hoverRow].g;
            else if (x >= g_list.right - 220 && x <= g_list.right - 134) g_hoverBtn = 1000 + g_rows[g_hoverRow].g;
        }
    }

    g_hover.cursor = (g_hoverBtn || g_hoverRow >= 0) ? 1 : 0;
    if (oldBtn != g_hoverBtn || oldRow != g_hoverRow) Invalidate();
}

bool DupWheel(float x, float y, int delta)
{
    if (!InRect(g_list, x, y)) return false;
    float viewH = g_list.bottom - g_list.top - 6;
    float maxS = ScrollMax(RowsHeight(), viewH);
    g_scroll -= delta / 120.0f * 120.0f;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > maxS) g_scroll = maxS;
    return true;
}

bool DupKey(int vk, bool ctrl, bool shift)
{
    if (vk == VK_F5 && !g_busy) { DupStartScan(); return true; }
    if (ctrl && vk == 'A')
    {
        for (auto& g : g_groups) for (auto& f : g.files) f.selected = true;
        return true;
    }
    if (vk == VK_DELETE) { DeleteSelected(); return true; }
    return false;
}

void DupActivate()
{
    // 默认整台电脑；之前选过自定义目录就沿用，目录没了则退回整机
    if (g_cfg.dupScope == -1 && (g_cfg.dupRoot.empty() || !DirExists(g_cfg.dupRoot)))
        g_cfg.dupScope = 0;
}

void DupTick()
{
    if (!g_busy) return;
    if (g_job && g_job->done)
    {
        g_groups.swap(g_job->groups);
        g_busy = false;
        g_scroll = 0;
        for (auto& g : g_groups) g.expanded = (g.waste >= 20LL * 1024 * 1024);
        BuildRows();
        if (g_groups.empty()) Toast(L"没有发现重复文件");
        else
        {
            wchar_t t[256];
            swprintf(t, 256, L"找到 %d 组重复，最多可释放 %ls",
                     (int)g_groups.size(), FmtSize(TotalWaste()).c_str());
            Toast(t);
        }
    }
    Invalidate();
}

bool DupCaptured() { return g_dragScroll; }

void DupDragTo(float x, float y)
{
    if (!g_dragScroll) return;
    float viewH = g_list.bottom - g_list.top - 6;
    float contentH = RowsHeight();
    float maxS = ScrollMax(contentH, viewH);
    float trackH = g_track.bottom - g_track.top;
    float thumbH = trackH * (viewH / (contentH > 0 ? contentH : 1));
    if (thumbH < 26) thumbH = 26;
    if (trackH - thumbH > 0)
        g_scroll = g_dragOff0 + (y - g_dragY0) / (trackH - thumbH) * maxS;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > maxS) g_scroll = maxS;
    Invalidate();
}

void DupRelease(float x, float y)
{
    g_dragScroll = false;
}