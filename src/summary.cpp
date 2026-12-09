// Detailed Summary window, painted like Goals.
#include "summary.hpp"
#include "settings.hpp"
#include "ui.hpp"
#include <dwmapi.h>
#include <commctrl.h>
#include <windowsx.h>
#include <array>
#include <uxtheme.h>
#include <format>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include <future>
#include <thread>
#include <objbase.h>
#include <winrt/base.h>

namespace companion {
namespace {
using namespace ui;
constexpr int max_skills = 12, max_gained = 15, max_used = 8;

std::wstring compact(double value) {
    if (value >= 1e6) return std::format(L"{:.1f}M", value / 1e6);
    if (value >= 1e4) return std::format(L"{:.1f}k", value / 1e3);
    return grouped(static_cast<long long>(value));
}
std::wstring signed_amount(long long value) {
    return (value >= 0 ? L"+" : L"−") + grouped(value);
}
// rows in a section share a card
struct Row {
    enum Kind { heading, line, note, divider, hover_hint } kind{};
    std::wstring left, left_detail, right, right_detail;
    bool left_detail_gain{};
    bool right_gain{};
    int height{}; // DIP
    bool danger{}; // shown in red
    std::wstring hover_text;
};

constexpr int first_ranking_tab = 610;
constexpr std::array ranking_labels{L"Crafting", L"Gathering", L"Combat"};

struct Summary {
    GdiplusSession gdiplus;
    BufferedPaintSession buffered_paint;
    std::wstring heading=L"While you were away";
    std::wstring subtitle;
    std::wstring character;
    RankingGlow glow=RankingGlow::rainbow;
    std::array<std::vector<Row>, ranking_labels.size()> pages;
    size_t page{};
    const std::vector<Row>& rows() const { return pages[page]; }
    FontPtr title, body, strong, caption; // not "small": the RPC headers define it as a macro
    int scroll{};
    int content_height{};
    HWND tooltip{};
    const Row* hovered_row{};
};
HWND open_window{}, ranking_window{};

std::vector<Row> build_rows(const ProgressChange& change, bool new_save) {
    std::vector<Row> rows;
    auto heading = [&](const wchar_t* text) { rows.push_back({Row::heading, text, {}, {}, {}, false, false, 34}); };
    auto note = [&](std::wstring text) { rows.push_back({Row::note, std::move(text), {}, {}, {}, false, false, 40}); };
    if (!new_save && !change.deaths) {
        note(L"Melvor has not saved since you hid it, so new progress is not visible yet.");
        return rows;
    }
    if (change.empty()) {
        note(L"No new XP, items, or GP in the latest save.");
        return rows;
    }
    if (change.deaths > 0) {
        Row died{Row::note, death_text(change)};
        died.danger = true;
        died.height = 56;
        rows.push_back(died);
    }
    // rates use the time between the two saves
    double hours = static_cast<double>(change.between_saves.count()) / 3600.0;
    if (!change.skills.empty()) {
        heading(L"Skills");
        for (size_t i = 0; i < change.skills.size() && i < max_skills; ++i) {
            const auto& skill = change.skills[i];
            Row row{Row::line, skill.name};
            if (skill.to > skill.from) {
                row.left_detail = std::format(L"Level {} → {}", skill.from, skill.to);
                row.left_detail_gain = true;
            } else {
                row.left_detail = std::format(L"Level {}", skill.to);
            }
            if (skill.xp_to_next > 0)
                row.left_detail += std::format(L" · {} XP to {}", grouped(static_cast<long long>(skill.xp_to_next + 0.999)), skill.to + 1);
            row.right = L"+" + grouped(static_cast<long long>(skill.xp)) + L" XP";
            row.right_gain = true;
            if (change.between_saves >= std::chrono::minutes(1)) row.right_detail = compact(skill.xp / hours) + L" XP/h";
            row.height = 50;
            rows.push_back(row);
        }
        if (change.skills.size() > max_skills) note(std::format(L"+{} more skills", change.skills.size() - max_skills));
    }
    auto items = [&](const wchar_t* title, const std::vector<ItemChange>& list, size_t limit, bool gain) {
        if (list.empty()) return;
        heading(title);
        for (size_t i = 0; i < list.size() && i < limit; ++i) {
            Row row{Row::line, list[i].name, {}, signed_amount(list[i].change)};
            row.right_gain = gain;
            row.height = 32;
            rows.push_back(row);
        }
        if (list.size() > limit) note(std::format(L"+{} more items", list.size() - limit));
    };
    items(L"Items gained", change.gained, max_gained, true);
    items(L"Items used", change.used, max_used, false);
    if (change.gp || change.slayer_coins) {
        heading(L"Currency");
        if (change.gp) rows.push_back({Row::line, L"GP", {}, signed_amount(change.gp), {}, false, change.gp > 0, 32});
        if (change.slayer_coins)
            rows.push_back({Row::line, L"Slayer coins", {}, signed_amount(change.slayer_coins), {}, false, change.slayer_coins > 0, 32});
    }
    return rows;
}

int header_height(HWND window) { return dip(window, window==ranking_window ? 108 : 78); }
int footer_height(HWND window) { return dip(window, 64); }
RECT content_area(HWND window) {
    RECT client{};
    GetClientRect(window, &client);
    return {0, header_height(window), client.right, client.bottom - footer_height(window)};
}
int max_scroll(HWND window, const Summary& summary) {
    auto area = content_area(window);
    return std::max(0, summary.content_height - static_cast<int>(area.bottom - area.top));
}

void draw_ranking_subtitle(HWND window,HDC dc,const Summary& summary,RECT bounds,const Palette& colors) {
    auto font=summary.body.get();
    static const std::wstring combat=L"To be released", combat_with_name=L": To be released";
    const auto& subtitle=summary.page==2 ? (summary.character.empty() ? combat : combat_with_name) : summary.subtitle;
    if (summary.character.empty()) {
        draw_text(dc,font,colors.muted,subtitle,bounds,DT_LEFT | DT_END_ELLIPSIS);
        return;
    }

    SIZE width{};
    auto previous=SelectObject(dc,font);
    GetTextExtentPoint32W(dc,summary.character.c_str(),static_cast<int>(summary.character.size()),&width);
    SelectObject(dc,previous);
    const int name_width=std::min<int>(width.cx+dip(window,2),(bounds.right-bounds.left)/2);
    RECT name=bounds;
    name.right=name.left+name_width;
    bounds.left=name.right;
    draw_text(dc,font,colors.muted,subtitle,bounds,DT_LEFT | DT_END_ELLIPSIS);
    if (name_width<=0) return;

    using namespace Gdiplus;
    Graphics graphics(dc);
    graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    Font name_font(dc,font);
    StringFormat format(StringFormat::GenericTypographic());
    format.SetAlignment(StringAlignmentNear);
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    auto area=rectf(name);
    const auto text=summary.character.c_str();
    const REAL radius=dipf(window,1.3f);
    constexpr std::array dark_inks{RGB(139,246,192),RGB(120,224,255),RGB(207,174,255),RGB(255,208,127)};
    constexpr std::array light_inks{RGB(0,122,81),RGB(0,106,144),RGB(106,58,162),RGB(146,87,0)};
    const bool rainbow_glow=summary.glow==RankingGlow::rainbow;
    const bool dark=dark_mode();
    const auto ink=(dark ? dark_inks : light_inks)[static_cast<size_t>(rainbow_glow ? RankingGlow::cyan : summary.glow)];
    auto glow_clip=area;
    glow_clip.X-=radius;
    glow_clip.Width+=radius;
    graphics.SetClip(glow_clip);
    SolidBrush halo(Color(dark_mode() ? 100 : 58,GetRValue(ink),GetGValue(ink),GetBValue(ink)));
    for (PointF offset : {PointF(-radius,0),PointF(radius,0),PointF(0,-radius),PointF(0,radius)}) {
        auto glow=area;
        glow.Offset(offset);
        graphics.DrawString(text,-1,&name_font,glow,&format,&halo);
    }
    if (rainbow_glow) {
        const Color dark_colors[]{Color(255,255,114,166),Color(255,255,211,113),Color(255,118,236,174),
                                  Color(255,109,213,255),Color(255,193,153,255)};
        const Color light_colors[]{Color(255,164,32,99),Color(255,137,73,0),Color(255,0,103,70),
                                   Color(255,0,91,148),Color(255,108,45,163)};
        const auto* gradient_colors=dark ? dark_colors : light_colors;
        const REAL stops[]{0,0.25f,0.5f,0.75f,1};
        LinearGradientBrush fill(area,gradient_colors[0],gradient_colors[4],LinearGradientModeHorizontal);
        fill.SetInterpolationColors(gradient_colors,stops,5);
        graphics.DrawString(text,-1,&name_font,area,&format,&fill);
    } else {
        SolidBrush fill(color(ink));
        graphics.DrawString(text,-1,&name_font,area,&format,&fill);
    }
}

void draw_hover_star(HWND window,HDC dc,int y,const Palette& colors) {
    using namespace Gdiplus;
    const float left=dipf(window,20), top=static_cast<float>(y)+dipf(window,5);
    const PointF sketch[]{
        {2,5},{7,5},{12,0},{11,5},{18,5},{11,8},{9,13},{7,9},{0,13},{5,7}
    };
    PointF points[std::size(sketch)];
    for (size_t i=0; i<std::size(sketch); ++i)
        points[i]={left+dipf(window,sketch[i].X),top+dipf(window,sketch[i].Y)};
    Graphics graphics(dc);
    prepare(graphics);
    Pen ink(color(colors.gain),dipf(window,1.25f));
    ink.SetLineJoin(LineJoinRound);
    graphics.DrawPolygon(&ink,points,static_cast<INT>(std::size(points)));
}

void paint(HWND window, Summary& summary) {
    PAINTSTRUCT ps{};
    HDC target = BeginPaint(window, &ps);
    RECT client{};
    GetClientRect(window, &client);
    HDC dc{};
    HPAINTBUFFER buffer = BeginBufferedPaint(target, &client, BPBF_TOPDOWNDIB, nullptr, &dc);
    if (!buffer) dc = target;
    auto p = palette();
    auto d = [window](int value) { return dip(window, value); };
    SetDCBrushColor(dc, p.background);
    FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));

    draw_text(dc, summary.title.get(), p.text, summary.heading, {d(20), d(14), client.right - d(20), d(42)}, DT_LEFT);
    RECT subtitle{d(20),d(42),client.right-d(20),d(64)};
    if (window==ranking_window) draw_ranking_subtitle(window,dc,summary,subtitle,p);
    else draw_text(dc,summary.body.get(),p.muted,summary.subtitle,subtitle,DT_LEFT | DT_END_ELLIPSIS);

    auto area = content_area(window);
    int saved = SaveDC(dc);
    IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);
    {
        Gdiplus::Graphics graphics(dc);
        prepare(graphics);
        graphics.SetClip(rectf(area));
        int y = area.top - summary.scroll;
        for (size_t i = 0; i < summary.rows().size();) {
            if (summary.rows()[i].kind != Row::line) { y += d(summary.rows()[i].height); ++i; continue; }
            int top = y;
            while (i < summary.rows().size() && summary.rows()[i].kind == Row::line) { y += d(summary.rows()[i].height); ++i; }
            fill_rounded(graphics, Gdiplus::RectF(static_cast<float>(d(12)), static_cast<float>(top - d(4)),
                                                  static_cast<float>(client.right - d(24)), static_cast<float>(y - top + d(8))),
                         dipf(window, 8), p.card);
            y += d(8);
        }
        if (int limit = max_scroll(window, summary); limit > 0) {
            // scrollbar
            float track = static_cast<float>(area.bottom - area.top) - dipf(window, 8);
            float thumb = std::max(dipf(window, 24), track * track / (track + static_cast<float>(limit)));
            float offset = (track - thumb) * static_cast<float>(summary.scroll) / static_cast<float>(limit);
            fill_rounded(graphics, Gdiplus::RectF(static_cast<float>(client.right) - dipf(window, 7),
                                                  static_cast<float>(area.top) + dipf(window, 4) + offset, dipf(window, 3), thumb),
                         dipf(window, 1.5f), p.line);
        }
    }
    int y = area.top - summary.scroll;
    for (size_t i = 0; i < summary.rows().size(); ++i) {
        const auto& row = summary.rows()[i];
        int height = d(row.height);
        RECT r{d(28), y, client.right - d(28), y + height};
        if (row.kind == Row::heading) {
            r.top += d(10);
            draw_text(dc, summary.caption.get(), p.muted, row.left, r, DT_LEFT);
        } else if (row.kind == Row::divider) {
            const LONG middle=y+height/2;
            RECT rule{d(20),middle,client.right-d(20),middle+std::max(1,d(1))};
            SetDCBrushColor(dc,dark_mode() ? RGB(111,213,225) : RGB(32,136,153));
            FillRect(dc,&rule,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        } else if (row.kind == Row::hover_hint) {
            draw_hover_star(window,dc,y,p);
            r.left=d(41);
            draw_text(dc,summary.body.get(),p.muted,row.left,r,DT_LEFT | DT_END_ELLIPSIS);
        } else if (row.kind == Row::note) {
            RECT text = r;
            text.left = d(20);
            auto old = SelectObject(dc, summary.body.get());
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, row.danger ? p.alert : p.muted);
            DrawTextW(dc, row.left.c_str(), -1, &text, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, old);
        } else if (row.left_detail.empty() && row.right_detail.empty()) {
            draw_text(dc, summary.body.get(), p.text, row.left, r, DT_LEFT | DT_END_ELLIPSIS);
            draw_text(dc, summary.strong.get(), row.right_gain ? p.gain : p.muted, row.right, r, DT_RIGHT);
        } else {
            RECT upper{r.left, r.top + d(6), r.right, r.top + height / 2 + d(1)};
            RECT lower{r.left, r.top + height / 2 - d(1), r.right, r.bottom - d(6)};
            draw_text(dc, summary.strong.get(), p.text, row.left, RECT{upper.left,upper.top,upper.right - d(98),upper.bottom}, DT_LEFT | DT_END_ELLIPSIS);
            draw_text(dc, summary.strong.get(), row.right_gain ? p.gain : p.muted, row.right, upper, DT_RIGHT);
            RECT detail = lower;
            detail.right -= d(96);
            if (window==ranking_window && row.right_detail.empty()) {
                detail.right=lower.right;
            } else if (window==ranking_window) {
                SIZE extent{};
                auto previous=SelectObject(dc,summary.caption.get());
                GetTextExtentPoint32W(dc,row.right_detail.c_str(),static_cast<int>(row.right_detail.size()),&extent);
                SelectObject(dc,previous);
                detail.right=lower.right-extent.cx-d(8);
            } // room for the rate
            draw_text(dc, summary.caption.get(), row.left_detail_gain ? p.gain : p.muted, row.left_detail, detail, DT_LEFT | DT_END_ELLIPSIS);
            draw_text(dc, summary.caption.get(), p.muted, row.right_detail, lower, DT_RIGHT);
        }
        y += height;
        if (i + 1 < summary.rows().size() && row.kind == Row::line && summary.rows()[i + 1].kind != Row::line) y += d(8);
    }
    RestoreDC(dc, saved);

    RECT separator{0, client.bottom - footer_height(window), client.right, client.bottom - footer_height(window) + std::max(1, d(1))};
    SetDCBrushColor(dc, p.line);
    FillRect(dc, &separator, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    if (buffer) EndBufferedPaint(buffer, TRUE);
    EndPaint(window, &ps);
}

int measure_content(HWND window, const std::vector<Row>& rows) {
    int height = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        height += dip(window, rows[i].height);
        if (rows[i].kind == Row::line && (i + 1 == rows.size() || rows[i + 1].kind != Row::line))
            height += dip(window, 8);
    }
    return height + dip(window, 8);
}

constexpr UINT hover_text_flags=DT_LEFT | DT_NOPREFIX | DT_WORDBREAK;

LRESULT CALLBACK hover_card_proc(HWND window,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto& summary=*reinterpret_cast<Summary*>(data);
    if (message==WM_NCHITTEST) return HTTRANSPARENT;
    if (message==WM_ERASEBKGND) return 1;
    if (message!=WM_PAINT) return DefSubclassProc(window,message,wp,lp);

    PAINTSTRUCT ps{};
    HDC dc=BeginPaint(window,&ps);
    RECT frame{};
    GetClientRect(window,&frame);
    const auto colors=palette();
    const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    auto fill=[&](COLORREF color) {
        SetDCBrushColor(dc,color);
        FillRect(dc,&frame,brush);
    };
    fill(colors.line);
    InflateRect(&frame,-dip(window,3),-dip(window,3));
    fill(colors.background);
    InflateRect(&frame,-dip(window,2),-dip(window,2));
    fill(colors.accent);
    InflateRect(&frame,-dip(window,1),-dip(window,1));
    fill(colors.card);
    InflateRect(&frame,-dip(window,8),-dip(window,6));
    if (summary.hovered_row) {
        auto previous=SelectObject(dc,summary.body.get());
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,colors.text);
        DrawTextW(dc,summary.hovered_row->hover_text.c_str(),-1,&frame,hover_text_flags);
        SelectObject(dc,previous);
    }
    EndPaint(window,&ps);
    return 0;
}

void show_hover_card(HWND window,const Summary& summary,POINT cursor) {
    if (!summary.tooltip || !summary.hovered_row) return;
    ClientToScreen(window,&cursor);
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromPoint(cursor,MONITOR_DEFAULTTONEAREST),&monitor)) return;

    const int pad_x=dip(window,14), pad_y=dip(window,12), gap=dip(window,12);
    const auto& work=monitor.rcWork;
    RECT text{0,0,std::min<LONG>(dip(window,260),work.right-work.left-2*pad_x),0};
    HDC dc=GetDC(window);
    if (!dc) return;
    auto previous=SelectObject(dc,summary.body.get());
    DrawTextW(dc,summary.hovered_row->hover_text.c_str(),-1,&text,hover_text_flags | DT_CALCRECT);
    SelectObject(dc,previous);
    ReleaseDC(window,dc);
    const int width=text.right+2*pad_x, height=text.bottom+2*pad_y;
    LONG left=cursor.x+gap, top=cursor.y+gap;
    if (left+width>work.right) left=cursor.x-gap-width;
    if (top+height>work.bottom) top=cursor.y-gap-height;
    left=std::clamp(left,work.left,std::max(work.left,work.right-width));
    top=std::clamp(top,work.top,std::max(work.top,work.bottom-height));
    SetWindowPos(summary.tooltip,HWND_TOPMOST,left,top,width,height,SWP_SHOWWINDOW | SWP_NOACTIVATE);
    InvalidateRect(summary.tooltip,nullptr,FALSE);
}

void clear_hover(HWND window, Summary& summary) {
    if (!summary.hovered_row) return;
    summary.hovered_row=nullptr;
    ShowWindow(summary.tooltip,SW_HIDE);
    TRACKMOUSEEVENT cancel{sizeof(cancel),TME_CANCEL | TME_HOVER | TME_LEAVE,window,0};
    TrackMouseEvent(&cancel);
}

void track_ranking_row(HWND window,Summary& summary,POINT cursor) {
    if (!summary.tooltip) return;
    const Row* hovered=nullptr;
    const auto area=content_area(window);
    const int margin=dip(window,12);
    if (PtInRect(&area,cursor) && cursor.x>=margin && cursor.x<area.right-margin) {
        int top=area.top-summary.scroll;
        const auto& rows=summary.rows();
        for (size_t i=0; i<rows.size(); ++i) {
            const auto& row=rows[i];
            const int bottom=top+dip(window,row.height);
            if (cursor.y>=top && cursor.y<bottom && !row.hover_text.empty()) {
                hovered=&row;
                break;
            }
            top=bottom;
            if (row.kind==Row::line && i+1<rows.size() && rows[i+1].kind!=Row::line)
                top+=dip(window,8);
        }
    }
    if (hovered==summary.hovered_row) return;
    clear_hover(window,summary);
    if (!hovered) return;
    TRACKMOUSEEVENT track{sizeof(track),TME_HOVER | TME_LEAVE,window,350};
    if (TrackMouseEvent(&track)) summary.hovered_row=hovered;
}

void scroll_to(HWND window, Summary& summary, int value) {
    value = std::clamp(value, 0, max_scroll(window, summary));
    if (value == summary.scroll) return;
    clear_hover(window,summary);
    summary.scroll = value;
    InvalidateRect(window, nullptr, FALSE);
}

INT_PTR CALLBACK summary_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* summary = reinterpret_cast<Summary*>(GetWindowLongPtrW(window, DWLP_USER));
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(window, DWLP_USER, lp);
        return FALSE; // show_summary() sizes it
    }
    if (!summary) return FALSE;
    switch (message) {
    case WM_ERASEBKGND:
        SetWindowLongPtrW(window, DWLP_MSGRESULT, 1);
        return TRUE;
    case WM_PAINT:
        paint(window, *summary);
        return TRUE;
    case WM_DRAWITEM: {
        const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        const bool ranking_tab=window==ranking_window &&
            item.CtlID>=first_ranking_tab && item.CtlID<first_ranking_tab+ranking_labels.size();
        if (ranking_tab) {
            const size_t index=item.CtlID-first_ranking_tab;
            const bool selected=index==summary->page;
            const auto colors=palette();
            const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
            SetDCBrushColor(item.hDC,selected ? colors.card : colors.background);
            FillRect(item.hDC,&item.rcItem,brush);
            SetDCBrushColor(item.hDC,selected ? colors.accent : colors.line);
            FrameRect(item.hDC,&item.rcItem,brush);
            const std::wstring label=ranking_labels[index];
            draw_text(item.hDC,summary->strong.get(),selected ? colors.text : colors.muted,label,item.rcItem,DT_CENTER);
            if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
                RECT focus=item.rcItem;
                InflateRect(&focus,-dip(window,3),-dip(window,3));
                DrawFocusRect(item.hDC,&focus);
            }
        } else {
            draw_button(item,ButtonStyle::outline,summary->body.get(),summary->strong.get());
        }
        return TRUE;
    }
    case WM_MOUSEMOVE:
        track_ranking_row(window,*summary,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        return FALSE;
    case WM_MOUSEHOVER:
        show_hover_card(window,*summary,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        return TRUE;
    case WM_MOUSELEAVE:
        clear_hover(window,*summary);
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(wp)==WA_INACTIVE) clear_hover(window,*summary);
        return FALSE;
    case WM_MOUSEWHEEL:
        scroll_to(window, *summary, summary->scroll - GET_WHEEL_DELTA_WPARAM(wp) * dip(window, 48) / WHEEL_DELTA);
        return TRUE;
    case WM_COMMAND: {
        const int id=LOWORD(wp);
        if (id==IDOK || id==IDCANCEL) {
            DestroyWindow(window);
            return TRUE;
        }
        if (window==ranking_window && id>=first_ranking_tab &&
            id<first_ranking_tab+static_cast<int>(ranking_labels.size()) && HIWORD(wp)==BN_CLICKED) {
            InvalidateRect(GetDlgItem(window,first_ranking_tab+static_cast<int>(summary->page)),nullptr,FALSE);
            clear_hover(window,*summary);
            summary->page=static_cast<size_t>(id-first_ranking_tab);
            summary->scroll=0;
            summary->content_height=measure_content(window,summary->rows());
            InvalidateRect(GetDlgItem(window,id),nullptr,FALSE);
            InvalidateRect(window,nullptr,FALSE);
        }
        return TRUE;
    }
    case WM_CLOSE:
        DestroyWindow(window);
        return TRUE;
    case WM_NCDESTROY:
        if (summary->tooltip) DestroyWindow(summary->tooltip);
        delete summary;
        SetWindowLongPtrW(window, DWLP_USER, 0);
        if (open_window == window) open_window = nullptr;
        if (ranking_window == window) ranking_window = nullptr;
        return FALSE;
    }
    return FALSE;
}
}

static void open_report(std::unique_ptr<Summary> state,HICON icon,HWND& slot);

void show_summary(const ProgressChange& change, std::chrono::seconds hidden_for, bool new_save, HICON icon) {
    auto state = std::make_unique<Summary>();
    state->pages[0] = build_rows(change, new_save);
    state->subtitle = L"Hidden " + duration_text(hidden_for);
    if (new_save && change.total_level_to > change.total_level_from)
        state->subtitle += std::format(L" · Total level {} → {}", change.total_level_from, change.total_level_to);
    open_report(std::move(state),icon,open_window);
}

void show_money_ranking(const MoneyRanking& ranking,HICON icon,RankingDivider divider,RankingGlow glow) {
    auto state=std::make_unique<Summary>();
    state->heading=L"Personalized money making methods";
    state->character=ranking.character;
    state->glow=glow;
    state->subtitle=ranking.character.empty() ? L"Top 20 by estimated GP/h" : L": Top 20 by estimated GP/h";
    auto build_page=[divider](const std::vector<MoneyMethod>& methods,const wchar_t* note) {
        std::vector<Row> rows;
        auto add_rule=[&] { rows.push_back({Row::divider,{},{},{},{},false,false,12}); };
        if (divider==RankingDivider::below_tabs) add_rule();
        rows.push_back({Row::note,note,{},{},{},false,false,40});
        if (methods.empty()) {
            rows.push_back({Row::note,L"No verified profitable methods available in this category.",{},{},{},false,false,45});
        } else {
            if (divider==RankingDivider::between_descriptions) add_rule();
            rows.push_back({Row::hover_hint,L"Hover each method for more details",{},{},{},false,false,24});
            if (divider==RankingDivider::below_hint) add_rule();
            rows.push_back({Row::note,{},{},{},{},false,false,10});
        }
        for (const auto& method : methods) {
            Row row{Row::line,method.name};
            row.left_detail=method.skill;
            row.right=grouped(std::llround(method.gp_per_hour))+L" GP/h";
            const bool one_off=method.one_off() && !method.bait;
            if (method.bait) {
                row.left_detail+=L" · "+method.bait->name;
            } else if (method.batches) {
                const auto seconds=std::llround(*method.batches*method.seconds_per_batch+method.initial_seconds);
                const auto duration=seconds<3600 ? std::format(L"{}m {}s",seconds/60,seconds%60)
                                                 : duration_text(std::chrono::seconds(seconds));
                if (method.skill==L"Mining") row.left_detail+=L" · "+grouped(*method.batches)+L" "+method.detail;
                else row.left_detail+=method.detail.empty() ? L" · "+grouped(*method.batches)+L" runs"
                                                        : L" · "+grouped(*method.batches)+L" attempts "+method.detail;
                if (one_off) {
                    // The stock is all there is, so show the total instead of an hourly rate.
                    row.right=grouped(std::llround(*method.batches*method.net_per_batch))+L" GP in "+duration;
                } else {
                    row.right_detail=grouped(std::llround(*method.batches*method.net_per_batch))+L" GP in "+duration;
                }
            } else if (method.skill==L"Thieving" && !method.detail.empty()) {
                row.left_detail=L"Thieving · Death risk";
                row.right_detail=L"Before food costs";
            } else {
                row.left_detail+=L" · No supply limit";
            }
            const auto& value=method.breakdown;
            const double cycles_per_hour=3600/method.seconds_per_batch;
            auto add_value=[&](const wchar_t* label,double amount) {
                const auto rounded=std::llround(amount*cycles_per_hour);
                if (!rounded) return;
                if (!row.hover_text.empty()) row.hover_text+=L"\r\n";
                row.hover_text+=std::format(L"{}: {}{} GP/h",label,rounded<0 ? L"−" : L"",grouped(rounded));
            };
            const bool fishing=method.skill==L"Fishing";
            add_value(L"Raw GP",value.raw_gp);
            add_value(fishing ? L"Fish" : L"Items",value.items);
            add_value(fishing ? L"Special drops" : L"Rare items",value.rare_items);
            add_value(fishing ? L"Junk" : L"Other drops",value.byproducts);
            add_value(L"Supplies",-value.supplies);
            if (method.bait && method.batches) {
                const auto seconds=std::chrono::seconds(std::llround(*method.batches*method.seconds_per_batch));
                if (!row.hover_text.empty()) row.hover_text+=L"\r\n\r\n";
                row.hover_text+=std::format(L"{} will last {}",method.bait->name,duration_text(seconds));
            }
            for (const auto& boost : method.consumables) {
                if (!row.hover_text.empty()) row.hover_text+=L"\r\n\r\n";
                const auto used=std::llround(boost.used_per_hour);
                const auto hourly=boost.used_per_hour<0.05 ? std::wstring(L"<0.1")
                    : std::abs(boost.used_per_hour-used)<0.05 ? grouped(used)
                    : std::format(L"{:.1f}",boost.used_per_hour);
                const auto gp=std::llround(boost.gp_per_hour);
                row.hover_text+=std::format(L"With {}\r\n{}{} GP/h · {} used/h\r\n{} owned",boost.name,
                    gp<0 ? L"−" : L"",grouped(gp),hourly,grouped(boost.owned));
            }
            row.height=50;
            rows.push_back(std::move(row));
        }
        return rows;
    };
    state->pages[0]=build_page(ranking.crafting,
        L"Estimated profit from selling products per hour, bonuses and upgrades accounted for.");
    state->pages[1]=build_page(ranking.gathering,
        L"Estimated net gain per hour, bonuses and upgrades accounted for.");
    state->pages[2].push_back({Row::note,L"Combat GP estimates are still in development and will arrive in a future release.",
                               {},{},{},false,false,55});
    open_report(std::move(state),icon,ranking_window);
}

static void open_report(std::unique_ptr<Summary> state,HICON icon,HWND& slot) {
    if (slot) DestroyWindow(slot);
    HWND window = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(205), nullptr, summary_proc,
                                     reinterpret_cast<LPARAM>(state.get()));
    if (!window) throw std::runtime_error("Could not open the summary");
    auto* summary = state.release(); // freed in WM_NCDESTROY
    slot = window;
    if (slot == ranking_window) SetWindowTextW(window,L"GP Ranking - Melvor Companion");

    BOOL dark = dark_mode();
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    if (icon) {
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
    }
    summary->title = make_font(window, 13, FW_SEMIBOLD);
    summary->body = make_font(window, 10, FW_NORMAL);
    summary->strong = make_font(window, 10, FW_SEMIBOLD);
    summary->caption = make_font(window, 9, FW_NORMAL);
    summary->content_height=measure_content(window,summary->rows());
    int largest_content=summary->content_height;
    auto add_button=[&](const wchar_t* label,int id,size_t index,int top) {
        return CreateWindowExW(0,L"Button",label,WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            dip(window,20+102*static_cast<int>(index)),dip(window,top),dip(window,96),dip(window,27),
            window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr)!=nullptr;
    };
    if (window==ranking_window) {
        summary->tooltip=CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,L"STATIC",nullptr,
            WS_POPUP,0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (summary->tooltip &&
            !SetWindowSubclass(summary->tooltip,hover_card_proc,1,reinterpret_cast<DWORD_PTR>(summary))) {
            DestroyWindow(summary->tooltip);
            summary->tooltip=nullptr;
        }
        for (size_t tab=0; tab<ranking_labels.size(); ++tab) {
            if (!add_button(ranking_labels[tab],first_ranking_tab+static_cast<int>(tab),tab,67)) {
                DestroyWindow(window);
                throw std::runtime_error("Could not create ranking tabs");
            }
            largest_content=std::max(largest_content,measure_content(window,summary->pages[tab]));
        }
    }
    // fit content, max 70% of the screen, near the tray
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &monitor);
    const RECT& work = monitor.rcWork;
    int height = std::min<int>(header_height(window) + largest_content + footer_height(window),
                          (work.bottom - work.top) * 7 / 10);
    RECT frame{0, 0, dip(window, 380), height};
    AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
                             static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), GetDpiForWindow(window));
    int width = frame.right - frame.left, outer = frame.bottom - frame.top;
    SetWindowPos(window, HWND_TOP, work.right - width - dip(window, 12), work.bottom - outer - dip(window, 12), width, outer,
                 SWP_NOACTIVATE);
    RECT client{};
    GetClientRect(window, &client);
    SetWindowPos(GetDlgItem(window, IDCANCEL), nullptr, client.right - dip(window, 100), client.bottom - dip(window, 48),
                 dip(window, 88), dip(window, 32), SWP_NOZORDER | SWP_NOACTIVATE);
    // A background launch can override the process's first ShowWindow with SW_HIDE.
    SetWindowPos(window, nullptr, 0, 0, 0, 0,
                 SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    SetForegroundWindow(window);
    SetFocus(GetDlgItem(window, IDCANCEL));
}

bool summary_message(MSG& message) {
    return (ranking_window && IsDialogMessageW(ranking_window,&message)) ||
           (open_window && IsDialogMessageW(open_window,&message));
}

HWND summary_window() { return open_window; }
HWND money_ranking_window() { return ranking_window; }
}
