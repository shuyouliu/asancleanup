// 阿三清理 - 主题、字体与通用绘制
#include "common.h"
#include <cmath>
#include <algorithm>

Theme g_th;
IDWriteTextFormat* g_fmt[FT_COUNT] = { nullptr };

ID2D1Factory*         g_d2d = nullptr;
IDWriteFactory*       g_dw  = nullptr;
ID2D1HwndRenderTarget* g_rt = nullptr;

// ------------------------------------------------------------------ 主题
static void ApplyDark()
{
    g_th.bg        = Rgb(15, 19, 22);
    g_th.side      = Rgb(18, 23, 27);
    g_th.panel     = Rgb(23, 29, 33);
    g_th.panel2    = Rgb(30, 38, 43);
    g_th.line      = Rgb(42, 52, 58);
    g_th.lineSoft  = Rgb(34, 42, 47);
    g_th.fg        = Rgb(230, 238, 241);
    g_th.fg2       = Rgb(154, 168, 175);
    g_th.fg3       = Rgb(108, 121, 127);
    g_th.accent    = Rgb(47, 191, 168);
    g_th.accentDim = Rgb(24, 62, 58);
    g_th.hover     = Rgb(33, 42, 47);
    g_th.sel       = Rgb(26, 56, 53);
    g_th.danger    = Rgb(224, 90, 90);
    g_th.ok        = Rgb(63, 191, 127);
    g_th.warn      = Rgb(224, 179, 74);
    g_th.field     = Rgb(17, 22, 26);
    g_th.shadow    = Rgb(0, 0, 0, 0.35f);
}

static void ApplyLight()
{
    g_th.bg        = Rgb(244, 246, 247);
    g_th.side      = Rgb(236, 240, 242);
    g_th.panel     = Rgb(255, 255, 255);
    g_th.panel2    = Rgb(248, 250, 251);
    g_th.line      = Rgb(219, 226, 229);
    g_th.lineSoft  = Rgb(232, 237, 239);
    g_th.fg        = Rgb(27, 36, 38);
    g_th.fg2       = Rgb(92, 107, 112);
    g_th.fg3       = Rgb(140, 154, 158);
    g_th.accent    = Rgb(15, 156, 136);
    g_th.accentDim = Rgb(226, 245, 241);
    g_th.hover     = Rgb(240, 245, 245);
    g_th.sel       = Rgb(226, 243, 239);
    g_th.danger    = Rgb(210, 74, 74);
    g_th.ok        = Rgb(42, 160, 106);
    g_th.warn      = Rgb(185, 134, 23);
    g_th.field     = Rgb(255, 255, 255);
    g_th.shadow    = Rgb(0, 0, 0, 0.12f);
}

void ThemeSet(int mode)
{
    if (mode == 1) ApplyLight();
    else ApplyDark();
    g_cfg.theme = mode;
}

// ------------------------------------------------------------------ 字体
static IDWriteTextFormat* MakeFmt(const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight)
{
    IDWriteTextFormat* f = nullptr;
    if (FAILED(g_dw->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                      DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", &f)))
        return nullptr;
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    return f;
}

void FontsCreate()
{
    for (int i = 0; i < FT_COUNT; ++i)
    {
        if (g_fmt[i]) { g_fmt[i]->Release(); g_fmt[i] = nullptr; }
    }
    const wchar_t* ui = L"Microsoft YaHei UI";
    g_fmt[FT_TITLE]   = MakeFmt(ui, 21.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g_fmt[FT_H2]      = MakeFmt(ui, 15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g_fmt[FT_BODY]    = MakeFmt(ui, 13.0f, DWRITE_FONT_WEIGHT_NORMAL);
    g_fmt[FT_BODYB]   = MakeFmt(ui, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g_fmt[FT_SMALL]   = MakeFmt(ui, 12.0f, DWRITE_FONT_WEIGHT_NORMAL);
    g_fmt[FT_SMALLB]  = MakeFmt(ui, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    g_fmt[FT_TINY]    = MakeFmt(ui, 11.0f, DWRITE_FONT_WEIGHT_NORMAL);
    g_fmt[FT_NUM]     = MakeFmt(L"Consolas", 13.0f, DWRITE_FONT_WEIGHT_NORMAL);
    g_fmt[FT_ICON]    = MakeFmt(L"Segoe MDL2 Assets", 14.0f, DWRITE_FONT_WEIGHT_NORMAL);
    g_fmt[FT_ICONBIG] = MakeFmt(L"Segoe MDL2 Assets", 17.0f, DWRITE_FONT_WEIGHT_NORMAL);
}

// ------------------------------------------------------------------ 基本图元
static ID2D1SolidColorBrush* Brush(ID2D1RenderTarget* rt, const D2D1_COLOR_F& c)
{
    ID2D1SolidColorBrush* b = nullptr;
    rt->CreateSolidColorBrush(c, &b);
    return b;
}

void FillRect(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const D2D1_COLOR_F& c)
{
    if (!rt) return;
    ID2D1SolidColorBrush* b = Brush(rt, c);
    if (!b) return;
    rt->FillRectangle(r, b);
    b->Release();
}

void FillRRect(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad, const D2D1_COLOR_F& c)
{
    if (!rt) return;
    if (rad <= 0.1f) { FillRect(rt, r, c); return; }
    ID2D1SolidColorBrush* b = Brush(rt, c);
    if (!b) return;
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, rad, rad);
    rt->FillRoundedRectangle(rr, b);
    b->Release();
}

void StrokeRRect(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad,
                 const D2D1_COLOR_F& c, float w)
{
    if (!rt) return;
    ID2D1SolidColorBrush* b = Brush(rt, c);
    if (!b) return;
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, rad, rad);
    rt->DrawRoundedRectangle(rr, b, w);
    b->Release();
}

void DrawLine(ID2D1RenderTarget* rt, float x1, float y1, float x2, float y2,
              const D2D1_COLOR_F& c, float w)
{
    if (!rt) return;
    ID2D1SolidColorBrush* b = Brush(rt, c);
    if (!b) return;
    rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), b, w);
    b->Release();
}

// ------------------------------------------------------------------ 文本
static void TextCore(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const std::wstring& s,
                     IDWriteTextFormat* fmt, const D2D1_COLOR_F& c, int al, int vl, bool wrap)
{
    if (!rt || !fmt || s.empty()) return;
    float w = r.right - r.left;
    float h = r.bottom - r.top;
    if (w <= 1.0f || h <= 1.0f) return;

    IDWriteTextLayout* lay = nullptr;
    if (FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt, w, h, &lay))) return;
    lay->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    lay->SetTextAlignment(al == AL_CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER
                        : al == AL_RIGHT  ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                          : DWRITE_TEXT_ALIGNMENT_LEADING);
    lay->SetParagraphAlignment(vl == VL_TOP    ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                             : vl == VL_BOTTOM ? DWRITE_PARAGRAPH_ALIGNMENT_FAR
                                               : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (!wrap)
    {
        DWRITE_TRIMMING tr{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        IDWriteInlineObject* sign = nullptr;
        if (SUCCEEDED(g_dw->CreateEllipsisTrimmingSign(lay, &sign)))
        {
            lay->SetTrimming(&tr, sign);
            sign->Release();
        }
    }
    ID2D1SolidColorBrush* b = Brush(rt, c);
    if (b)
    {
        rt->DrawTextLayout(D2D1::Point2F(r.left, r.top), lay, b);
        b->Release();
    }
    lay->Release();
}

void DrawText(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const std::wstring& s,
              int fmt, const D2D1_COLOR_F& c, int al, int vl)
{
    TextCore(rt, r, s, g_fmt[fmt], c, al, vl, false);
}

void DrawTextWrap(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const std::wstring& s,
                  int fmt, const D2D1_COLOR_F& c, int al)
{
    TextCore(rt, r, s, g_fmt[fmt], c, al, VL_TOP, true);
}

void DrawIcon(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, const wchar_t* glyph,
              const D2D1_COLOR_F& c, int fmt, int al)
{
    DrawText(rt, r, glyph, fmt, c, al, VL_MIDDLE);
}

// ------------------------------------------------------------------ 控件
void DrawBtn(ID2D1RenderTarget* rt, const UiBtn& b, bool hover)
{
    float rad = 8.0f;
    D2D1_COLOR_F bg;
    D2D1_COLOR_F fg = g_th.fg;
    bool border = false;
    D2D1_COLOR_F bc = g_th.line;

    switch (b.kind)
    {
    case 1:  // 主按钮
        bg = b.enabled ? (hover ? Rgb(60, 208, 184) : g_th.accent) : g_th.line;
        fg = b.enabled ? Rgb(6, 34, 31) : g_th.fg3;
        break;
    case 2:  // 危险
        bg = b.enabled ? (hover ? Rgb(236, 108, 108) : g_th.danger) : g_th.line;
        fg = b.enabled ? Rgb(255, 255, 255) : g_th.fg3;
        break;
    case 3:  // 幽灵
        bg = hover && b.enabled ? g_th.hover : Rgb(0, 0, 0, 0.0f);
        fg = b.enabled ? g_th.fg2 : g_th.fg3;
        break;
    default: // 普通
        bg = hover && b.enabled ? g_th.hover : g_th.panel2;
        fg = b.enabled ? g_th.fg : g_th.fg3;
        border = true;
        break;
    }

    if (b.active && b.kind == 3)
    {
        bg = g_th.accentDim;
        fg = g_th.accent;
    }

    if (bg.a > 0.01f) FillRRect(rt, b.r, rad, bg);
    if (border) StrokeRRect(rt, D2D1::RectF(b.r.left + 0.5f, b.r.top + 0.5f, b.r.right - 0.5f, b.r.bottom - 0.5f), rad, bc);
    DrawText(rt, b.r, b.text, b.kind == 1 || b.kind == 2 ? FT_BODYB : FT_BODY, fg, AL_CENTER);
}

void DrawCheck(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, bool on, bool hover)
{
    float rad = 4.0f;
    if (on)
    {
        FillRRect(rt, r, rad, hover ? Rgb(60, 208, 184) : g_th.accent);
        float cx = (r.left + r.right) * 0.5f;
        float cy = (r.top + r.bottom) * 0.5f;
        D2D1_COLOR_F tick = Rgb(8, 40, 36);
        DrawLine(rt, cx - 4.5f, cy + 0.5f, cx - 1.2f, cy + 3.6f, tick, 2.0f);
        DrawLine(rt, cx - 1.6f, cy + 3.4f, cx + 4.6f, cy - 3.4f, tick, 2.0f);
    }
    else
    {
        FillRRect(rt, r, rad, hover ? g_th.hover : Rgb(0, 0, 0, 0));
        StrokeRRect(rt, r, rad, hover ? g_th.fg3 : g_th.line, 1.4f);
    }
}

void DrawBar(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float ratio,
             const D2D1_COLOR_F& fill, const D2D1_COLOR_F& back)
{
    if (ratio < 0) ratio = 0;
    if (ratio > 1) ratio = 1;
    float h = r.bottom - r.top;
    FillRRect(rt, r, h * 0.5f, back);
    if (ratio > 0.001f)
    {
        float w = (r.right - r.left) * ratio;
        if (w < h) w = h;
        FillRRect(rt, D2D1::RectF(r.left, r.top, r.left + w, r.bottom), h * 0.5f, fill);
    }
}

float ScrollMax(float contentH, float viewH)
{
    float m = contentH - viewH;
    return m > 0 ? m : 0.0f;
}

bool ScrollThumbRect(const D2D1_RECT_F& track, float contentH, float viewH,
                     float offset, D2D1_RECT_F* out)
{
    if (!out) return false;
    float trackH = track.bottom - track.top;
    if (trackH <= 0 || contentH <= viewH + 0.5f) return false;
    float thumbH = trackH * (viewH / contentH);
    if (thumbH < 26.0f) thumbH = 26.0f;
    float maxOff = ScrollMax(contentH, viewH);
    float t = maxOff > 0 ? offset / maxOff : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float top = track.top + (trackH - thumbH) * t;
    *out = D2D1::RectF(track.left, top, track.right, top + thumbH);
    return true;
}

void DrawVScroll(ID2D1RenderTarget* rt, const D2D1_RECT_F& track, float contentH,
                 float viewH, float offset, bool hover)
{
    D2D1_RECT_F thumb;
    if (!ScrollThumbRect(track, contentH, viewH, offset, &thumb)) return;
    float w = hover ? 8.0f : 5.0f;
    float cx = (track.left + track.right) * 0.5f;
    D2D1_RECT_F r = D2D1::RectF(cx - w * 0.5f, thumb.top + 1, cx + w * 0.5f, thumb.bottom - 1);
    FillRRect(rt, r, w * 0.5f, hover ? Rgb(150, 165, 172, 0.55f) : Rgb(130, 145, 152, 0.35f));
}

void DrawSpinner(ID2D1RenderTarget* rt, float cx, float cy, float r, float angle)
{
    if (!rt) return;
    for (int i = 0; i < 8; ++i)
    {
        float a = angle + i * 0.7854f;
        float alpha = 0.12f + 0.11f * i;
        float x1 = cx + cosf(a) * (r - 5.0f);
        float y1 = cy + sinf(a) * (r - 5.0f);
        float x2 = cx + cosf(a) * r;
        float y2 = cy + sinf(a) * r;
        DrawLine(rt, x1, y1, x2, y2, Rgb(47, 191, 168, alpha), 2.4f);
    }
}

void DrawCard(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad)
{
    FillRRect(rt, r, rad, g_th.panel);
    StrokeRRect(rt, D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f),
                rad, g_th.lineSoft);
}