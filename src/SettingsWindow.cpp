#include "pch.h"
#include "SettingsWindow.h"
#include "Settings.h"
#include "resource.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <vector>

// Custom-painted light Chinese settings window for Grouped Task View.
// Note: Does NOT modify Windows startup/registry settings.

namespace
{
    const wchar_t kClass[] = L"GroupedTaskView_Settings";
    const wchar_t kAppName[] = L"\u5206\u7ec4\u4efb\u52a1\u89c6\u56fe"; // 分组任务视图

    enum : int { ID_MATCH = 1002, ID_NAME = 1003 };

    const Gdiplus::Color kBg(255, 246, 249, 253);
    const Gdiplus::Color kPanel(255, 255, 255, 255);
    const Gdiplus::Color kRowHover(255, 242, 247, 253);
    const Gdiplus::Color kRowSel(255, 228, 239, 255);
    const Gdiplus::Color kBorder(255, 200, 214, 230);
    const Gdiplus::Color kInput(255, 255, 255, 255);
    const Gdiplus::Color kText(255, 22, 41, 65);
    const Gdiplus::Color kMuted(255, 82, 103, 128);
    const Gdiplus::Color kAccent(255, 17, 104, 200);
    const Gdiplus::Color kAccentHover(255, 12, 86, 169);
    const Gdiplus::Color kAccentSoft(255, 217, 235, 255);
    const Gdiplus::Color kAccentSoftHover(255, 200, 223, 255);
    const Gdiplus::Color kAccentText(255, 18, 85, 159);
    const Gdiplus::Color kCheck(255, 20, 107, 212);
    const Gdiplus::Color kChip(255, 229, 237, 247);
    const Gdiplus::Color kDanger(255, 181, 44, 50);
    const Gdiplus::Color kDangerBorder(255, 241, 193, 197);
    const Gdiplus::Color kDangerHover(255, 255, 233, 233);
    const Gdiplus::Color kButton(255, 229, 237, 247);
    const Gdiplus::Color kButtonHover(255, 215, 230, 249);
    const COLORREF kInputRef = RGB(255,255,255);
    const COLORREF kTextRef = RGB(22,41,65);

    const int kW = 580, kH = 668, kPad = 24;
    const int kRowH = 44, kListY = 262, kListH = 5 * kRowH + 12;
    const int kEditLabelY = kListY + kListH + 14, kEditY = kEditLabelY + 22, kEditH = 36;
    const int kMatchX = kPad, kMatchW = 176, kNameX = kMatchX + kMatchW + 10, kNameW = 176;
    const int kAddX = kNameX + kNameW + 10, kAddW = 84, kClearX = kAddX + kAddW + 8, kClearW = kW - kPad - (kAddX + kAddW + 8);
    const int kFooterY = kEditY + kEditH + 22;
    const int kBtnY = kH - kPad - 38, kBtnH = 38, kCancelW = 96, kSaveW = 104;

    enum Hit : int
    {
        HIT_NONE = 0, HIT_STABLE, HIT_OVERRIDE, HIT_ADD, HIT_CLEAR, HIT_SAVE, HIT_CANCEL,
        HIT_ROW = 100,
        HIT_REMOVE = 10000,
    };

    struct State
    {
        HWND hwnd = nullptr, match = nullptr, name = nullptr;
        HFONT editFont = nullptr;
        HBRUSH inputBrush = nullptr;
        std::vector<GroupRule> rules;
        bool stableOrder = true;
        bool overrideTV = false;
        int selected = -1, hover = HIT_NONE, scroll = 0;
        HWND focusEdit = nullptr;
        UINT dpi = 96;
    };

    HWND g_wnd = nullptr;

    int S(const State* st, int v) { return MulDiv(v, static_cast<int>(st->dpi), 96); }
    float SF(const State* st, float v) { return v * st->dpi / 96.0f; }

    std::wstring GetText(HWND edit)
    {
        const int n = GetWindowTextLengthW(edit);
        std::wstring s(n, L'\0');
        if (n) GetWindowTextW(edit, s.data(), n + 1);
        return s;
    }

    std::wstring Trim(std::wstring s)
    {
        const auto b = s.find_first_not_of(L" \t");
        if (b == std::wstring::npos) return L"";
        const auto e = s.find_last_not_of(L" \t");
        return s.substr(b, e - b + 1);
    }

    RECT R(const State* st, int x, int y, int w, int h)
    {
        return RECT{ S(st, x), S(st, y), S(st, x + w), S(st, y + h) };
    }

    RECT CheckRowRect(const State* st, int i) { return R(st, kPad, 92 + i * 36, kW - 2 * kPad, 32); }
    RECT ListRect(const State* st) { return R(st, kPad, kListY, kW - 2 * kPad, kListH); }
    RECT RowRect(const State* st, int i)
    {
        RECT r = R(st, kPad + 6, kListY + 6 + i * kRowH, kW - 2 * kPad - 12, kRowH - 4);
        OffsetRect(&r, 0, -st->scroll);
        return r;
    }
    RECT RemoveRect(const State* st, int i)
    {
        RECT row = RowRect(st, i);
        const int s = S(st, 28);
        const int cy = (row.top + row.bottom) / 2;
        return RECT{ row.right - S(st, 8) - s, cy - s / 2, row.right - S(st, 8), cy + s / 2 };
    }
    RECT MatchBox(const State* st) { return R(st, kMatchX, kEditY, kMatchW, kEditH); }
    RECT NameBox(const State* st) { return R(st, kNameX, kEditY, kNameW, kEditH); }
    RECT AddRect(const State* st) { return R(st, kAddX, kEditY, kAddW, kEditH); }
    RECT ClearRect(const State* st) { return R(st, kClearX, kEditY, kClearW, kEditH); }
    RECT SaveRect(const State* st) { return R(st, kW - kPad - kCancelW - 10 - kSaveW, kBtnY, kSaveW, kBtnH); }
    RECT CancelRect(const State* st) { return R(st, kW - kPad - kCancelW, kBtnY, kCancelW, kBtnH); }

    int MaxScroll(const State* st)
    {
        const int content = S(st, 12 + static_cast<int>(st->rules.size()) * kRowH);
        return std::max(0, content - S(st, kListH));
    }

    bool In(const RECT& r, POINT p) { return PtInRect(&r, p) != FALSE; }

    int HitTest(const State* st, POINT p)
    {
        if (In(CheckRowRect(st, 0), p)) return HIT_STABLE;
        if (In(CheckRowRect(st, 1), p)) return HIT_OVERRIDE;
        if (In(AddRect(st), p)) return HIT_ADD;
        if (In(ClearRect(st), p)) return HIT_CLEAR;
        if (In(SaveRect(st), p)) return HIT_SAVE;
        if (In(CancelRect(st), p)) return HIT_CANCEL;
        if (In(ListRect(st), p))
        {
            for (int i = 0; i < static_cast<int>(st->rules.size()); ++i)
            {
                if (In(RemoveRect(st, i), p)) return HIT_REMOVE + i;
                if (In(RowRect(st, i), p)) return HIT_ROW + i;
            }
        }
        return HIT_NONE;
    }

    void RoundRectPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float rad)
    {
        const float d = rad * 2;
        path.AddArc(r.X, r.Y, d, d, 180, 90);
        path.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
        path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
        path.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
        path.CloseFigure();
    }

    Gdiplus::RectF F(const RECT& r)
    {
        return Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                              static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top));
    }

    void FillRound(Gdiplus::Graphics& g, const RECT& r, float rad, const Gdiplus::Color& fill,
                   const Gdiplus::Color* border = nullptr, float borderW = 1.0f)
    {
        Gdiplus::RectF rf = F(r);
        rf.Width -= 1; rf.Height -= 1;
        Gdiplus::GraphicsPath path;
        RoundRectPath(path, rf, rad);
        Gdiplus::SolidBrush b(fill);
        g.FillPath(&b, &path);
        if (border)
        {
            Gdiplus::Pen pen(*border, borderW);
            g.DrawPath(&pen, &path);
        }
    }

    void Text(Gdiplus::Graphics& g, const std::wstring& s, const Gdiplus::Font& font, const Gdiplus::Color& c,
              const Gdiplus::RectF& r, Gdiplus::StringAlignment h = Gdiplus::StringAlignmentNear,
              Gdiplus::StringAlignment v = Gdiplus::StringAlignmentCenter, bool wrap = false)
    {
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(h);
        fmt.SetLineAlignment(v);
        fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        if (!wrap) fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        Gdiplus::SolidBrush b(c);
        g.DrawString(s.c_str(), static_cast<INT>(s.size()), &font, r, &fmt, &b);
    }

    float MeasureW(Gdiplus::Graphics& g, const std::wstring& s, const Gdiplus::Font& font)
    {
        Gdiplus::RectF out;
        Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
        fmt.SetFormatFlags(Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
        g.MeasureString(s.c_str(), static_cast<INT>(s.size()), &font, Gdiplus::PointF(0, 0), &fmt, &out);
        return out.Width;
    }

    void DrawCheckRow(Gdiplus::Graphics& g, const State* st, const RECT& row, bool checked, bool hover,
                      const wchar_t* label, const Gdiplus::Font& font)
    {
        const int box = S(st, 20);
        const int cy = (row.top + row.bottom) / 2;
        RECT b{ row.left, cy - box / 2, row.left + box, cy + box / 2 };
        if (checked)
        {
            FillRound(g, b, SF(st, 4), kCheck);
            Gdiplus::Pen tick(Gdiplus::Color(255, 255, 255, 255), SF(st, 2.2f));
            tick.SetLineJoin(Gdiplus::LineJoinRound);
            tick.SetStartCap(Gdiplus::LineCapRound);
            tick.SetEndCap(Gdiplus::LineCapRound);
            const float x = static_cast<float>(b.left), y = static_cast<float>(b.top), s = static_cast<float>(box);
            Gdiplus::PointF pts[3] = { { x + s * 0.24f, y + s * 0.52f }, { x + s * 0.43f, y + s * 0.70f }, { x + s * 0.76f, y + s * 0.32f } };
            g.DrawLines(&tick, pts, 3);
        }
        else
        {
            const Gdiplus::Color edge = hover ? kAccentText : kMuted;
            FillRound(g, b, SF(st, 4), kInput, &edge, SF(st, 1.5f));
        }
        Gdiplus::RectF tr(static_cast<float>(b.right + S(st, 12)), static_cast<float>(row.top),
                          static_cast<float>(row.right - b.right - S(st, 12)), static_cast<float>(row.bottom - row.top));
        Text(g, label, font, kText, tr);
    }

    void DrawButton(Gdiplus::Graphics& g, const State* st, const RECT& r, const std::wstring& label,
                    const Gdiplus::Font& font, const Gdiplus::Color& fill, const Gdiplus::Color& textC,
                    const Gdiplus::Color* border = nullptr)
    {
        FillRound(g, r, SF(st, 6), fill, border);
        Text(g, label, font, textC, F(r), Gdiplus::StringAlignmentCenter);
    }

    void Paint(State* st, HDC hdc)
    {
        RECT client;
        GetClientRect(st->hwnd, &client);
        const int cw = client.right, ch = client.bottom;
        if (cw <= 0 || ch <= 0) return;

        Gdiplus::Bitmap buffer(cw, ch, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(&buffer);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.Clear(kBg);

        Gdiplus::FontFamily yahei(L"Microsoft YaHei UI");
        Gdiplus::FontFamily segoe(L"Segoe UI");
        const Gdiplus::FontFamily& fam = yahei.IsAvailable() ? yahei : segoe;
        Gdiplus::Font title(&fam, SF(st, 19), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font section(&fam, SF(st, 13), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font body(&fam, SF(st, 14), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font bodyBold(&fam, SF(st, 14), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font smallFont(&fam, SF(st, 12.5f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font chipFont(&fam, SF(st, 13), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        // Header
        {
            const float dot = SF(st, 10);
            Gdiplus::SolidBrush db(kAccent);
            g.FillEllipse(&db, SF(st, kPad), SF(st, 31) - dot / 2, dot, dot);
            const float tx = SF(st, kPad + 20);
            Gdiplus::RectF tr(tx, SF(st, 16), SF(st, 220), SF(st, 30));
            Text(g, kAppName, title, kText, tr);
            const float tw = MeasureW(g, kAppName, title);
            Gdiplus::RectF sr(tx + tw + SF(st, 12), SF(st, 18), SF(st, 120), SF(st, 30));
            Text(g, L"\u8bbe\u7f6e", body, kMuted, sr); // 设置
        }

        // General options
        Text(g, L"\u5e38\u89c4\u9009\u9879", section, kMuted, Gdiplus::RectF(SF(st, kPad), SF(st, 62), SF(st, 300), SF(st, 22))); // 常规选项
        DrawCheckRow(g, st, CheckRowRect(st, 0), st->stableOrder, st->hover == HIT_STABLE,
                     L"\u4fdd\u6301\u7a97\u53e3\u4e0e\u5206\u7ec4\u7a33\u5b9a\u987a\u5e8f\uff08\u907f\u514d\u5207\u6362\u7a97\u53e3\u540e\u4e71\u5e8f\uff09", body);
        DrawCheckRow(g, st, CheckRowRect(st, 1), st->overrideTV, st->hover == HIT_OVERRIDE,
                     L"\u63a5\u7ba1\u4efb\u52a1\u680f\u539f\u751f\u5165\u53e3\uff08\u9ed8\u8ba4\u5173\u95ed\uff0c\u4fdd\u7559\u4efb\u52a1\u680f\u539f\u751f\u4efb\u52a1\u89c6\u56fe\uff09", body);

        Gdiplus::Pen divider(kBorder, 1.0f);
        g.DrawLine(&divider, SF(st, kPad), SF(st, 176), SF(st, kW - kPad), SF(st, 176));

        // App-level rules
        Text(g, L"\u5e94\u7528\u7ea7\u9ed8\u8ba4\u5206\u7ec4\u89c4\u5219\uff08\u53ef\u9009\uff09", section, kMuted,
             Gdiplus::RectF(SF(st, kPad), SF(st, 190), SF(st, 360), SF(st, 22))); // 应用级默认分组规则（可选）
        Text(g, L"\u6309\u5e94\u7528\u540d\u6216 .exe \u81ea\u52a8\u91cd\u547d\u540d/\u5408\u5e76\u5206\u7ec4\u3002\u82e5\u9700\u5bf9\u5355\u4e2a\u7a97\u53e3\u8de8\u5e94\u7528\u7f16\u7ec4\u3001\u56fa\u5b9a\u6216\u6536\u7eb3\uff0c\u76f4\u63a5\u5728 Win+Tab \u9762\u677f\u53f3\u952e\u64cd\u4f5c\u5373\u53ef\u3002",
             smallFont, kMuted, Gdiplus::RectF(SF(st, kPad), SF(st, 212), SF(st, kW - 2 * kPad), SF(st, 44)),
             Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentNear, true);

        const RECT list = ListRect(st);
        FillRound(g, list, SF(st, 10), kPanel, &kBorder);

        if (st->rules.empty())
        {
            Text(g, L"\u6682\u65e0\u5e94\u7528\u7ea7\u89c4\u5219\uff0c\u53ef\u5728\u4e0b\u65b9\u6dfb\u52a0", body, kMuted, F(list), Gdiplus::StringAlignmentCenter);
        }
        else
        {
            RECT inner = list;
            InflateRect(&inner, -S(st, 2), -S(st, 2));
            g.SetClip(F(inner));
            float chipCol = SF(st, 60);
            for (const auto& r : st->rules)
                chipCol = std::max(chipCol, MeasureW(g, r.match, chipFont) + SF(st, 22));
            chipCol = std::min(chipCol, SF(st, 190));
            for (int i = 0; i < static_cast<int>(st->rules.size()); ++i)
            {
                const RECT row = RowRect(st, i);
                if (row.bottom < list.top || row.top > list.bottom) continue;
                const bool sel = (i == st->selected);
                const bool hov = (st->hover == HIT_ROW + i || st->hover == HIT_REMOVE + i);
                if (sel)
                {
                    FillRound(g, row, SF(st, 8), kRowSel);
                    RECT bar{ row.left, row.top + S(st, 8), row.left + S(st, 3), row.bottom - S(st, 8) };
                    FillRound(g, bar, SF(st, 1.5f), kAccent);
                }
                else if (hov)
                {
                    FillRound(g, row, SF(st, 8), kRowHover);
                }

                const std::wstring& m = st->rules[i].match;
                const float maxChip = SF(st, 190);
                const float chipW = std::min(maxChip, MeasureW(g, m, chipFont) + SF(st, 22));
                const float cy = (row.top + row.bottom) / 2.0f;
                Gdiplus::RectF chip(static_cast<float>(row.left + S(st, 12)), cy - SF(st, 13), chipW, SF(st, 26));
                {
                    Gdiplus::GraphicsPath p;
                    RoundRectPath(p, chip, SF(st, 6));
                    Gdiplus::SolidBrush cb(kChip);
                    g.FillPath(&cb, &p);
                }
                Text(g, m, chipFont, kText, chip, Gdiplus::StringAlignmentCenter);

                const float ax = chip.X + chipCol + SF(st, 10);
                Text(g, L"\u2192", body, kMuted, Gdiplus::RectF(ax, static_cast<float>(row.top), SF(st, 20),
                                                                static_cast<float>(row.bottom - row.top)));
                const RECT rem = RemoveRect(st, i);
                const float nx = ax + SF(st, 26);
                Text(g, st->rules[i].name, bodyBold, kText,
                     Gdiplus::RectF(nx, static_cast<float>(row.top), rem.left - S(st, 10) - nx,
                                    static_cast<float>(row.bottom - row.top)));

                const bool remHot = (st->hover == HIT_REMOVE + i);
                FillRound(g, rem, SF(st, 6), remHot ? kDangerHover : kPanel, &kDangerBorder);
                Gdiplus::Pen x(kDanger, SF(st, 1.6f));
                x.SetStartCap(Gdiplus::LineCapRound);
                x.SetEndCap(Gdiplus::LineCapRound);
                const float c1 = (rem.left + rem.right) / 2.0f, c2 = (rem.top + rem.bottom) / 2.0f, k = SF(st, 5);
                g.DrawLine(&x, c1 - k, c2 - k, c1 + k, c2 + k);
                g.DrawLine(&x, c1 - k, c2 + k, c1 + k, c2 - k);
            }
            g.ResetClip();

            const int maxs = MaxScroll(st);
            if (maxs > 0)
            {
                const float trackTop = static_cast<float>(list.top + S(st, 8));
                const float trackH = static_cast<float>(list.bottom - list.top - S(st, 16));
                const float content = trackH + maxs;
                const float thumbH = std::max(SF(st, 24), trackH * trackH / content);
                const float thumbY = trackTop + (trackH - thumbH) * st->scroll / maxs;
                Gdiplus::RectF thumb(static_cast<float>(list.right - S(st, 7)), thumbY, SF(st, 3), thumbH);
                Gdiplus::GraphicsPath p;
                RoundRectPath(p, thumb, SF(st, 1.5f));
                Gdiplus::SolidBrush tb(kMuted);
                g.FillPath(&tb, &p);
            }
        }

        // Editor
        Text(g, L"\u5339\u914d\u5173\u952e\u8bcd\uff08\u5e94\u7528\u540d / .exe\uff09", smallFont, kMuted,
             Gdiplus::RectF(SF(st, kMatchX), SF(st, kEditLabelY), SF(st, kMatchW), SF(st, 20)));
        Text(g, L"\u76ee\u6807\u5206\u7ec4\u540d\u79f0", smallFont, kMuted,
             Gdiplus::RectF(SF(st, kNameX), SF(st, kEditLabelY), SF(st, kNameW), SF(st, 20)));
        const Gdiplus::Color* mb = (st->focusEdit == st->match) ? &kAccent : &kBorder;
        const Gdiplus::Color* nb = (st->focusEdit == st->name) ? &kAccent : &kBorder;
        FillRound(g, MatchBox(st), SF(st, 6), kInput, mb, st->focusEdit == st->match ? SF(st, 1.5f) : 1.0f);
        FillRound(g, NameBox(st), SF(st, 6), kInput, nb, st->focusEdit == st->name ? SF(st, 1.5f) : 1.0f);

        const bool editing = st->selected >= 0;
        DrawButton(g, st, AddRect(st), editing ? L"\u66f4\u65b0" : L"+ \u6dfb\u52a0", body,
                   st->hover == HIT_ADD ? kAccentSoftHover : kAccentSoft, kText);
        DrawButton(g, st, ClearRect(st), L"\u6e05\u7a7a", body, st->hover == HIT_CLEAR ? kButtonHover : kButton, kText, &kBorder);

        g.DrawLine(&divider, SF(st, kPad), SF(st, kFooterY), SF(st, kW - kPad), SF(st, kFooterY));

        const RECT save = SaveRect(st);
        const float tipW = static_cast<float>(save.left) - SF(st, kPad + 12);
        Text(g, L"\u5feb\u6377\u952e\uff1aWin+Tab \u5206\u7ec4\u89c6\u56fe \u00b7 Win+Shift+Tab \u539f\u751f\u4efb\u52a1\u89c6\u56fe \u00b7 \u6258\u76d8\u53f3\u952e\u53ef\u9000\u51fa", smallFont, kMuted,
             Gdiplus::RectF(SF(st, kPad), SF(st, kFooterY + 12), SF(st, kW - 2 * kPad), SF(st, 20)));
        Text(g, L"\u914d\u7f6e\u4ec5\u4fdd\u5b58\u5728\u672c\u673a\uff0c\u4e0d\u4fee\u6539\u7cfb\u7edf\u8bbe\u7f6e\u3002", smallFont, kAccentText,
             Gdiplus::RectF(SF(st, kPad), static_cast<float>(save.top), tipW, static_cast<float>(save.bottom - save.top)));

        DrawButton(g, st, save, L"\u4fdd\u5b58", bodyBold, st->hover == HIT_SAVE ? kAccentHover : kAccent,
                   Gdiplus::Color(255, 255, 255, 255));
        DrawButton(g, st, CancelRect(st), L"\u53d6\u6d88", body, st->hover == HIT_CANCEL ? kButtonHover : kButton, kText, &kBorder);

        Gdiplus::Graphics screen(hdc);
        screen.DrawImage(&buffer, 0, 0, cw, ch);
    }

    void Invalidate(State* st) { InvalidateRect(st->hwnd, nullptr, FALSE); }

    void LayoutEdits(State* st)
    {
        if (st->editFont) DeleteObject(st->editFont);
        st->editFont = CreateFontW(-S(st, 14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
        const int eh = S(st, 22);
        auto place = [&](HWND e, const RECT& box)
        {
            SendMessageW(e, WM_SETFONT, reinterpret_cast<WPARAM>(st->editFont), TRUE);
            const int y = box.top + (box.bottom - box.top - eh) / 2;
            MoveWindow(e, box.left + S(st, 10), y, box.right - box.left - S(st, 20), eh, TRUE);
        };
        place(st->match, MatchBox(st));
        place(st->name, NameBox(st));
    }

    void Select(State* st, int i)
    {
        st->selected = i;
        if (i >= 0 && i < static_cast<int>(st->rules.size()))
        {
            SetWindowTextW(st->match, st->rules[i].match.c_str());
            SetWindowTextW(st->name, st->rules[i].name.c_str());
        }
        Invalidate(st);
    }

    void ClearEditor(State* st)
    {
        st->selected = -1;
        SetWindowTextW(st->match, L"");
        SetWindowTextW(st->name, L"");
        SetFocus(st->match);
        Invalidate(st);
    }

    void ScrollToRow(State* st, int i)
    {
        const int top = S(st, 6 + i * kRowH), bottom = top + S(st, kRowH);
        if (top < st->scroll) st->scroll = top - S(st, 6);
        else if (bottom > st->scroll + S(st, kListH)) st->scroll = bottom - S(st, kListH) + S(st, 6);
        st->scroll = std::clamp(st->scroll, 0, MaxScroll(st));
    }

    void AddOrUpdate(State* st)
    {
        const std::wstring m = Trim(GetText(st->match)), n = Trim(GetText(st->name));
        if (m.empty() || n.empty())
        {
            SetFocus(m.empty() ? st->match : st->name);
            MessageBeep(MB_OK);
            return;
        }
        if (st->selected >= 0 && st->selected < static_cast<int>(st->rules.size()))
        {
            st->rules[st->selected] = GroupRule{ m, n };
        }
        else
        {
            st->rules.push_back(GroupRule{ m, n });
            ScrollToRow(st, static_cast<int>(st->rules.size()) - 1);
        }
        ClearEditor(st);
    }

    void ApplyPrefill(State* st, const std::wstring& match, const std::wstring& name)
    {
        if (match.empty() && name.empty()) return;
        for (int i = 0; i < static_cast<int>(st->rules.size()); ++i)
        {
            if (_wcsicmp(st->rules[i].match.c_str(), match.c_str()) == 0)
            {
                Select(st, i);
                ScrollToRow(st, i);
                SetFocus(st->name);
                SendMessageW(st->name, EM_SETSEL, 0, -1);
                return;
            }
        }
        st->selected = -1;
        SetWindowTextW(st->match, match.c_str());
        SetWindowTextW(st->name, name.c_str());
        SetFocus(st->name);
        SendMessageW(st->name, EM_SETSEL, 0, -1);
        Invalidate(st);
    }

    LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref)
    {
        auto* st = reinterpret_cast<State*>(ref);
        if (msg == WM_GETDLGCODE) return DLGC_WANTALLKEYS | DefSubclassProc(hwnd, msg, wParam, lParam);
        if (msg == WM_KEYDOWN)
        {
            if (wParam == VK_RETURN) { AddOrUpdate(st); return 0; }
            if (wParam == VK_ESCAPE) { DestroyWindow(st->hwnd); return 0; }
            if (wParam == VK_TAB) { SetFocus(hwnd == st->match ? st->name : st->match); return 0; }
        }
        if (msg == WM_CHAR && (wParam == L'\r' || wParam == 27 || wParam == L'\t')) return 0;
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    void ApplyFrame(HWND hwnd)
    {
        const BOOL dark = FALSE;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
        const COLORREF caption = RGB(246,249,253), text = RGB(22,41,65);
        DwmSetWindowAttribute(hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof(caption));
        DwmSetWindowAttribute(hwnd, 36 /*DWMWA_TEXT_COLOR*/, &text, sizeof(text));
        DwmSetWindowAttribute(hwnd, 34 /*DWMWA_BORDER_COLOR*/, &caption, sizeof(caption));
    }

    void SizeForDpi(HWND hwnd, UINT dpi, const RECT* suggested)
    {
        RECT r{ 0, 0, MulDiv(kW, dpi, 96), MulDiv(kH, dpi, 96) };
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (suggested)
        {
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        else
        {
            HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO mi{ sizeof(mi) };
            GetMonitorInfoW(mon, &mi);
            const RECT& wa = mi.rcWork;
            SetWindowPos(hwnd, nullptr, wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2,
                         w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        auto* st = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg)
        {
        case WM_CREATE:
        {
            st = new State();
            st->hwnd = hwnd;
            st->dpi = GetDpiForWindow(hwnd);
            if (st->dpi == 0) st->dpi = 96;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            HINSTANCE hi = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));

            st->inputBrush = CreateSolidBrush(kInputRef);
            const DWORD es = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL;
            st->match = CreateWindowExW(0, L"EDIT", L"", es, 0, 0, 10, 10, hwnd,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MATCH)), hi, nullptr);
            st->name = CreateWindowExW(0, L"EDIT", L"", es, 0, 0, 10, 10, hwnd,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_NAME)), hi, nullptr);
            SetWindowSubclass(st->match, EditProc, 1, reinterpret_cast<DWORD_PTR>(st));
            SetWindowSubclass(st->name, EditProc, 1, reinterpret_cast<DWORD_PTR>(st));
            SendMessageW(st->match, EM_SETLIMITTEXT, 200, 0);
            SendMessageW(st->name, EM_SETLIMITTEXT, 200, 0);
            LayoutEdits(st);

            ApplyFrame(hwnd);
            st->rules = Settings::LoadRules();
            st->stableOrder = Settings::StableOrder();
            st->overrideTV = Settings::OverrideSystemTaskView();
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (st) Paint(st, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, kTextRef);
            SetBkColor(dc, kInputRef);
            return reinterpret_cast<LRESULT>(st->inputBrush);
        }

        case WM_DPICHANGED:
        {
            st->dpi = HIWORD(wParam);
            SizeForDpi(hwnd, st->dpi, reinterpret_cast<RECT*>(lParam));
            LayoutEdits(st);
            st->scroll = std::clamp(st->scroll, 0, MaxScroll(st));
            Invalidate(st);
            return 0;
        }

        case WM_MOUSEMOVE:
        {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            const int h = HitTest(st, POINT{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
            if (h != st->hover) { st->hover = h; Invalidate(st); }
            return 0;
        }

        case WM_MOUSELEAVE:
            if (st->hover != HIT_NONE) { st->hover = HIT_NONE; Invalidate(st); }
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && st && st->hover != HIT_NONE)
            {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        case WM_MOUSEWHEEL:
        {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            st->scroll = std::clamp(st->scroll - MulDiv(delta, S(st, kRowH), WHEEL_DELTA), 0, MaxScroll(st));
            POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hwnd, &p);
            st->hover = HitTest(st, p);
            Invalidate(st);
            return 0;
        }

        case WM_LBUTTONDOWN:
        {
            const int h = HitTest(st, POINT{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
            if (h == HIT_STABLE) { st->stableOrder = !st->stableOrder; Invalidate(st); }
            else if (h == HIT_OVERRIDE) { st->overrideTV = !st->overrideTV; Invalidate(st); }
            else if (h == HIT_ADD) AddOrUpdate(st);
            else if (h == HIT_CLEAR) ClearEditor(st);
            else if (h == HIT_SAVE)
            {
                Settings::SaveRules(st->rules);
                Settings::SetStableOrder(st->stableOrder);
                Settings::SetOverrideSystemTaskView(st->overrideTV);
                DestroyWindow(hwnd);
            }
            else if (h == HIT_CANCEL) DestroyWindow(hwnd);
            else if (h >= HIT_REMOVE)
            {
                const int i = h - HIT_REMOVE;
                if (i < static_cast<int>(st->rules.size()))
                {
                    st->rules.erase(st->rules.begin() + i);
                    if (st->selected == i) ClearEditor(st);
                    else if (st->selected > i) --st->selected;
                    st->scroll = std::clamp(st->scroll, 0, MaxScroll(st));
                    POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                    st->hover = HitTest(st, p);
                    Invalidate(st);
                }
            }
            else if (h >= HIT_ROW)
            {
                const int i = h - HIT_ROW;
                if (i == st->selected) ClearEditor(st);
                else
                {
                    Select(st, i);
                    SetFocus(st->name);
                    const int len = GetWindowTextLengthW(st->name);
                    SendMessageW(st->name, EM_SETSEL, len, len);
                }
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        case WM_COMMAND:
        {
            const int code = HIWORD(wParam);
            const HWND ctl = reinterpret_cast<HWND>(lParam);
            if (code == EN_SETFOCUS) { st->focusEdit = ctl; Invalidate(st); }
            else if (code == EN_KILLFOCUS) { if (st->focusEdit == ctl) st->focusEdit = nullptr; Invalidate(st); }
            return 0;
        }

        case WM_ACTIVATE:
            if (LOWORD(wParam) != WA_INACTIVE && st && !GetFocus()) SetFocus(st->match);
            return 0;

        case WM_DESTROY:
            if (st)
            {
                RemoveWindowSubclass(st->match, EditProc, 1);
                RemoveWindowSubclass(st->name, EditProc, 1);
                if (st->editFont) DeleteObject(st->editFont);
                if (st->inputBrush) DeleteObject(st->inputBrush);
                delete st;
            }
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            g_wnd = nullptr;
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }
}

void ShowSettingsWindow(HINSTANCE hinstance, const wchar_t* prefillMatch, const wchar_t* prefillName)
{
    const std::wstring match = prefillMatch ? prefillMatch : L"";
    const std::wstring name = prefillName ? prefillName : L"";

    if (g_wnd && IsWindow(g_wnd))
    {
        if (auto* st = reinterpret_cast<State*>(GetWindowLongPtrW(g_wnd, GWLP_USERDATA)))
            ApplyPrefill(st, match, name);
        ShowWindow(g_wnd, SW_RESTORE);
        SetForegroundWindow(g_wnd);
        return;
    }

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    static bool registered = false;
    if (!registered)
    {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kClass;
        wc.hIcon = LoadIconW(hinstance, MAKEINTRESOURCEW(IDI_APPICON));
        RegisterClassExW(&wc);
        registered = true;
    }

    const DPI_AWARENESS_CONTEXT prev = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_wnd = CreateWindowExW(0, kClass, L"\u5206\u7ec4\u4efb\u52a1\u89c6\u56fe \u00b7 \u8bbe\u7f6e", // 分组任务视图 · 设置
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, hinstance, nullptr);
    if (g_wnd)
    {
        SizeForDpi(g_wnd, GetDpiForWindow(g_wnd), nullptr);
        if (auto* st = reinterpret_cast<State*>(GetWindowLongPtrW(g_wnd, GWLP_USERDATA)))
        {
            ShowWindow(g_wnd, SW_SHOW);
            SetForegroundWindow(g_wnd);
            SetFocus(st->match);
            ApplyPrefill(st, match, name);
        }
    }
    if (prev) SetThreadDpiAwarenessContext(prev);
}
