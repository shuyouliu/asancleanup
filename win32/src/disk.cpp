// 阿三清理 - 磁盘：后台扫描目录占用、树形列表、treemap、大文件清单
// 扫描只统计目录与文件大小，不保存每个文件的路径（大文件另存 Top N），
// 这样扫 C 盘也只需要几十 MB 内存。
#include "common.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

enum { CAT_OTHER = 0, CAT_COUNT = 8 };

struct DNode {
    std::wstring name;
    int          parent = -1;
    std::vector<int> kids;
    long long    size   = 0;    // 含子目录
    long long    files  = 0;
    long long    selfBytes = 0; // 直属文件
    long long    selfFiles = 0;
    long long    cat[CAT_COUNT] = { 0 };
    bool         hasKids = false;
};

struct BigFile {
    std::wstring path;
    long long    size = 0;
    long long    ft   = 0;
};

struct ScanJob {
    std::vector<DNode>  nodes;
    std::vector<BigFile> big;
    volatile LONG64 files = 0;
    volatile LONG64 bytes = 0;
    wchar_t cur[512] = { 0 };
    int  root = -1;
    bool finished = false;
    bool cancelled = false;
};

static ScanJob*     g_job = nullptr;        // 工作线程写
static std::vector<DNode> g_nodes;          // 主线程读
static std::vector<BigFile> g_big;
static int          g_root = -1;
static std::vector<int>  g_path;            // 面包屑
static std::vector<uint8_t> g_exp;          // 展开状态
static int          g_sel = -1;
static int          g_selBig = -1;
static float        g_treeScroll = 0;
static float        g_bigScroll = 0;
static bool         g_busy = false;
static bool         g_dragTree = false, g_dragBig = false;
static float        g_dragY0 = 0, g_dragOff0 = 0;
static DWORD        g_scanStart = 0;
static std::wstring g_lastRoot;

static D2D1_RECT_F  g_treePanel{}, g_trackTree{}, g_rightPanel{};
static D2D1_RECT_F  g_crumb{}, g_map{}, g_bigPanel{}, g_trackBig{};
static std::vector<UiBtn> g_btns;
static std::vector<int>   g_treeView;      // 可见节点（按显示顺序）
static std::vector<int>   g_treeDepth;
static int g_hoverBtn = 0, g_hoverTree = -1, g_hoverBig = -1, g_hoverCell = -1;

struct Cell { D2D1_RECT_F r; int node; int cat; long long size; std::wstring label; };
static std::vector<Cell> g_cells;
static std::vector<int>  g_drives;

static void BuildCells();

// ------------------------------------------------------------------ 扫描线程
static void ScanDir(ScanJob* job, const std::wstring& path, int parent, int depth, long long* outSize, long long* outFiles)
{
    if (job->cancelled || depth > 64) { *outSize = 0; *outFiles = 0; return; }

    int idx = (int)job->nodes.size();
    DNode n;
    n.name = PathFile(path);
    if (n.name.empty()) n.name = path;
    n.parent = parent;
    job->nodes.push_back(n);
    if (parent >= 0) job->nodes[parent].kids.push_back(idx);

    {
        const wchar_t* p = path.c_str();
        int k = 0;
        for (; p[k] && k < 500; ++k) job->cur[k] = p[k];
        job->cur[k] = 0;
    }

    std::wstring pattern = path;
    if (!pattern.empty() && pattern.back() != L'\\') pattern += L'\\';
    pattern += L'*';

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(LongPath(pattern).c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    long long total = 0, count = 0;
    std::wstring dirPrefix = pattern.substr(0, pattern.size() - 1);   // 目录前缀，拼路径时才用
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (job->cancelled) break;
            if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 ||
                (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;  // 别跟着链接转圈
                long long sub = 0, subFiles = 0;
                ScanDir(job, dirPrefix + fd.cFileName, idx, depth + 1, &sub, &subFiles);
                total += sub;
                count += subFiles;
            }
            else
            {
                long long sz = ((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                total += sz;
                count += 1;
                job->nodes[idx].selfBytes += sz;
                job->nodes[idx].selfFiles += 1;
                int cat = ExtCat(PathExt(fd.cFileName));
                if (cat < 0 || cat >= CAT_COUNT) cat = CAT_OTHER;
                job->nodes[idx].cat[cat] += sz;

                // 只有大文件才拼完整路径，百万级小文件光拼字符串就拖慢一倍
                if (sz >= 64LL * 1024 * 1024)
                {
                    BigFile bf;
                    bf.path = dirPrefix + fd.cFileName;
                    bf.size = sz;
                    ULARGE_INTEGER u;
                    u.LowPart = fd.ftLastWriteTime.dwLowDateTime;
                    u.HighPart = fd.ftLastWriteTime.dwHighDateTime;
                    bf.ft = (long long)u.QuadPart;
                    job->big.push_back(bf);
                }

                InterlockedIncrement64(&job->files);
                InterlockedExchangeAdd64(&job->bytes, sz);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    job->nodes[idx].size = total;
    job->nodes[idx].files = count;
    job->nodes[idx].hasKids = !job->nodes[idx].kids.empty();
    *outSize = total;
    *outFiles = count;
}

static DWORD WINAPI ScanThread(LPVOID param)
{
    ScanJob* job = (ScanJob*)param;
    job->nodes.reserve(4096);
    long long s = 0, f = 0;
    ScanDir(job, g_lastRoot, -1, 0, &s, &f);

    // 子目录按大小排序
    for (auto& n : job->nodes)
    {
        if (n.kids.size() > 1)
        {
            std::sort(n.kids.begin(), n.kids.end(),
                      [&](int a, int b) { return job->nodes[a].size > job->nodes[b].size; });
        }
    }
    std::sort(job->big.begin(), job->big.end(),
              [](const BigFile& a, const BigFile& b) { return a.size > b.size; });
    if (job->big.size() > 400) job->big.resize(400);

    job->finished = true;
    return 0;
}

// ------------------------------------------------------------------ 数据接管
static void BuildTreeView()
{
    g_treeView.clear();
    g_treeDepth.clear();
    if (g_nodes.empty() || g_root < 0) return;
    // 迭代式先序展开
    std::vector<std::pair<int, int>> stack;
    stack.push_back({ g_root, 0 });
    while (!stack.empty())
    {
        std::pair<int, int> cur = stack.back();
        stack.pop_back();
        int idx = cur.first;
        int depth = cur.second;
        g_treeView.push_back(idx);
        g_treeDepth.push_back(depth);
        bool open = idx < (int)g_exp.size() && g_exp[idx];
        if (open && !g_nodes[idx].kids.empty())
        {
            for (int i = (int)g_nodes[idx].kids.size() - 1; i >= 0; --i)
                stack.push_back({ g_nodes[idx].kids[i], depth + 1 });
        }
    }
}

static void TakeResult()
{
    if (!g_job || !g_job->finished) return;
    g_nodes.swap(g_job->nodes);
    g_big.swap(g_job->big);
    g_root = g_nodes.empty() ? -1 : 0;
    g_exp.assign(g_nodes.size(), 0);
    if (g_root >= 0) g_exp[g_root] = 1;
    g_path.clear();
    if (g_root >= 0) g_path.push_back(g_root);
    g_sel = g_root;
    g_selBig = -1;
    g_treeScroll = g_bigScroll = 0;
    BuildTreeView();
    BuildCells();
    Invalidate();
}

// ------------------------------------------------------------------ 起停
void DiskStartScan(const std::wstring& root)
{
    if (g_busy) return;
    if (root.empty()) return;
    g_lastRoot = root;
    g_cfg.diskRoot = root;

    if (g_job) { delete g_job; g_job = nullptr; }
    g_job = new ScanJob();
    g_nodes.clear();
    g_big.clear();
    g_root = -1;
    g_path.clear();
    g_exp.clear();
    g_sel = -1;
    g_busy = true;
    g_scanStart = GetTickCount();
    lstrcpynW(g_job->cur, root.c_str(), 500);

    HANDLE th = CreateThread(nullptr, 0, ScanThread, g_job, 0, nullptr);
    if (th) CloseHandle(th);
    else { g_busy = false; Toast(L"扫描线程创建失败"); }
    DbgLog(L"scan start: %ls", root.c_str());
}

void DiskStopScan()
{
    if (g_job) g_job->cancelled = true;
}

bool DiskBusy() { return g_busy; }

// ------------------------------------------------------------------ 布局
static float treeRowH() { return 26.0f; }

void DiskLayout()
{
    float left = g_content.left;
    float right = g_content.right;
    float top = g_content.top + kHeaderH;

    g_btns.clear();
    UiBtn b;
    b.r = D2D1::RectF(right - 128, g_content.top, right, g_content.top + kBtnH);
    b.text = g_busy ? L"停止扫描" : (g_root < 0 ? L"开始扫描" : L"重新扫描");
    b.id = 1;
    b.kind = g_busy ? 2 : 1;
    g_btns.push_back(b);

    b.r = D2D1::RectF(right - 258, g_content.top, right - 138, g_content.top + kBtnH);
    b.text = L"选择文件夹";
    b.id = 2;
    b.kind = 0;
    g_btns.push_back(b);

    b.r = D2D1::RectF(right - 372, g_content.top, right - 268, g_content.top + kBtnH);
    b.text = L"删除到回收站";
    b.id = 3;
    b.kind = 2;
    b.enabled = (g_sel >= 0 || g_selBig >= 0) && !g_busy;
    g_btns.push_back(b);

    float split = left + std::max(280.0f, (right - left) * 0.40f);
    g_treePanel = D2D1::RectF(left, top, split, g_content.bottom);
    g_trackTree = D2D1::RectF(g_treePanel.right - 10, g_treePanel.top + 44, g_treePanel.right - 2, g_treePanel.bottom - 6);

    g_rightPanel = D2D1::RectF(split + 12, top, right, g_content.bottom);
    g_crumb = D2D1::RectF(g_rightPanel.left, g_rightPanel.top, g_rightPanel.right, g_rightPanel.top + 34);

    float bigH = 208.0f;
    float mapTop = g_crumb.bottom + 6;
    float mapBottom = g_rightPanel.bottom - bigH - 8;
    if (mapBottom < mapTop + 120) mapBottom = mapTop + 120;
    g_map = D2D1::RectF(g_rightPanel.left, mapTop, g_rightPanel.right, mapBottom);

    g_bigPanel = D2D1::RectF(g_rightPanel.left, mapBottom + 8, g_rightPanel.right, g_rightPanel.bottom);
    g_trackBig = D2D1::RectF(g_bigPanel.right - 10, g_bigPanel.top + 34, g_bigPanel.right - 2, g_bigPanel.bottom - 4);

    // 布局变化后 treemap 的分块要按新矩形重算，否则窗口一改大小图就空着
    BuildCells();
}

// ------------------------------------------------------------------ treemap
static void BinaryTreemap(const std::vector<long long>& sizes, int begin, int end,
                          const D2D1_RECT_F& rect, std::vector<D2D1_RECT_F>& out)
{
    if (begin >= end) return;
    if (end - begin == 1) { out[begin] = rect; return; }

    long long total = 0;
    for (int i = begin; i < end; ++i) total += sizes[i];
    if (total <= 0)
    {
        for (int i = begin; i < end; ++i) out[i] = rect;
        return;
    }

    long long acc = 0;
    int split = begin;
    for (int i = begin; i < end - 1; ++i)
    {
        acc += sizes[i];
        if (acc * 2 >= total) { split = i + 1; break; }
        split = i + 1;
    }
    if (split <= begin) split = begin + 1;
    if (split >= end) split = end - 1;

    double ratio = (double)acc / (double)total;
    if (acc <= 0) ratio = 0.5;
    if (ratio < 0.05) ratio = 0.05;
    if (ratio > 0.95) ratio = 0.95;

    float w = rect.right - rect.left;
    float h = rect.bottom - rect.top;
    if (w >= h)
    {
        float cut = rect.left + (float)(w * ratio);
        BinaryTreemap(sizes, begin, split, D2D1::RectF(rect.left, rect.top, cut, rect.bottom), out);
        BinaryTreemap(sizes, split, end, D2D1::RectF(cut, rect.top, rect.right, rect.bottom), out);
    }
    else
    {
        float cut = rect.top + (float)(h * ratio);
        BinaryTreemap(sizes, begin, split, D2D1::RectF(rect.left, rect.top, rect.right, cut), out);
        BinaryTreemap(sizes, split, end, D2D1::RectF(rect.left, cut, rect.right, rect.bottom), out);
    }
}

static int CurNode()
{
    if (g_path.empty()) return -1;
    return g_path.back();
}

// 按完整路径找节点（只用于删除后扣减体积）
static int FindNodeByPath(const std::wstring& full)
{
    if (g_root < 0 || g_lastRoot.empty()) return -1;
    std::wstring root = g_lastRoot;
    if (!root.empty() && root.back() != L'\\') root += L'\\';
    if (full.size() < root.size()) return -1;
    if (_wcsnicmp(full.c_str(), root.c_str(), root.size()) != 0) return -1;
    std::wstring rel = full.substr(root.size());
    std::vector<std::wstring> parts;
    std::wstring cur;
    for (wchar_t c : rel)
    {
        if (c == L'\\') { if (!cur.empty()) parts.push_back(cur); cur.clear(); }
        else cur.push_back(c);
    }
    if (!cur.empty()) parts.push_back(cur);

    int node = g_root;
    for (size_t i = 0; i + 1 < parts.size(); ++i)   // 最后一段是文件名
    {
        int next = -1;
        for (int k : g_nodes[node].kids)
        {
            if (_wcsicmp(g_nodes[k].name.c_str(), parts[i].c_str()) == 0) { next = k; break; }
        }
        if (next < 0) return -1;
        node = next;
    }
    return node;
}

// 由 parent 链还原节点的完整路径（只在 BuildCells / 删除时用，量很小）
static std::wstring NodePath(int idx)
{
    std::vector<std::wstring> parts;
    int i = idx;
    while (i >= 0 && i < (int)g_nodes.size())
    {
        parts.push_back(g_nodes[i].name);
        i = g_nodes[i].parent;
    }
    std::wstring p;
    for (int k = (int)parts.size() - 1; k >= 0; --k)
    {
        if (p.empty()) { p = parts[k]; continue; }
        if (!p.empty() && p.back() != L'\\') p += L'\\';
        p += parts[k];
    }
    return p;
}

static void BuildCells()
{
    g_cells.clear();
    int cur = CurNode();
    if (cur < 0 || cur >= (int)g_nodes.size()) return;
    const DNode& n = g_nodes[cur];

    struct Ent { long long size; int node; int cat; std::wstring label; };
    std::vector<Ent> ents;
    for (int k : n.kids)
    {
        if (k < 0 || k >= (int)g_nodes.size()) continue;
        if (g_nodes[k].size <= 0) continue;
        ents.push_back({ g_nodes[k].size, k, -1, g_nodes[k].name });
    }

    // 本层的大文件单独成块（pagefile.sys 这类一眼就看出来），从分类合计里扣掉，避免重复计数
    long long catLeft[CAT_COUNT];
    for (int c = 0; c < CAT_COUNT; ++c) catLeft[c] = n.cat[c];

    std::wstring prefix = NodePath(cur);
    if (!prefix.empty() && prefix.back() != L'\\') prefix += L'\\';
    if (!prefix.empty())
    {
        for (auto& bf : g_big)
        {
            if (bf.path.size() <= prefix.size() + 1) continue;
            if (bf.path.compare(0, prefix.size(), prefix) != 0) continue;
            std::wstring rest = bf.path.substr(prefix.size());
            if (rest.find(L'\\') != std::wstring::npos) continue;   // 子目录里的不算本层
            int cat = ExtCat(PathExt(rest));
            if (cat < 0 || cat >= CAT_COUNT) cat = CAT_OTHER;
            catLeft[cat] -= bf.size;
            if (catLeft[cat] < 0) catLeft[cat] = 0;
            ents.push_back({ bf.size, -1, cat, rest });
        }
    }

    for (int c = 0; c < CAT_COUNT; ++c)
    {
        if (catLeft[c] <= 0) continue;
        // 单个分类碎片太多，小于总面积 0.2% 的并到「其他」
        if (n.size > 0 && (double)catLeft[c] / (double)n.size < 0.002 && c != CAT_OTHER) continue;
        ents.push_back({ catLeft[c], -1, c, HumanCat(c) });
    }
    std::sort(ents.begin(), ents.end(), [](const Ent& a, const Ent& b) { return a.size > b.size; });
    if (ents.empty()) return;

    std::vector<long long> sizes;
    for (auto& e : ents) sizes.push_back(e.size);
    std::vector<D2D1_RECT_F> rects(ents.size());
    BinaryTreemap(sizes, 0, (int)sizes.size(), g_map, rects);

    for (size_t i = 0; i < ents.size(); ++i)
    {
        D2D1_RECT_F r = rects[i];
        if (r.right - r.left < 1.5f || r.bottom - r.top < 1.5f) continue;
        Cell c;
        c.r = r;
        c.node = ents[i].node;
        c.cat = ents[i].cat;
        c.size = ents[i].size;
        c.label = ents[i].label;
        g_cells.push_back(c);
    }
}

static void Navigate(int node)
{
    if (node < 0 || node >= (int)g_nodes.size()) return;
    // 重建面包屑
    g_path.clear();
    int cur = node;
    while (cur >= 0)
    {
        g_path.push_back(cur);
        cur = g_nodes[cur].parent;
    }
    std::reverse(g_path.begin(), g_path.end());
    // 展开到该节点
    for (int idx : g_path) if (idx < (int)g_exp.size()) g_exp[idx] = 1;
    BuildTreeView();
    BuildCells();
    g_sel = node;
}

// ------------------------------------------------------------------ 绘制
static void PaintScanState(ID2D1RenderTarget* rt)
{
    // 扫描中：进度卡片
    D2D1_RECT_F card = D2D1::RectF(g_content.left + 40, g_content.top + 180,
                                   g_content.right - 40, g_content.top + 350);
    DrawCard(rt, card, 12.0f);

    float cx = (card.left + card.right) * 0.5f;
    float cy = card.top + 54;
    DrawSpinner(rt, cx, cy, 18.0f, (float)(GetTickCount() % 1200) / 1200.0f * 6.2832f);

    long long files = g_job ? g_job->files : 0;
    long long bytes = g_job ? g_job->bytes : 0;
    {
        static DWORD lastPaint = 0;
        DWORD now = GetTickCount();
        if (now - lastPaint > 3000)
        {
            lastPaint = now;
            wchar_t dl[300];
            swprintf(dl, 300, L"paint: files=%lld bytes=%lld fmtInt=%ls", files, bytes,
                     FmtInt(files).c_str());
            DbgLog(dl);
        }
    }
    wchar_t line[256];
    swprintf(line, 256, L"已扫描 %ls 个文件 · %ls", FmtInt(files).c_str(), FmtSize(bytes).c_str());
    DrawText(rt, D2D1::RectF(card.left + 24, card.top + 92, card.right - 24, card.top + 118),
             line, FT_H2, g_th.fg, AL_CENTER);

    if (g_job)
        DrawText(rt, D2D1::RectF(card.left + 30, card.top + 122, card.right - 30, card.top + 148),
                 g_job->cur, FT_TINY, g_th.fg3, AL_CENTER);

    DrawText(rt, D2D1::RectF(card.left + 30, card.top + 150, card.right - 30, card.top + 172),
             L"扫描期间可以正常切到别的页面，回来就能看到进度", FT_TINY, g_th.fg3, AL_CENTER);
}

static void PaintTree(ID2D1RenderTarget* rt)
{
    DrawCard(rt, g_treePanel, 10.0f);
    DrawText(rt, D2D1::RectF(g_treePanel.left + 16, g_treePanel.top + 10, g_treePanel.right - 16, g_treePanel.top + 34),
             L"目录", FT_SMALLB, g_th.fg2, AL_LEFT);
    if (g_root >= 0)
    {
        std::wstring s = FmtSize(g_nodes[g_root].size) + L"  ·  " + FmtInt(g_nodes[g_root].files) + L" 个文件";
        DrawText(rt, D2D1::RectF(g_treePanel.left + 16, g_treePanel.top + 30, g_treePanel.right - 12, g_treePanel.top + 48),
                 s, FT_TINY, g_th.fg3, AL_LEFT);
    }
    DrawLine(rt, g_treePanel.left + 12, g_treePanel.top + 46, g_treePanel.right - 12, g_treePanel.top + 46, g_th.lineSoft);

    float viewTop = g_treePanel.top + 50;
    float viewH = g_treePanel.bottom - viewTop - 6;
    float rowH = treeRowH();
    float contentH = g_treeView.size() * rowH;
    float maxS = ScrollMax(contentH, viewH);
    if (g_treeScroll > maxS) g_treeScroll = maxS;
    if (g_treeScroll < 0) g_treeScroll = 0;

    int first = (int)(g_treeScroll / rowH);
    rt->PushAxisAlignedClip(D2D1::RectF(g_treePanel.left + 1, viewTop, g_treePanel.right - 12, g_treePanel.bottom - 2),
                            D2D1_ANTIALIAS_MODE_ALIASED);
    long long rootSize = (g_root >= 0 && g_nodes[g_root].size > 0) ? g_nodes[g_root].size : 1;

    for (int i = first; i < (int)g_treeView.size(); ++i)
    {
        float y = viewTop + i * rowH - g_treeScroll;
        if (y > g_treePanel.bottom) break;
        int idx = g_treeView[i];
        int depth = g_treeDepth[i];
        const DNode& n = g_nodes[idx];
        D2D1_RECT_F r = D2D1::RectF(g_treePanel.left + 2, y, g_treePanel.right - 12, y + rowH);
        bool sel = (idx == g_sel);
        bool hover = (g_hoverTree == i);
        if (sel) FillRect(rt, r, g_th.sel);
        else if (hover) FillRect(rt, r, g_th.hover);

        // 大小占比条
        float ratio = (float)((double)n.size / (double)rootSize);
        float barW = (g_treePanel.right - g_treePanel.left - 20) * ratio;
        if (barW > 1)
            FillRect(rt, D2D1::RectF(r.left + 1, r.bottom - 2.5f, r.left + 1 + barW, r.bottom - 0.5f),
                     idx == g_root ? g_th.accent : Rgb(47, 191, 168, 0.35f));

        float x = r.left + 10 + depth * 15;
        if (!n.kids.empty())
        {
            bool open = idx < (int)g_exp.size() && g_exp[idx];
            DrawText(rt, D2D1::RectF(x - 2, y, x + 14, y + rowH), open ? L"\uE70D" : L"\uE76C",
                     FT_TINY, g_th.fg3, AL_CENTER);
        }
        x += 16;

        DrawText(rt, D2D1::RectF(x, y, r.right - 92, y + rowH), n.name,
                 idx == g_root ? FT_SMALLB : FT_SMALL, sel ? g_th.fg : g_th.fg2, AL_LEFT);
        DrawText(rt, D2D1::RectF(r.right - 92, y, r.right - 10, y + rowH), FmtSize(n.size),
                 FT_TINY, sel ? g_th.fg : g_th.fg3, AL_RIGHT);
    }
    rt->PopAxisAlignedClip();
    DrawVScroll(rt, g_trackTree, contentH, viewH, g_treeScroll, g_dragTree);

    if (g_treeView.empty())
        DrawText(rt, D2D1::RectF(g_treePanel.left, g_treePanel.top + 80, g_treePanel.right, g_treePanel.top + 120),
                 L"还没有扫描结果", FT_BODY, g_th.fg3, AL_CENTER);
}

static void PaintTreemap(ID2D1RenderTarget* rt)
{
    int cur = CurNode();
    // 面包屑
    if (cur >= 0)
    {
        float x = g_crumb.left;
        for (size_t i = 0; i < g_path.size() && x < g_crumb.right - 60; ++i)
        {
            int idx = g_path[i];
            std::wstring label = g_nodes[idx].name;
            if (label.empty()) label = g_lastRoot;
            int w = TextWidthOf(FT_SMALL, label) + 20;
            if (w > 180) w = 180;
            D2D1_RECT_F r = D2D1::RectF(x, g_crumb.top + 4, x + w, g_crumb.bottom - 4);
            bool last = (i + 1 == g_path.size());
            FillRRect(rt, r, 6.0f, last ? g_th.accentDim : g_th.panel);
            DrawText(rt, r, label, FT_SMALL, last ? g_th.accent : g_th.fg2, AL_CENTER);
            x += w + 4;
            if (!last)
            {
                DrawText(rt, D2D1::RectF(x - 2, r.top, x + 12, r.bottom), L"\uE76C", FT_TINY, g_th.fg3, AL_LEFT);
                x += 12;
            }
        }
    }

    // treemap 画布
    FillRRect(rt, g_map, 10.0f, g_th.panel);
    if (g_cells.empty())
    {
        if (g_busy)
            DrawText(rt, g_map, L"正在扫描，稍等…", FT_BODY, g_th.fg3, AL_CENTER);
        else if (g_root < 0)
            DrawText(rt, g_map, L"右上角点「开始扫描」，默认从系统盘开始", FT_BODY, g_th.fg3, AL_CENTER);
        else
            DrawText(rt, g_map, L"这个目录下没有可显示的内容", FT_BODY, g_th.fg3, AL_CENTER);
        return;
    }

    rt->PushAxisAlignedClip(g_map, D2D1_ANTIALIAS_MODE_ALIASED);
    long long total = 0;
    for (auto& c : g_cells) total += c.size;
    for (size_t i = 0; i < g_cells.size(); ++i)
    {
        const Cell& c = g_cells[i];
        if (c.r.right - c.r.left < 2 || c.r.bottom - c.r.top < 2) continue;
        D2D1_COLOR_F base = c.node >= 0 ? Rgb(52, 68, 75) : CatColor(c.cat);
        if (g_cfg.theme == 1 && c.node >= 0) base = Rgb(206, 216, 219);
        float alpha = (int)i == g_hoverCell ? 1.0f : 0.82f;
        base.a = alpha;
        D2D1_RECT_F r = D2D1::RectF(c.r.left + 1, c.r.top + 1, c.r.right - 1, c.r.bottom - 1);
        FillRect(rt, r, base);
        if (c.node >= 0 && g_nodes.size() > (size_t)c.node && (int)c.node == g_sel)
            StrokeRRect(rt, r, 2.0f, g_th.accent, 2.0f);

        float w = r.right - r.left;
        float h = r.bottom - r.top;
        if (w > 66 && h > 28)
        {
            DrawText(rt, D2D1::RectF(r.left + 6, r.top + 3, r.right - 6, r.top + 19), c.label,
                     FT_TINY, Rgb(240, 246, 248), AL_LEFT);
            if (h > 40)
                DrawText(rt, D2D1::RectF(r.left + 6, r.top + 18, r.right - 6, r.top + 34), FmtSize(c.size),
                         FT_TINY, Rgb(226, 236, 238, 0.75f), AL_LEFT);
        }
    }
    rt->PopAxisAlignedClip();

    // 悬停提示
    if (g_hoverCell >= 0 && g_hoverCell < (int)g_cells.size())
    {
        const Cell& c = g_cells[g_hoverCell];
        std::wstring tip = c.label + L"   " + FmtSize(c.size);
        if (c.node >= 0 && g_nodes.size() > (size_t)c.node)
            tip += L"   " + FmtInt(g_nodes[c.node].files) + L" 个文件";
        int tw = TextWidthOf(FT_TINY, tip) + 20;
        float tx = g_cells[g_hoverCell].r.left + 8;
        float ty = g_cells[g_hoverCell].r.top + 8;
        if (tx + tw > g_map.right - 4) tx = g_map.right - 4 - tw;
        if (ty + 26 > g_map.bottom - 4) ty = g_map.bottom - 4 - 26;
        D2D1_RECT_F tr = D2D1::RectF(tx, ty, tx + tw, ty + 24);
        FillRRect(rt, tr, 6.0f, Rgb(20, 26, 30, 0.94f));
        DrawText(rt, tr, tip, FT_TINY, Rgb(235, 243, 245), AL_CENTER);
    }
}

static void PaintBigList(ID2D1RenderTarget* rt)
{
    DrawCard(rt, g_bigPanel, 10.0f);
    DrawText(rt, D2D1::RectF(g_bigPanel.left + 16, g_bigPanel.top + 8, g_bigPanel.right - 16, g_bigPanel.top + 30),
             L"最大的文件", FT_SMALLB, g_th.fg2, AL_LEFT);
    if (!g_big.empty())
        DrawText(rt, D2D1::RectF(g_bigPanel.right - 160, g_bigPanel.top + 8, g_bigPanel.right - 16, g_bigPanel.top + 30),
                 L"按体积排序 · 双击打开位置", FT_TINY, g_th.fg3, AL_RIGHT);
    DrawLine(rt, g_bigPanel.left + 12, g_bigPanel.top + 32, g_bigPanel.right - 12, g_bigPanel.top + 32, g_th.lineSoft);

    float viewTop = g_bigPanel.top + 34;
    float viewH = g_bigPanel.bottom - viewTop - 4;
    float rowH = 24.0f;
    float contentH = g_big.size() * rowH;
    float maxS = ScrollMax(contentH, viewH);
    if (g_bigScroll > maxS) g_bigScroll = maxS;
    if (g_bigScroll < 0) g_bigScroll = 0;

    rt->PushAxisAlignedClip(D2D1::RectF(g_bigPanel.left + 1, viewTop, g_bigPanel.right - 12, g_bigPanel.bottom - 2),
                            D2D1_ANTIALIAS_MODE_ALIASED);
    int first = (int)(g_bigScroll / rowH);
    for (int i = first; i < (int)g_big.size(); ++i)
    {
        float y = viewTop + i * rowH - g_bigScroll;
        if (y > g_bigPanel.bottom) break;
        D2D1_RECT_F r = D2D1::RectF(g_bigPanel.left + 2, y, g_bigPanel.right - 12, y + rowH);
        if (i == g_selBig) FillRect(rt, r, g_th.sel);
        else if (i == g_hoverBig) FillRect(rt, r, g_th.hover);
        DrawText(rt, D2D1::RectF(r.left + 12, y, r.right - 96, y + rowH), ShortPath(g_big[i].path),
                 FT_TINY, i == g_selBig ? g_th.fg : g_th.fg2, AL_LEFT);
        DrawText(rt, D2D1::RectF(r.right - 96, y, r.right - 8, y + rowH), FmtSize(g_big[i].size),
                 FT_TINY, g_th.fg3, AL_RIGHT);
    }
    rt->PopAxisAlignedClip();
    DrawVScroll(rt, g_trackBig, contentH, viewH, g_bigScroll, g_dragBig);

    if (g_big.empty())
        DrawText(rt, D2D1::RectF(g_bigPanel.left, g_bigPanel.top + 40, g_bigPanel.right, g_bigPanel.top + 90),
                 L"没有超过 64 MB 的单个文件", FT_SMALL, g_th.fg3, AL_CENTER);
}

void DiskPaint(ID2D1RenderTarget* rt)
{
    // 标题
    std::wstring sub = L"扫描一个磁盘或文件夹，看清空间都花在哪；treemap 里点哪块就进哪块";
    if (!g_lastRoot.empty() && g_root >= 0)
    {
        long long total = g_nodes[g_root].size;
        wchar_t buf[512];
        swprintf(buf, 512, L"%ls · 共 %ls · %ls 个文件 · 目录 %ls 个",
                 ShortPath(g_lastRoot).c_str(), FmtSize(total).c_str(),
                 FmtInt(g_nodes[g_root].files).c_str(), FmtInt((long long)g_nodes.size()).c_str());
        sub = buf;
    }
    UiPageHeader(rt, L"磁盘空间", sub);
    for (auto& b : g_btns) DrawBtn(rt, b, g_hoverBtn == b.id);

    if (g_busy && g_root < 0)
    {
        PaintScanState(rt);
        return;
    }

    PaintTree(rt);
    PaintTreemap(rt);
    PaintBigList(rt);

    // 扫描中的细进度条压在顶部
    if (g_busy)
    {
        D2D1_RECT_F bar = D2D1::RectF(g_content.left, g_content.top + kHeaderH - 10,
                                      g_content.right, g_content.top + kHeaderH - 8);
        FillRect(rt, bar, g_th.lineSoft);
        float t = (float)((GetTickCount() - g_scanStart) % 1400) / 1400.0f;
        float w = (bar.right - bar.left) * 0.28f;
        float x = bar.left + (bar.right - bar.left - w) * t;
        FillRect(rt, D2D1::RectF(x, bar.top, x + w, bar.bottom), g_th.accent);
    }
}

// ------------------------------------------------------------------ 交互
static int TreeRowAt(float x, float y)
{
    if (!InRect(g_treePanel, x, y)) return -1;
    float viewTop = g_treePanel.top + 50;
    if (y < viewTop) return -1;
    int idx = (int)((y - viewTop + g_treeScroll) / treeRowH());
    if (idx < 0 || idx >= (int)g_treeView.size()) return -1;
    return idx;
}

static int CellAt(float x, float y)
{
    for (int i = (int)g_cells.size() - 1; i >= 0; --i)
        if (InRect(g_cells[i].r, x, y)) return i;
    return -1;
}

static int BigRowAt(float x, float y)
{
    if (!InRect(g_bigPanel, x, y)) return -1;
    float viewTop = g_bigPanel.top + 34;
    if (y < viewTop) return -1;
    int idx = (int)((y - viewTop + g_bigScroll) / 24.0f);
    if (idx < 0 || idx >= (int)g_big.size()) return -1;
    return idx;
}

static void DeleteSelection()
{
    if (g_selBig >= 0 && g_selBig < (int)g_big.size())
    {
        const BigFile& bf = g_big[g_selBig];
        wchar_t q[512];
        swprintf(q, 512, L"把文件移到回收站？\n\n%ls\n%ls\n\n回收站清空之前都可以还原。",
                 ShortPath(bf.path).c_str(), FmtSize(bf.size).c_str());
        if (MessageBoxW(g_hwnd, q, L"删除文件", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        if (MoveToRecycleBin({ bf.path }))
        {
            // 从树里扣掉这块体积
            long long sz = bf.size;
            int node = FindNodeByPath(bf.path);
            if (node >= 0)
            {
                int cat = ExtCat(PathExt(bf.path));
                if (cat >= 0 && cat < CAT_COUNT) g_nodes[node].cat[cat] -= sz;
                if (g_nodes[node].cat[cat] < 0) g_nodes[node].cat[cat] = 0;
                int p = node;
                bool first = true;
                while (p >= 0)
                {
                    g_nodes[p].size -= sz;
                    if (g_nodes[p].size < 0) g_nodes[p].size = 0;
                    if (first) { g_nodes[p].selfBytes -= sz; if (g_nodes[p].selfBytes < 0) g_nodes[p].selfBytes = 0; }
                    g_nodes[p].files -= 1;
                    if (g_nodes[p].files < 0) g_nodes[p].files = 0;
                    first = false;
                    p = g_nodes[p].parent;
                }
            }
            g_big.erase(g_big.begin() + g_selBig);
            g_selBig = -1;
            BuildTreeView();
            BuildCells();
            Toast(L"已移到回收站");
        }
        else Toast(L"删除失败，文件可能正在被占用");
        return;
    }

    if (g_sel < 0 || g_sel >= (int)g_nodes.size()) { Toast(L"先在左边选一个目录"); return; }
    if (g_sel == g_root) { Toast(L"不能删除整个扫描根目录，请进入子目录再操作"); return; }

    std::wstring path;
    int cur = g_sel;
    while (cur >= 0)
    {
        path = JoinPath(g_nodes[cur].name, path);
        cur = g_nodes[cur].parent;
    }
    if (!g_lastRoot.empty()) path = JoinPath(g_lastRoot, path);

    wchar_t q[1024];
    swprintf(q, 1024, L"把整个目录移到回收站？\n\n%ls\n%ls · %ls 个文件\n\n回收站清空之前都可以还原。",
             ShortPath(path).c_str(), FmtSize(g_nodes[g_sel].size).c_str(),
             FmtInt(g_nodes[g_sel].files).c_str());
    if (MessageBoxW(g_hwnd, q, L"删除目录", MB_YESNO | MB_ICONWARNING) != IDYES) return;

    if (!MoveToRecycleBin({ path }))
    {
        Toast(L"删除失败：目录可能被占用或没有权限");
        return;
    }

    int node = g_sel;
    long long sz = g_nodes[node].size;
    long long cnt = g_nodes[node].files;
    int parent = g_nodes[node].parent;
    if (parent >= 0)
    {
        auto& kids = g_nodes[parent].kids;
        kids.erase(std::remove(kids.begin(), kids.end(), node), kids.end());
        for (int p = parent; p >= 0; p = g_nodes[p].parent)
        {
            g_nodes[p].size -= sz;
            g_nodes[p].files -= cnt;
            if (g_nodes[p].size < 0) g_nodes[p].size = 0;
            if (g_nodes[p].files < 0) g_nodes[p].files = 0;
        }
    }
    g_sel = parent;
    Navigate(parent >= 0 ? parent : g_root);
    Toast(L"已移到回收站");
}

static void ShowDiskMenu(float x, float y)
{
    int cellIdx = CellAt(x, y);
    int big = BigRowAt(x, y);
    HMENU m = CreatePopupMenu();
    if (big >= 0)
    {
        g_selBig = big;
        AppendMenuW(m, MF_STRING, 1, L"打开文件所在位置");
        AppendMenuW(m, MF_STRING, 2, L"复制完整路径");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, 3, L"移到回收站");
    }
    else if (cellIdx >= 0 && g_cells[cellIdx].node >= 0)
    {
        int node = g_cells[cellIdx].node;
        g_sel = node;
        AppendMenuW(m, MF_STRING, 4, L"进入这个目录");
        AppendMenuW(m, MF_STRING, 1, L"在资源管理器中打开");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, 3, L"移到回收站");
    }
    else
    {
        int tr = TreeRowAt(x, y);
        if (tr >= 0) g_sel = g_treeView[tr];
        if (g_sel < 0) { DestroyMenu(m); return; }
        AppendMenuW(m, MF_STRING, 4, L"进入这个目录");
        AppendMenuW(m, MF_STRING, 1, L"在资源管理器中打开");
        AppendMenuW(m, MF_STRING, 2, L"复制完整路径");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, 3, L"移到回收站");
    }

    POINT pt;
    GetCursorPos(&pt);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, (int)pt.x, (int)pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == 0) return;

    if (cmd == 1)
    {
        std::wstring p;
        if (g_selBig >= 0) p = g_big[g_selBig].path;
        else
        {
            int cur = g_sel;
            while (cur >= 0) { p = JoinPath(g_nodes[cur].name, p); cur = g_nodes[cur].parent; }
            p = JoinPath(g_lastRoot, p);
        }
        RevealInExplorer(p, g_selBig >= 0);
    }
    else if (cmd == 2)
    {
        std::wstring p;
        if (g_selBig >= 0 && g_selBig < (int)g_big.size()) p = g_big[g_selBig].path;
        else
        {
            int cur = g_sel;
            while (cur >= 0) { p = JoinPath(g_nodes[cur].name, p); cur = g_nodes[cur].parent; }
            p = JoinPath(g_lastRoot, p);
        }
        ClipPutText(p);
        Toast(L"路径已复制");
    }
    else if (cmd == 3)
    {
        DeleteSelection();
    }
    else if (cmd == 4)
    {
        if (g_sel >= 0) Navigate(g_sel);
    }
}

bool DiskClick(float x, float y, bool right)
{
    for (auto& b : g_btns)
    {
        if (InRect(b.r, x, y) && !(b.id == 3 && !b.enabled))
        {
            if (b.id == 1)
            {
                if (g_busy) { DiskStopScan(); Toast(L"正在停止…"); }
                else
                {
                    if (g_lastRoot.empty()) g_lastRoot = g_cfg.diskRoot.empty() ? DefaultScanRoot() : g_cfg.diskRoot;
                    DiskStartScan(g_lastRoot);
                }
            }
            else if (b.id == 2)
            {
                std::wstring dir;
                if (PickFolder(g_hwnd, L"选择要分析占用的文件夹", &dir))
                {
                    DiskStartScan(dir);
                }
            }
            else if (b.id == 3)
            {
                DeleteSelection();
            }
            return true;
        }
    }

    if (right) { ShowDiskMenu(x, y); return true; }

    // 面包屑
    if (InRect(g_crumb, x, y) && !g_path.empty())
    {
        float cx = g_crumb.left;
        for (size_t i = 0; i < g_path.size(); ++i)
        {
            std::wstring label = g_nodes[g_path[i]].name;
            int w = TextWidthOf(FT_SMALL, label) + 20;
            if (w > 180) w = 180;
            if (x >= cx && x < cx + w) { Navigate(g_path[i]); return true; }
            cx += w + 16;
        }
    }

    // 树
    int tr = TreeRowAt(x, y);
    if (tr >= 0)
    {
        int idx = g_treeView[tr];
        // 点箭头区域只展开/收起
        int depth = g_treeDepth[tr];
        float ax = g_treePanel.left + 10 + depth * 15 - 2;
        if (x >= ax && x <= ax + 16 && !g_nodes[idx].kids.empty())
        {
            if (idx < (int)g_exp.size()) g_exp[idx] = g_exp[idx] ? 0 : 1;
            BuildTreeView();
            return true;
        }
        g_sel = idx;
        Navigate(idx);
        return true;
    }

    // treemap
    int cellIdx = CellAt(x, y);
    if (cellIdx >= 0)
    {
        if (g_cells[cellIdx].node >= 0) g_sel = g_cells[cellIdx].node;
        return true;
    }

    // 大文件
    int big = BigRowAt(x, y);
    if (big >= 0) { g_selBig = big; g_sel = -1; return true; }

    // 滚动条
    float viewH = g_treePanel.bottom - (g_treePanel.top + 50) - 6;
    float contentH = g_treeView.size() * treeRowH();
    D2D1_RECT_F thumb;
    if (x >= g_trackTree.left - 6 && ScrollThumbRect(g_trackTree, contentH, viewH, g_treeScroll, &thumb) &&
        y >= thumb.top && y <= thumb.bottom)
    {
        g_dragTree = true;
        g_dragY0 = y;
        g_dragOff0 = g_treeScroll;
        return true;
    }
    float bviewH = g_bigPanel.bottom - (g_bigPanel.top + 34) - 4;
    float bcontentH = g_big.size() * 24.0f;
    if (x >= g_trackBig.left - 6 && ScrollThumbRect(g_trackBig, bcontentH, bviewH, g_bigScroll, &thumb) &&
        y >= thumb.top && y <= thumb.bottom)
    {
        g_dragBig = true;
        g_dragY0 = y;
        g_dragOff0 = g_bigScroll;
        return true;
    }
    return false;
}

bool DiskDblClick(float x, float y)
{
    int cellIdx = CellAt(x, y);
    if (cellIdx >= 0 && g_cells[cellIdx].node >= 0)
    {
        Navigate(g_cells[cellIdx].node);
        return true;
    }
    int big = BigRowAt(x, y);
    if (big >= 0 && big < (int)g_big.size())
    {
        RevealInExplorer(g_big[big].path, true);
        return true;
    }
    int tr = TreeRowAt(x, y);
    if (tr >= 0)
    {
        int idx = g_treeView[tr];
        if (!g_nodes[idx].kids.empty())
        {
            g_exp[idx] = g_exp[idx] ? 0 : 1;
            BuildTreeView();
            return true;
        }
        Navigate(idx);
        return true;
    }
    return false;
}

void DiskMove(float x, float y)
{
    int oldBtn = g_hoverBtn, oldTree = g_hoverTree, oldBig = g_hoverBig, oldCell = g_hoverCell;
    g_hoverBtn = 0;
    for (auto& b : g_btns) if (InRect(b.r, x, y)) g_hoverBtn = b.id;
    g_hoverTree = TreeRowAt(x, y);
    g_hoverBig = BigRowAt(x, y);
    g_hoverCell = CellAt(x, y);
    g_hover.cursor = (g_hoverBtn || g_hoverTree >= 0 || g_hoverBig >= 0 || g_hoverCell >= 0) ? 1 : 0;
    if (oldBtn != g_hoverBtn || oldTree != g_hoverTree || oldBig != g_hoverBig || oldCell != g_hoverCell)
        Invalidate();
}

bool DiskWheel(float x, float y, int delta)
{
    if (InRect(g_bigPanel, x, y))
    {
        float viewH = g_bigPanel.bottom - (g_bigPanel.top + 34) - 4;
        float maxS = ScrollMax(g_big.size() * 24.0f, viewH);
        g_bigScroll -= delta / 120.0f * 96.0f;
        if (g_bigScroll < 0) g_bigScroll = 0;
        if (g_bigScroll > maxS) g_bigScroll = maxS;
        return true;
    }
    if (InRect(g_treePanel, x, y))
    {
        float viewH = g_treePanel.bottom - (g_treePanel.top + 50) - 6;
        float maxS = ScrollMax(g_treeView.size() * treeRowH(), viewH);
        g_treeScroll -= delta / 120.0f * 130.0f;
        if (g_treeScroll < 0) g_treeScroll = 0;
        if (g_treeScroll > maxS) g_treeScroll = maxS;
        return true;
    }
    return false;
}

bool DiskKey(int vk, bool ctrl, bool shift)
{
    if (vk == VK_F5 && !g_busy)
    {
        if (g_lastRoot.empty()) g_lastRoot = g_cfg.diskRoot.empty() ? DefaultScanRoot() : g_cfg.diskRoot;
        DiskStartScan(g_lastRoot);
        return true;
    }
    if (vk == VK_BACK)
    {
        if (g_path.size() > 1) { Navigate(g_path[g_path.size() - 2]); return true; }
        return false;
    }
    if (vk == VK_DELETE) { DeleteSelection(); return true; }
    return false;
}

void DiskActivate()
{
    if (g_lastRoot.empty())
    {
        g_lastRoot = g_cfg.diskRoot;
        if (g_lastRoot.empty() || !DirExists(g_lastRoot)) g_lastRoot = DefaultScanRoot();
    }
    // 首次进入就像 WinDirStat 一样直接开始扫，不用用户再点一次
    if (!g_busy && g_root < 0) DiskStartScan(g_lastRoot);
}

void DiskTick()
{
    if (!g_busy) return;
    {
        static DWORD lastLog = 0;
        DWORD now = GetTickCount();
        if (now - lastLog > 2000 && g_job)
        {
            lastLog = now;
            wchar_t b[300];
            swprintf(b, 300, L"progress: files=%lld bytes=%lld nodes=%d cur=%ls",
                     g_job->files, g_job->bytes, (int)g_job->nodes.size(), g_job->cur);
            DbgLog(b);
        }
    }
    if (g_job && g_job->finished)
    {
        bool cancelled = g_job->cancelled;
        long long bytes = g_job->bytes, files = g_job->files;
        int nodes = (int)g_job->nodes.size();
        g_busy = false;
        TakeResult();
        Toast(cancelled ? L"扫描已停止，显示的是已扫描部分" : L"扫描完成");
        {
            wchar_t b[256];
            swprintf(b, 256, L"scan done: nodes=%d files=%lld bytes=%lld", nodes, files, bytes);
            DbgLog(b);
        }
    }
    Invalidate();
}

bool DiskCaptured() { return g_dragTree || g_dragBig; }

void DiskDragTo(float x, float y)
{
    if (g_dragTree)
    {
        float viewH = g_treePanel.bottom - (g_treePanel.top + 50) - 6;
        float contentH = g_treeView.size() * treeRowH();
        float maxS = ScrollMax(contentH, viewH);
        float trackH = g_trackTree.bottom - g_trackTree.top;
        float thumbH = trackH * (viewH / (contentH > 0 ? contentH : 1));
        if (thumbH < 26) thumbH = 26;
        if (trackH - thumbH > 0)
            g_treeScroll = g_dragOff0 + (y - g_dragY0) / (trackH - thumbH) * maxS;
        if (g_treeScroll < 0) g_treeScroll = 0;
        if (g_treeScroll > maxS) g_treeScroll = maxS;
        Invalidate();
    }
    else if (g_dragBig)
    {
        float viewH = g_bigPanel.bottom - (g_bigPanel.top + 34) - 4;
        float contentH = g_big.size() * 24.0f;
        float maxS = ScrollMax(contentH, viewH);
        float trackH = g_trackBig.bottom - g_trackBig.top;
        float thumbH = trackH * (viewH / (contentH > 0 ? contentH : 1));
        if (thumbH < 26) thumbH = 26;
        if (trackH - thumbH > 0)
            g_bigScroll = g_dragOff0 + (y - g_dragY0) / (trackH - thumbH) * maxS;
        if (g_bigScroll < 0) g_bigScroll = 0;
        if (g_bigScroll > maxS) g_bigScroll = maxS;
        Invalidate();
    }
}

void DiskRelease(float x, float y)
{
    g_dragTree = false;
    g_dragBig = false;
}