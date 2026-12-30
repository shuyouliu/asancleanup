// 操作记录（journal.cpp）
//
// 目的：把自己动过什么、什么时候动的、成没成，落到 data\journal.tsv，
// 第二天打开还能查；同时统计「移出后又出现」的次数，判断是不是反复。
//
// 文件格式：TSV，一行一条，字段顺序
//   时间 \t 动作 \t 类型 \t 名称 \t 详情 \t 结果码(1成功/0失败) \t 说明
// 只追加，不改写，出问题可以直接用记事本看。
#include "common.h"

#include <map>
#include <algorithm>

static const wchar_t* kJournalFile = L"journal.tsv";

static std::wstring JPath()
{
    return JoinPath(DataDir(), kJournalFile);
}

static std::wstring Esc(const std::wstring& s)
{
    std::wstring o;
    o.reserve(s.size());
    for (wchar_t c : s)
    {
        if (c == L'\t' || c == L'\r' || c == L'\n') o.push_back(L' ');
        else o.push_back(c);
    }
    return o;
}

std::wstring JournalKey(const std::wstring& kind, const std::wstring& name)
{
    return Lower(kind) + L"|" + Lower(name);
}

// ---------------------------------------------------------------- 计数缓存
static std::map<std::wstring, int>          g_removeCount;   // key -> 成功移出次数
static std::map<std::wstring, std::wstring> g_lastRemove;    // key -> 最近一次移出时间
static bool g_countLoaded = false;

static void BuildCounts()
{
    g_removeCount.clear();
    g_lastRemove.clear();
    std::vector<JRec> all;
    JournalLoad(&all);
    for (auto& r : all)
    {
        if (r.action != L"移出" || !r.ok) continue;
        std::wstring k = JournalKey(r.kind, r.name);
        ++g_removeCount[k];
        g_lastRemove[k] = r.ts;
    }
    g_countLoaded = true;
}

int JournalRemoveCount(const std::wstring& key)
{
    if (!g_countLoaded) BuildCounts();
    auto it = g_removeCount.find(key);
    return it == g_removeCount.end() ? 0 : it->second;
}

std::wstring JournalLastRemove(const std::wstring& key)
{
    if (!g_countLoaded) BuildCounts();
    auto it = g_lastRemove.find(key);
    return it == g_lastRemove.end() ? std::wstring() : it->second;
}

// ---------------------------------------------------------------- 读写
void JournalAdd(const std::wstring& action, const std::wstring& kind, const std::wstring& name,
                const std::wstring& detail, bool ok, const std::wstring& err)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t ts[32];
    swprintf(ts, 32, L"%04d-%02d-%02d %02d:%02d:%02d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    std::wstring line = std::wstring(ts) + L"\t" + Esc(action) + L"\t" + Esc(kind) + L"\t" +
                        Esc(name) + L"\t" + Esc(detail) + L"\t" + (ok ? L"1" : L"0") + L"\t" +
                        Esc(err) + L"\n";

    std::string utf8 = WideToUtf8(line);
    std::string old;
    FileReadAll(JPath(), &old);
    old += utf8;
    FileWriteAll(JPath(), old);
    g_countLoaded = false;      // 下次查询重建缓存
}

void JournalLoad(std::vector<JRec>* out)
{
    out->clear();
    std::string raw;
    if (!FileReadAll(JPath(), &raw) || raw.empty()) return;

    std::wstring all = Utf8ToWide(raw);
    size_t pos = 0;
    while (pos < all.size())
    {
        size_t e = all.find(L'\n', pos);
        if (e == std::wstring::npos) e = all.size();
        std::wstring line = all.substr(pos, e - pos);
        pos = e + 1;
        if (line.empty()) continue;

        std::vector<std::wstring> f = Split(line, L'\t');
        if (f.size() < 6) continue;
        JRec r;
        r.ts     = f[0];
        r.action = f[1];
        r.kind   = f[2];
        r.name   = f[3];
        r.detail = f[4];
        r.ok     = (f[5] == L"1");
        r.result = f.size() > 6 ? f[6] : (r.ok ? L"成功" : L"失败");
        out->push_back(r);
    }
}

// ---------------------------------------------------------------- 记录页
static float g_scroll = 0;
static int   g_hoverRow = -1;
static D2D1_RECT_F g_list{}, g_track{};
static std::vector<JRec> g_rows;
static int   g_okCount = 0, g_failCount = 0, g_restoreCount = 0, g_recurCount = 0;
static bool  g_drag = false;
static float g_dragY0 = 0, g_dragOff0 = 0;

void JournalLayout()
{
    float top = g_content.top + kHeaderH + 84;      // 顶部四张统计卡之下
    g_list  = D2D1::RectF(g_content.left, top, g_content.right, g_content.bottom - kStatusH);
    g_track = D2D1::RectF(g_list.right - 12, g_list.top + 8, g_list.right - 4, g_list.bottom - 8);
}

void JournalActivate()
{
    JournalLoad(&g_rows);
    std::reverse(g_rows.begin(), g_rows.end());     // 最近的在最上面

    g_okCount = g_failCount = g_restoreCount = 0;
    for (auto& r : g_rows)
    {
        if (r.action == L"恢复") ++g_restoreCount;
        else if (r.action == L"移出") { if (r.ok) ++g_okCount; else ++g_failCount; }
    }
    g_recurCount = StartupRecurCount();
    g_scroll = 0;
    JournalLayout();
}

void JournalPaint(ID2D1RenderTarget* rt)
{
    static const wchar_t* kHint = L"这里记的是你自己点过的操作：什么时候移出了什么、恢复过什么、哪一步失败。";
    UiPageHeader(rt, L"操作记录", kHint);

    // 四张统计卡
    struct CardDef { const wchar_t* title; int value; D2D1_COLOR_F col; const wchar_t* note; };
    CardDef cards[4] = {
        { L"移出成功", g_okCount,      g_th.ok,     L"累计条数" },
        { L"移出失败", g_failCount,    g_th.warn,   L"多为缺管理员" },
        { L"恢复启动", g_restoreCount, g_th.accent, L"从备份还原" },
        { L"又出现了", g_recurCount,   Rgb(240, 150, 70), L"移出后又自启" },
    };
    float cw = (g_content.right - g_content.left - 3 * 14) / 4.0f;
    for (int i = 0; i < 4; ++i)
    {
        D2D1_RECT_F r = D2D1::RectF(g_content.left + i * (cw + 14), g_content.top + kHeaderH,
                                    g_content.left + i * (cw + 14) + cw, g_content.top + kHeaderH + 68);
        DrawCard(rt, r, 10.0f);
        DrawText(rt, D2D1::RectF(r.left + 14, r.top + 8, r.right - 10, r.top + 30),
                 cards[i].title, FT_SMALL, g_th.fg3, AL_LEFT);
        wchar_t v[32];
        swprintf(v, 32, L"%d", cards[i].value);
        DrawText(rt, D2D1::RectF(r.left + 14, r.top + 26, r.left + 120, r.top + 58),
                 v, FT_TITLE, cards[i].col, AL_LEFT);
        DrawText(rt, D2D1::RectF(r.left + 14, r.top + 50, r.right - 10, r.top + 66),
                 cards[i].note, FT_TINY, g_th.fg3, AL_LEFT);
    }

    DrawCard(rt, g_list, 10.0f);

    // 表头
    float w = g_list.right - g_list.left;
    DrawText(rt, D2D1::RectF(g_list.left + 14, g_list.top + 8, g_list.left + 148, g_list.top + 32),
             L"时间", FT_TINY, g_th.fg3, AL_LEFT);
    DrawText(rt, D2D1::RectF(g_list.left + 152, g_list.top + 8, g_list.left + 226, g_list.top + 32),
             L"动作", FT_TINY, g_th.fg3, AL_LEFT);
    DrawText(rt, D2D1::RectF(g_list.left + 230, g_list.top + 8, g_list.left + 316, g_list.top + 32),
             L"类型", FT_TINY, g_th.fg3, AL_LEFT);
    DrawText(rt, D2D1::RectF(g_list.left + 320, g_list.top + 8, g_list.left + w * 0.62f, g_list.top + 32),
             L"项目", FT_TINY, g_th.fg3, AL_LEFT);
    DrawText(rt, D2D1::RectF(g_list.left + w * 0.62f, g_list.top + 8, g_list.right - 20, g_list.top + 32),
             L"结果 / 说明", FT_TINY, g_th.fg3, AL_LEFT);
    DrawLine(rt, g_list.left + 12, g_list.top + 34, g_list.right - 12, g_list.top + 34, g_th.lineSoft);

    if (g_rows.empty())
    {
        DrawText(rt, D2D1::RectF(g_list.left, g_list.top + 80, g_list.right, g_list.top + 130),
                 L"还没有记录。去「启动项」里移出几项，这里就会开始记了。", FT_BODY, g_th.fg3, AL_CENTER);
        return;
    }

    float bodyTop = g_list.top + 38;
    float bodyH = g_list.bottom - bodyTop - 8;
    float rowH = 34.0f;
    int   visible = (int)(bodyH / rowH);
    int   first = (int)(g_scroll / rowH);
    if (first < 0) first = 0;

    for (int i = first; i < (int)g_rows.size() && i < first + visible + 1; ++i)
    {
        float y = bodyTop + (i - first) * rowH - (g_scroll - first * rowH);
        if (y < bodyTop - rowH || y > g_list.bottom) continue;
        D2D1_RECT_F r = D2D1::RectF(g_list.left + 8, y, g_list.right - 16, y + rowH);
        if (i == g_hoverRow) FillRect(rt, r, g_th.hover);

        const JRec& e = g_rows[i];
        std::wstring ts = e.ts.size() > 16 ? e.ts.substr(5) : e.ts;   // 去掉年份，省地方
        DrawText(rt, D2D1::RectF(r.left + 6, r.top, r.left + 140, r.bottom), ts, FT_TINY, g_th.fg2, AL_LEFT);

        D2D1_COLOR_F ac = e.ok ? g_th.ok : g_th.warn;
        if (e.action == L"恢复") ac = g_th.accent;
        DrawText(rt, D2D1::RectF(r.left + 144, r.top, r.left + 218, r.bottom), e.action, FT_TINY, ac, AL_LEFT);
        DrawText(rt, D2D1::RectF(r.left + 222, r.top, r.left + 308, r.bottom), e.kind, FT_TINY, g_th.fg3, AL_LEFT);
        DrawText(rt, D2D1::RectF(r.left + 312, r.top, r.left + w * 0.60f, r.bottom), e.name, FT_SMALL,
                 e.ok ? g_th.fg : g_th.fg2, AL_LEFT);

        std::wstring res = e.ok ? L"成功" : e.result;
        DrawText(rt, D2D1::RectF(r.left + w * 0.60f, r.top, r.right - 6, r.bottom), res, FT_TINY,
                 e.ok ? g_th.fg3 : g_th.warn, AL_LEFT);
    }

    float contentH = g_rows.size() * rowH;
    if (contentH > bodyH)
        DrawVScroll(rt, g_track, contentH, bodyH, g_scroll, g_drag);
}

void JournalMove(float x, float y)
{
    g_hoverRow = -1;
    if (InRect(g_list, x, y))
    {
        float bodyTop = g_list.top + 38;
        float rowH = 34.0f;
        int first = (int)(g_scroll / rowH);
        int idx = first + (int)((y - bodyTop + (g_scroll - first * rowH)) / rowH);
        if (idx >= 0 && idx < (int)g_rows.size() && y >= bodyTop) g_hoverRow = idx;
    }
    if (InRect(g_track, x, y) || g_drag) g_hover.cursor = 1;
}

bool JournalWheel(float x, float y, int delta)
{
    if (!InRect(g_list, x, y)) return false;
    float bodyH = g_list.bottom - (g_list.top + 38) - 8;
    float maxS = ScrollMax(g_rows.size() * 34.0f, bodyH);
    g_scroll -= delta * 3.0f * 34.0f / 3.0f;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > maxS) g_scroll = maxS;
    Invalidate();
    return true;
}

bool JournalClick(float x, float y, bool right)
{
    if (InRect(g_track, x, y))
    {
        g_drag = true;
        g_dragY0 = y;
        g_dragOff0 = g_scroll;
        return true;
    }
    if (InRect(g_list, x, y) && g_hoverRow >= 0 && g_hoverRow < (int)g_rows.size())
    {
        const JRec& e = g_rows[g_hoverRow];
        // 双击看详情：把命令行贴到剪贴板，省得来回找
        if (!right && !e.detail.empty()) ClipPutText(e.detail);
        return true;
    }
    return false;
}

bool JournalCaptured() { return g_drag; }

void JournalDragTo(float x, float y)
{
    if (!g_drag) return;
    float bodyH = g_list.bottom - (g_list.top + 38) - 8;
    float contentH = g_rows.size() * 34.0f;
    if (contentH <= bodyH) return;
    float maxS = contentH - bodyH;
    float dy = y - g_dragY0;
    float trackH = g_track.bottom - g_track.top;
    g_scroll = g_dragOff0 + dy * (maxS / trackH);
    if (g_scroll < 0) g_scroll = 0;
    if (g_scroll > maxS) g_scroll = maxS;
    Invalidate();
}

void JournalRelease(float x, float y) { g_drag = false; }