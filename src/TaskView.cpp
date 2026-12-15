#include "pch.h"
#include "TaskView.h"
#include "WindowEnumerator.h"
#include "DesktopMover.h"
#include "SettingsWindow.h"
#include "Settings.h"
#include "InputDialog.h"

#include <windowsx.h>
#include <commctrl.h>
#include <climits>
#include <cwctype>
#include <algorithm>
#include <gdiplus.h>
#include <objbase.h>
#include <shobjidl.h>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdiplus.lib")

#ifndef DWMWA_CLOAKED
#define DWMWA_CLOAKED 14
#endif
#ifndef DWM_CLOAKED_SHELL
#define DWM_CLOAKED_SHELL 0x0000002
#endif

// Touch gesture status (from <tpcshrd.h>): lets a window tell the shell to skip
// the "press and hold = right-click" detection, whose ~2s wait otherwise stalls
// the start of a touch drag (the expanding ring you see before the tile moves).
#ifndef WM_TABLET_QUERYSYSTEMGESTURESTATUS
#define WM_TABLET_QUERYSYSTEMGESTURESTATUS 0x02CC
#endif
#ifndef TABLET_DISABLE_PRESSANDHOLD
#define TABLET_DISABLE_PRESSANDHOLD      0x00000001
#define TABLET_DISABLE_PENTAPFEEDBACK    0x00000008
#define TABLET_DISABLE_PENBARRELFEEDBACK 0x00000010
#define TABLET_DISABLE_FLICKS            0x00010000
#endif

using namespace Gdiplus;

namespace
{
    const wchar_t TaskViewClassName[] = L"GroupedTaskView_Overlay";
    const wchar_t HoverPopupClassName[] = L"GroupedTaskView_HoverPreview";
    const wchar_t BadgePopupClassName[] = L"GroupedTaskView_BadgePopover";
    constexpr int ID_SEARCH_EDIT = 3001;
    constexpr UINT_PTR kTimerDesktop = 2;
    constexpr UINT_PTR kTimerExpire = 3;
    constexpr UINT_PTR kTimerLogo = 4;
    constexpr UINT_PTR kTimerHover = 5;
    constexpr UINT_PTR kTimerBadgeOpen = 6;
    constexpr UINT_PTR kTimerBadgeClose = 7;
    constexpr int kHoverDelayMs = 300;
    constexpr int kBadgeOpenDelayMs = 160;
    constexpr int kBadgeCloseDelayMs = 220;
    constexpr int kMaxRecentItems = 6;
    constexpr int kMaxBadgePopItems = 10;

    std::wstring ToLowerView(std::wstring s)
    {
        for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
        return s;
    }

    std::wstring TrimView(std::wstring s)
    {
        const auto b = s.find_first_not_of(L" \t\r\n");
        if (b == std::wstring::npos) return L"";
        const auto e = s.find_last_not_of(L" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    const wchar_t* AreaNameZh(int area)
    {
        switch (area)
        {
        case 0: return L"常用区";
        case 1: return L"次常用";
        case 2: return L"已隐藏";
        case 3: return L"偶尔用";
        default: return L"默认分区";
        }
    }

    const wchar_t* DisplayNameZh(int disp)
    {
        switch (disp)
        {
        case 0: return L"跟随全局";
        case 1: return L"仅图标";
        case 2: return L"显示预览";
        default: return L"默认显示";
        }
    }

    constexpr int Margin = 48;
    constexpr int TitleBar = 36;
    constexpr int RowH=86;
    int BadgeWidth(int w){return w>=245?88:52;}
    RECT BadgeRect(RECT r){
        const int bw=BadgeWidth(r.right-r.left);
        return RECT{r.right-bw-6,r.top+4,r.right-6,r.top+TitleBar-4};
    }
    constexpr int GridTop = 86;

    constexpr int StripH = 172;
    constexpr int StackOff = 8; // per-card stack offset
    constexpr int MaxStack = 2; // max peeking back cards
    constexpr int StarSize = 22;
    constexpr int DeskW = 214;
    constexpr int DeskH = 120;
    constexpr int DeskGap = 20;
    constexpr int GroupIcon = 26; // larger app icon per group

    void AddRound(GraphicsPath& path, int x, int y, int w, int h, int r)
    {
        if (w < 2 * r) r = w / 2;
        if (h < 2 * r) r = h / 2;
        path.Reset();
        path.AddArc(x, y, r, r, 180, 90);
        path.AddArc(x + w - r, y, r, r, 270, 90);
        path.AddArc(x + w - r, y + h - r, r, r, 0, 90);
        path.AddArc(x, y + h - r, r, r, 90, 90);
        path.CloseFigure();
    }
    void FillRound(Graphics& g, Brush& b, int x, int y, int w, int h, int r)
    {
        GraphicsPath p;
        AddRound(p, x, y, w, h, r);
        g.FillPath(&b, &p);
    }
    void StrokeRound(Graphics& g, Pen& pen, int x, int y, int w, int h, int r)
    {
        GraphicsPath p;
        AddRound(p, x, y, w, h, r);
        g.DrawPath(&pen, &p);
    }

    // Rounded top corners, square bottom (for tile title bars).
    void FillRoundTop(Graphics& g, Brush& b, int x, int y, int w, int h, int r)
    {
        if (w < 2 * r) r = w / 2;
        if (h < r) r = h;
        GraphicsPath p;
        p.AddArc(x, y, r, r, 180, 90);
        p.AddArc(x + w - r, y, r, r, 270, 90);
        p.AddLine(static_cast<REAL>(x + w), static_cast<REAL>(y + h), static_cast<REAL>(x), static_cast<REAL>(y + h));
        p.CloseFigure();
        g.FillPath(&b, &p);
    }

    // Square top, rounded bottom corners (for tile bodies under the title bar).
    void FillRoundBottom(Graphics& g, Brush& b, int x, int y, int w, int h, int r)
    {
        if (w < 2 * r) r = w / 2;
        if (h < r) r = h;
        GraphicsPath p;
        p.AddLine(static_cast<REAL>(x), static_cast<REAL>(y), static_cast<REAL>(x + w), static_cast<REAL>(y));
        p.AddArc(x + w - r, y + h - r, r, r, 0, 90);
        p.AddArc(x, y + h - r, r, r, 90, 90);
        p.CloseFigure();
        g.FillPath(&b, &p);
    }

    int NearestInDirection(const std::vector<RECT>& rects, int cur, int dx, int dy)
    {
        if (cur < 0 || cur >= static_cast<int>(rects.size()))
        {
            return cur;
        }
        const RECT c = rects[cur];
        const int ccx = (c.left + c.right) / 2, ccy = (c.top + c.bottom) / 2;
        int best = cur, bestScore = INT_MAX;
        for (int i = 0; i < static_cast<int>(rects.size()); ++i)
        {
            if (i == cur) continue;
            const RECT r = rects[i];
            const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
            if (dx > 0 && cx <= ccx) continue;
            if (dx < 0 && cx >= ccx) continue;
            if (dy > 0 && cy <= ccy) continue;
            if (dy < 0 && cy >= ccy) continue;
            const int primary = dx != 0 ? abs(cx - ccx) : abs(cy - ccy);
            const int secondary = dx != 0 ? abs(cy - ccy) : abs(cx - ccx);
            const int score = primary + secondary * 3;
            if (score < bestScore) { bestScore = score; best = i; }
        }
        return best;
    }
}

bool TaskView::Initialize(HINSTANCE hinstance)
{
    m_hinstance = hinstance;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProcStatic;
    wc.style=CS_DBLCLKS;
    wc.hInstance = hinstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = TaskViewClassName;
    RegisterClassExW(&wc);

    WNDCLASSEXW hwc{ sizeof(hwc) };
    hwc.lpfnWndProc = HoverPopupProcStatic;
    hwc.hInstance = hinstance;
    hwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    hwc.lpszClassName = HoverPopupClassName;
    RegisterClassExW(&hwc);

    WNDCLASSEXW bwc{ sizeof(bwc) };
    bwc.lpfnWndProc = BadgePopupProcStatic;
    bwc.hInstance = hinstance;
    bwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bwc.lpszClassName = BadgePopupClassName;
    RegisterClassExW(&bwc);

    // Keep the one-time Chinese font initialization out of the first Win+Tab.
    fontWarmup=std::async(std::launch::async,[]{
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        Bitmap pad(128,32,PixelFormat32bppRGB);
        Graphics g(&pad);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        FontFamily family(L"Microsoft YaHei UI");SolidBrush brush(Color(255,60,80,120));
        for(int style:{0,1}){
            Font font(&family,16,style,UnitPixel);
            g.DrawString(L"窗口一览 ☆ 1",-1,&font,PointF(0,0),&brush);
        }
    });
    int current=0; PrepareTiles(VirtualDesktops::Enumerate(current));
    CreateOverlayWindow();
    return m_hwnd != nullptr;
}

// A top-level window belongs to whichever virtual desktop it was created on, and
// can't be shown on another. Recreating it on each open guarantees it appears on
// the desktop the user is currently viewing (so Win+Tab works on every desktop).
void TaskView::CreateOverlayWindow()
{
    ClearHoverPreview();
    CloseBadgePopover();
    if (hoverPopupHwnd)
    {
        DestroyWindow(hoverPopupHwnd);
        hoverPopupHwnd = nullptr;
    }
    if (badgePopupHwnd)
    {
        DestroyWindow(badgePopupHwnd);
        badgePopupHwnd = nullptr;
    }
    DestroySearchControl();
    if (m_hwnd)
    {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    m_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TaskViewClassName, L"", WS_POPUP|WS_CLIPCHILDREN,
                             0, 0, 100, 100, nullptr, nullptr, m_hinstance, this);
    if (m_hwnd)
    {
        CreateSearchControl();
    }
}

// Decode each wallpaper once, off the UI thread. Retain only the small preview.
void TaskView::PrepareTiles(const std::vector<DesktopInfo>& desks)
{
    if(loading.valid()){
        if(loading.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        try{tiles=loading.get();}catch(...){return;}
    }
    std::vector<std::wstring> paths;
    for(auto& d:desks)if(!d.wallpaperPath.empty()&&!tiles.count(d.wallpaperPath))paths.push_back(d.wallpaperPath);
    if(paths.empty())return;
    loading=std::async(std::launch::async,[paths](){
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        Tiles out;
        for(auto& path:paths){
            if(out.count(path))continue;
            auto& preview=out[path];
            Image img(path.c_str());
            if(img.GetLastStatus()!=Ok||!img.GetWidth()||!img.GetHeight())continue;
            auto tile=std::make_shared<Bitmap>(DeskW,DeskH,PixelFormat32bppPARGB);
            Graphics draw(tile.get());
            double scale=std::max(double(DeskW)/img.GetWidth(),double(DeskH)/img.GetHeight());
            int w=int(img.GetWidth()*scale),h=int(img.GetHeight()*scale);
            draw.DrawImage(&img,(DeskW-w)/2,(DeskH-h)/2,w,h);
            preview=tile;
        }
        return out;
    });
}

LRESULT CALLBACK TaskView::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* self = (msg == WM_NCCREATE)
                     ? reinterpret_cast<TaskView*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams)
                     : reinterpret_cast<TaskView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE)
    {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->WndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

void TaskView::Toggle()
{
    if(editing)return;
    m_visible ? Close() : Open();
}

void TaskView::Open()
{
    sourceWindow=GetForegroundWindow();
    HWND root=GetAncestor(sourceWindow,GA_ROOTOWNER);
    if(root)sourceWindow=root;
    DWORD pid=0;GetWindowThreadProcessId(sourceWindow,&pid);Remember(sourceWindow,pid);
    KillTimer(m_hwnd,3);
    CreateOverlayWindow();
    if (!m_hwnd)
    {
        return;
    }

    if(logoJob.valid()||!pendingLogos.empty())SetTimer(m_hwnd,4,24,nullptr);
    HMONITOR mon = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    m_monitor = mi.rcMonitor;

    BuildModel();
    // Note: an empty current desktop still opens (showing the desktop strip), so
    // Win+Tab works even on a desktop with no windows.

    m_expandedGroup = -1;
    m_selCell = 0;
    if(m_cells.size()>1&&m_groups[0].windows[targets[0]].hwnd==sourceWindow)m_selCell=1;
    m_selSub = 0;
    m_hotCell = m_hotSub = m_hotStar = m_hotDesktop = -1;
    hotRecent = -1;
    searchQuery.clear();
    searchHits.clear();
    searchSel = 0;
    searchHot = -1;
    searchIncludeHidden = false;
    searchExplicitFocus = false;
    imeComposing = false;
    trackingMouse = false;
    hoverCandidate = nullptr;
    badgeHoverCell = -1;
    if (searchEdit) SetWindowTextW(searchEdit, L"");

    const int mw = m_monitor.right - m_monitor.left;
    const int mh = m_monitor.bottom - m_monitor.top;
    m_gridBottom = mh - StripH - 8;

    SetWindowPos(m_hwnd, HWND_TOPMOST, m_monitor.left, m_monitor.top, mw, mh, SWP_NOACTIVATE);
    LayoutGroups();
    ValidateLayout();
    UpdateThumbnails();
    // Ignore transient focus messages while Windows is activating the overlay.
    ShowWindow(m_hwnd,SW_SHOWNOACTIVATE);
    if(GetForegroundWindow()!=m_hwnd&&!SetForegroundWindow(m_hwnd)){
        DWORD fg=GetWindowThreadProcessId(GetForegroundWindow(),nullptr);
        DWORD me=GetCurrentThreadId();
        bool attached=fg&&fg!=me&&AttachThreadInput(me,fg,TRUE);
        SetForegroundWindow(m_hwnd);
        SetFocus(searchEdit ? searchEdit : m_hwnd);
        if(attached)AttachThreadInput(me,fg,FALSE);
    }
    SetFocus(searchEdit ? searchEdit : m_hwnd);
    m_visible=true;
    InvalidateRect(m_hwnd,nullptr,FALSE);
    UpdateWindow(m_hwnd);
    if(m_visible)SetTimer(m_hwnd,2,55,nullptr);
}

void TaskView::Close()
{
    if (!m_visible) return;
    m_visible = false;
    KillTimer(m_hwnd,CloseTimer);pressedX={};hoverX={};pendingClose.clear();refreshAfterClose=false;
    split=-1;ignoreUp=false;
    ClearHoverPreview();
    CloseBadgePopover();
    if (m_hwnd)
    {
        KillTimer(m_hwnd, kTimerHover);
        KillTimer(m_hwnd, kTimerBadgeOpen);
        KillTimer(m_hwnd, kTimerBadgeClose);
    }
    trackingMouse = false;
    imeComposing = false;
    searchExplicitFocus = false;
    searchQuery.clear();
    searchHits.clear();
    searchSel = 0;
    searchHot = -1;
    recentItems.clear();
    hotRecent = -1;
    if (searchEdit) SetWindowTextW(searchEdit, L"");
    ShowWindow(m_hwnd,SW_HIDE);
    KillTimer(m_hwnd,2);
    EndDrag(); m_dragging=m_mouseDown=false;
    if(GetCapture()==m_hwnd)ReleaseCapture();
    UnregisterThumbnails();
    expandedView.release();
    expires=GetTickCount64()+20000;
    SetTimer(m_hwnd,3,20000,nullptr);
    snapshot.clear();
    m_groups.clear();
    m_cells.clear();
    m_thumbs.clear();
    m_desktops.clear();
    m_subRects.clear();
    m_expandedGroup = -1;
}

void TaskView::BuildModel()
{
    // Desktops first, so we can filter windows by desktop membership.
    int current = 0;
    auto desks = VirtualDesktops::Enumerate(current);
    m_currentDesktop = current;

    // Show only windows on the CURRENT virtual desktop, like the native Task
    // View. A window on another desktop is shell-cloaked (DWM_CLOAKED_SHELL), as
    // is suspended-UWP / hidden system UI; an app-cloaked but on-screen window
    // (e.g. a background browser window) is not, so it stays.
    auto windows = WindowEnumerator::Enumerate();
    {
        std::vector<WindowInfo> kept;
        kept.reserve(windows.size());
        for (auto& win : windows)
        {
            int cloaked = 0;
            DwmGetWindowAttribute(win.hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if ((cloaked & DWM_CLOAKED_SHELL) == 0)
            {
                kept.push_back(std::move(win));
            }
        }
        windows = std::move(kept);
    }

    if(!loaded) {
        auto path=Settings::FilePath();
        bool fresh=GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES;
        state.LoadFromIni(path); loaded=true;
        iconsOnly=GetPrivateProfileIntW(L"View",L"Icons",0,path.c_str())!=0;
        hoverPreview=GetPrivateProfileIntW(L"View",L"HoverPreview",1,path.c_str())!=0;
        perMille[0]=std::clamp(int(GetPrivateProfileIntW(L"View",L"Left",166,path.c_str())),80,370);
        perMille[1]=std::clamp(int(GetPrivateProfileIntW(L"View",L"Right",205,path.c_str())),80,370);
        if(fresh){
            for(auto& win:windows) if(win.title==L"选取应用"||win.title==L"千问输入法设置"||win.title==L"内存悬浮球")
                state.SetWindowStowed(win.hwnd,true);
        }
    }
    snapshot=AppGrouping::ResolveWindows(std::move(windows));
    SortSnapshot();
    PrepareTiles(desks);
    // Desktops + wallpaper previews.
    m_desktops.clear();
    for (int i = 0; i < static_cast<int>(desks.size()); ++i)
    {
        DesktopTile t{};
        t.id = desks[i].id;
        t.name = desks[i].name;
        t.isCurrent = desks[i].isCurrent;
        t.index = i;
        auto it=tiles.find(desks[i].wallpaperPath);
        if(it!=tiles.end())t.wallpaper=it->second;
        m_desktops.push_back(std::move(t));
    }
    DesktopTile newTile{};
    newTile.name = L"新建桌面";
    newTile.isNew = true;
    newTile.index = static_cast<int>(desks.size());
    m_desktops.push_back(std::move(newTile));
}

void TaskView::SortSnapshot(){
    std::map<HWND,int> order;
    for(int i=0;i<int(snapshot.size());++i)order[snapshot[i].hwnd]=i;
    state.PruneDeadWindows();
    for(auto& win:snapshot){
        auto it=recent.find(win.hwnd);
        if(it!=recent.end()&&it->second.pid==win.processId)win.firstActivation=it->second.first;
    }
    auto model=state.BuildViewModel(snapshot,Settings::StableOrder());
    if(state.HasNewBinding()||GetFileAttributesW(Settings::FilePath().c_str())==INVALID_FILE_ATTRIBUTES)
        state.SaveToIni(Settings::FilePath());
    m_groups=std::move(model.mainGroups);
    shelf=-1;
    std::vector<WindowInfo> side[2];
    AppGroup hidden;hidden.key=L"hidden";hidden.name=L"已隐藏";
    for(auto& win:model.stowedWindows){
        if(int sideId=state.Options(win.hwnd).side)side[sideId==3?0:1].push_back(std::move(win));
        else hidden.windows.push_back(std::move(win));
    }
    int mainCount=int(m_groups.size());
    if(!hidden.windows.empty()){shelf=mainCount;m_groups.push_back(std::move(hidden));}
    sideStart=int(m_groups.size());
    for(int k=0;k<2;k++){
    panels[k].start=int(m_groups.size());
    for(auto& win:side[k]){
        AppGroup g;g.key=L"side:"+std::to_wstring(UINT_PTR(win.hwnd));
        g.name=state.WindowCustomGroupName(win.hwnd);
        if(g.name.empty())g.name=win.appName;
        g.isPinned=state.IsWindowPinned(win.hwnd);
        g.windows.push_back(std::move(win));
        m_groups.push_back(std::move(g));
    }
    panels[k].end=int(m_groups.size());
    }
    OrderCards(order);
    BuildShortcuts(order);
    // Disambiguate identical, unnamed windows consistently across all views.
    // Manual aliases stay untouched. Nothing derived here is saved to disk.
    std::map<std::wstring,std::vector<WindowInfo*>> twins;
    for(int i=0;i<int(m_groups.size());++i){
        if(i==shelf)continue;
        for(auto& w:m_groups[i].windows)if(!w.title.empty()&&state.Options(w.hwnd).alias.empty())
            twins[w.appKey+L"\n"+w.title].push_back(&w);
    }
    for(auto& pair:twins){
        auto& ws=pair.second;if(ws.size()<2)continue;
        std::sort(ws.begin(),ws.end(),[&](auto a,auto b){
            auto x=state.Options(a->hwnd).firstSeenOrder,y=state.Options(b->hwnd).firstSeenOrder;
            return x==y?UINT_PTR(a->hwnd)<UINT_PTR(b->hwnd):x<y;
        });
        for(size_t k=0;k<ws.size();k++)ws[k]->title+=L"  ·  "+std::to_wstring(k+1);
    }
    for(auto& g:m_groups)if(g.isPinned&&!g.windows.empty()&&!state.IsWindowStowed(g.windows[0].hwnd)&&!g.windows[0].title.empty())g.name=g.windows[0].title;
    BuildRecentStrip(order);
    m_cells.clear();
    m_thumbs.clear();
    for (int gi = 0; gi < static_cast<int>(m_groups.size()); ++gi)
    {
        if(gi<mainCount) m_cells.push_back(Cell{ gi, {} });
        for (int wi = 0; wi < static_cast<int>(m_groups[gi].windows.size()); ++wi)
        {
            m_thumbs.push_back(Thumb{ m_groups[gi].windows[wi].hwnd, gi, wi, nullptr });
        }
    }
    if (!searchQuery.empty()) RebuildSearchHits();

}

std::vector<RECT> TaskView::FluidGrid(int count, RECT area, int titleBar) const
{
    std::vector<RECT> rects;
    if (count <= 0) return rects;
    const int aw = area.right - area.left;
    const int ah = area.bottom - area.top;
    const int gap = 18;
    const double aspect = 0.56; // body height relative to width

    int bestCols = 1;
    double bestArea = -1.0;
    for (int cols = 1; cols <= count; ++cols)
    {
        const int rows = (count + cols - 1) / cols;
        double cellW = static_cast<double>(aw - (cols + 1) * gap) / cols;
        if (cellW < 70) continue;
        double cellH = cellW * aspect + titleBar;
        const double needed = rows * cellH + (rows + 1) * gap;
        double scale = 1.0;
        if (needed > ah)
        {
            scale = static_cast<double>(ah - (rows + 1) * gap) / (rows * cellH);
            if (scale <= 0.05) continue;
        }
        const double a = (cellW * scale) * (cellH * scale);
        if (a > bestArea) { bestArea = a; bestCols = cols; }
    }

    const int cols = bestCols;
    const int rows = (count + cols - 1) / cols;
    double cellW = static_cast<double>(aw - (cols + 1) * gap) / cols;
    double cellH = cellW * aspect + titleBar;
    const double needed = rows * cellH + (rows + 1) * gap;
    const double scale = needed > ah ? static_cast<double>(ah - (rows + 1) * gap) / (rows * cellH) : 1.0;
    cellW *= scale;
    cellH *= scale;
    const int cw = static_cast<int>(cellW);
    const int ch = static_cast<int>(cellH);

    const int totalH = rows * ch + (rows + 1) * gap;
    const int startY = area.top + (ah - totalH) / 2 + gap;
    for (int r = 0; r < rows; ++r)
    {
        const int itemsThisRow = std::min(cols, count - r * cols);
        const int rowW = itemsThisRow * cw + (itemsThisRow - 1) * gap;
        const int startX = area.left + (aw - rowW) / 2;
        for (int c = 0; c < itemsThisRow; ++c)
        {
            const int x = startX + c * (cw + gap);
            const int y = startY + r * (ch + gap);
            rects.push_back(RECT{ x, y, x + cw, y + ch });
        }
    }
    return rects;
}

double TaskView::AspectOf(HWND hwnd)
{
    RECT wr{};
    int ww = 0, wh = 0;
    if (IsIconic(hwnd))
    {
        WINDOWPLACEMENT wp{ sizeof(wp) };
        if (GetWindowPlacement(hwnd, &wp))
        {
            ww = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
            wh = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
        }
    }
    else if (GetWindowRect(hwnd, &wr))
    {
        ww = wr.right - wr.left;
        wh = wr.bottom - wr.top;
    }
    double a = (ww > 0 && wh > 0) ? static_cast<double>(ww) / wh : 1.6;
    return std::max(0.55, std::min(2.6, a)); // clamp so extreme windows stay sane
}

// Justified row layout: pick the largest uniform row height (body) such that the
// whole set fits in `area`, packing tiles whose width follows their aspect.
std::vector<RECT> TaskView::JustifiedLayout(const std::vector<double>& aspects, RECT area, int titleBar) const
{
    const int n = static_cast<int>(aspects.size());
    std::vector<RECT> rects(n);
    if (n == 0)
    {
        return rects;
    }
    const int aw = area.right - area.left;
    const int ah = area.bottom - area.top;
    const int gap = 18;
    // Cap how large a thumbnail can get (like the native Task View), so a desktop
    // with only one or two windows shows them at a sensible size, not full-screen.
    const double maxBodyH = ah * 0.36;

    // For a target body height bh, build rows (each scaled to fill width) and
    // return the total stacked height.
    auto buildRows = [&](double bh, std::vector<std::vector<int>>& rows, std::vector<double>& rowH) {
        rows.clear();
        rowH.clear();
        std::vector<int> cur;
        for (int i = 0; i < n; ++i)
        {
            double sum = 0;
            for (int idx : cur) sum += bh * aspects[idx];
            const double w = bh * aspects[i];
            const double withNew = cur.empty() ? w : sum + gap + w;
            if (!cur.empty() && withNew > aw)
            {
                const double s = (aw - static_cast<int>(cur.size() - 1) * gap) / sum;
                rows.push_back(cur);
                rowH.push_back(std::min(bh * s, maxBodyH) + titleBar);
                cur.clear();
            }
            cur.push_back(i);
        }
        if (!cur.empty())
        {
            double sum = 0;
            for (int idx : cur) sum += bh * aspects[idx];
            double s = (aw - static_cast<int>(cur.size() - 1) * gap) / sum;
            if (s > 1.0) s = 1.0; // don't blow up a short final row
            rows.push_back(cur);
            rowH.push_back(std::min(bh * s, maxBodyH) + titleBar);
        }
        double total = gap * (static_cast<int>(rows.size()) - 1);
        for (double r : rowH) total += r;
        return total;
    };

    double lo = 24, hi = ah;
    for (int it = 0; it < 40; ++it)
    {
        const double mid = (lo + hi) / 2;
        std::vector<std::vector<int>> rows;
        std::vector<double> rowH;
        (buildRows(mid, rows, rowH) <= ah) ? lo = mid : hi = mid;
    }

    std::vector<std::vector<int>> rows;
    std::vector<double> rowH;
    const double totalH = buildRows(lo, rows, rowH);
    int y = area.top + std::max(0, static_cast<int>((ah - totalH) / 2));
    for (size_t r = 0; r < rows.size(); ++r)
    {
        const double bodyH = rowH[r] - titleBar;
        double sumW = 0;
        for (int idx : rows[r]) sumW += bodyH * aspects[idx];
        const double rowWidth = sumW + gap * (static_cast<int>(rows[r].size()) - 1);
        int x = area.left + std::max(0, static_cast<int>((aw - rowWidth) / 2));
        for (int idx : rows[r])
        {
            const int wt = static_cast<int>(bodyH * aspects[idx]);
            rects[idx] = RECT{ x, y, x + wt, y + static_cast<int>(rowH[r]) };
            x += wt + gap;
        }
        y += static_cast<int>(rowH[r]) + gap;
    }
    return rects;
}

std::vector<RECT> TaskView::CompactIconLayout(int count, RECT area) const
{
    std::vector<RECT> rects;
    if (count <= 0) return rects;
    const int aw = area.right - area.left;
    const int ah = area.bottom - area.top;
    if (aw <= 0 || ah <= 0) return rects;

    const int gap = 12;
    const double maxW = 224.0;
    const double maxH = 124.0;
    const double aspect = 0.56; // totalH / totalW target for compact icon tile

    int bestCols = 1;
    double bestScore = -1.0;
    for (int cols = 1; cols <= count; ++cols)
    {
        const int rows = (count + cols - 1) / cols;
        double cw = static_cast<double>(aw - (cols - 1) * gap) / cols;
        if (cw > maxW) cw = maxW;
        if (cw < 110.0 && count <= 30) continue;
        double ch = std::min(maxH, std::max(72.0, cw * aspect));
        const double totalH = rows * ch + (rows - 1) * gap;
        double scale = 1.0;
        if (totalH > ah)
        {
            scale = static_cast<double>(ah - (rows - 1) * gap) / (rows * ch);
            if (scale <= 0.1) continue;
        }
        const double finalW = cw * scale;
        const double finalH = ch * scale;
        const double score = finalW * finalH;
        if (score > bestScore + 1.0)
        {
            bestScore = score;
            bestCols = cols;
        }
    }

    const int cols = bestCols;
    const int rows = (count + cols - 1) / cols;
    double cw = std::min(maxW, static_cast<double>(aw - (cols - 1) * gap) / cols);
    double ch = std::min(maxH, std::max(72.0, cw * aspect));
    const double neededH = rows * ch + (rows - 1) * gap;
    const double scale = neededH > ah ? std::max(0.1, static_cast<double>(ah - (rows - 1) * gap) / (rows * ch)) : 1.0;
    const int cellW = std::max(84, static_cast<int>(cw * scale));
    const int cellH = std::max(60, static_cast<int>(ch * scale));

    const int totalH = rows * cellH + (rows - 1) * gap;
    const int startY = area.top + std::max(0, (ah - totalH) / 2);
    rects.reserve(count);
    for (int r = 0; r < rows; ++r)
    {
        const int itemsThisRow = std::min(cols, count - r * cols);
        const int rowW = itemsThisRow * cellW + (itemsThisRow - 1) * gap;
        const int startX = area.left + std::max(0, (aw - rowW) / 2);
        for (int c = 0; c < itemsThisRow; ++c)
        {
            const int x = startX + c * (cellW + gap);
            const int y = startY + r * (cellH + gap);
            rects.push_back(RECT{ x, y, x + cellW, y + cellH });
        }
    }
    return rects;
}

void TaskView::LayoutGroups()
{
    const int mw = m_monitor.right - m_monitor.left;
    LayoutTopBar();
    PositionSearchControl();


    const int topY = GridTopDynamic();
    const int rh = RowHeight();
    maxRows=std::max(1,(m_gridBottom-topY-108)/rh);
    int lower=std::min(220,mw/5),upper=std::max(lower,mw*37/100);
    int left=std::clamp(mw*perMille[0]/1000,lower,upper);
    int right=std::clamp(mw*perMille[1]/1000,lower,std::max(lower,std::min(upper,mw-std::min(400,mw/3)-left-108)));
    if(left+right>mw-std::min(400,mw/3)-108)left=std::max(lower,mw-std::min(400,mw/3)-right-108);
    panels[0].rect={26,topY,26+left,m_gridBottom};
    panels[1].rect={mw-26-right,topY,mw-26,m_gridBottom};
    for(auto& panel:panels)panel.scroll=std::clamp(panel.scroll,0,std::max(0,panel.end-panel.start-maxRows));
    hotRow=-1;
    LayoutRecentStrip();
    RECT area{ panels[0].rect.right+28, topY+30, panels[1].rect.left-28, CenterBottom() };
    std::vector<RECT> rects;
    if (iconsOnly)
    {
        rects = CompactIconLayout(static_cast<int>(m_cells.size()), area);
    }
    else
    {
        std::vector<double> aspects;
        aspects.reserve(m_cells.size());
        for (const auto& c : m_cells)
        {
            aspects.push_back(AspectOf(m_groups[c.group].windows[targets[c.group]].hwnd));
        }
        rects = JustifiedLayout(aspects, area, TitleBar);
    }
    for (size_t i = 0; i < m_cells.size() && i < rects.size(); ++i)
    {
        m_cells[i].rect = rects[i];
    }

    searchPanelRect = { panels[0].rect.right + 20, topY, panels[1].rect.left - 20, CenterBottom() };
    if (!searchQuery.empty()) LayoutSearchHits();

    // Desktop strip.
    const int stripTop = (m_monitor.bottom - m_monitor.top) - StripH;
    const int total = static_cast<int>(m_desktops.size());
    const int stripWidth = total * DeskW + (total - 1) * DeskGap;
    int dx = std::max(Margin, (mw - stripWidth) / 2);
    const int dy = stripTop + (StripH - (DeskH + 26)) / 2;
    for (auto& d : m_desktops)
    {
        d.rect = { dx, dy, dx + DeskW, dy + DeskH };
        dx += DeskW + DeskGap;
    }
}

void TaskView::LayoutExpanded()
{
    const int mw = m_monitor.right - m_monitor.left;
    LayoutTopBar();
    PositionSearchControl();
    RECT grid{ Margin, GridTop, mw - Margin, m_gridBottom };
    const int insetX = (grid.right - grid.left) / 10;
    const int insetY = (grid.bottom - grid.top) / 12;
    m_expandArea = { grid.left + insetX, grid.top + insetY, grid.right - insetX, grid.bottom - insetY };
    if (m_expandedGroup >= 0 && iconsOnly)
    {
        m_subRects = CompactIconLayout(static_cast<int>(m_groups[m_expandedGroup].windows.size()), m_expandArea);
        return;
    }
    std::vector<double> aspects;
    if (m_expandedGroup >= 0)
    {
        for (const auto& win : m_groups[m_expandedGroup].windows)
        {
            aspects.push_back(AspectOf(win.hwnd));
        }
    }
    m_subRects = JustifiedLayout(aspects, m_expandArea, TitleBar);
}

RECT TaskView::CellBody(const RECT& front) const
{
    return { front.left + 4, front.top + TitleBar, front.right - 4, front.bottom - 4 };
}

void TaskView::UpdateThumbnails()
{
    for (auto& t : m_thumbs)
    {
        if (m_dragging && m_dragHwnd && t.hwnd!=m_dragHwnd) continue;
        RECT dest{};
        bool visible = false;
        if (m_expandedGroup < 0)
        {
            // Group view: only each group's front (most-recent) window shows.
            if (SideCard(t.group)&&InViewport(t.group)){
                dest=RowPreview(t.group);visible=true;
            }
            else if (searchQuery.empty() && t.group < static_cast<int>(m_cells.size()) && t.indexInGroup == targets[t.group])
            {
                const RECT cell = m_cells[t.group].rect;
                const int depth = std::min(static_cast<int>(m_groups[t.group].windows.size()) - 1, MaxStack);
                const RECT front{ cell.left, cell.top + depth * StackOff, cell.right - depth * StackOff, cell.bottom };
                dest = CellBody(front);
                visible = true;
            }
        }
        else if (searchQuery.empty() && t.group == m_expandedGroup && t.indexInGroup < static_cast<int>(m_subRects.size()))
        {
            dest = CellBody(m_subRects[t.indexInGroup]);
            visible = true;
        }

        // While dragging, the dragged window's thumbnail floats with the cursor.
        if (m_dragging && m_dragHwnd && t.hwnd == m_dragHwnd)
        {
            dest = DragFloatRect();
            visible = true;
        }

        if(visible&&IsLogo(t.hwnd))visible=false;
        // Folded group members and the shelf need no live thumbnail until expanded.
        if(!visible&&!t.thumb)continue;
        if(visible&&!t.thumb&&FAILED(DwmRegisterThumbnail(m_hwnd,t.hwnd,&t.thumb))){
            t.thumb=nullptr;
            continue;
        }
        // DWM stretches the source to fill rcDestination, which squishes windows
        // whose aspect doesn't exactly match the tile. Fit the real source size
        // (aspect-preserving, centered) so thumbnails are never distorted.
        if (visible)
        {
            SIZE& src=t.source;
            const int bw = dest.right - dest.left, bh = dest.bottom - dest.top;
            if (bw > 0 && bh > 0 && (src.cx>0||SUCCEEDED(DwmQueryThumbnailSourceSize(t.thumb, &src))) && src.cx > 0 && src.cy > 0)
            {
                const double srcAspect = static_cast<double>(src.cx) / src.cy;
                const double boxAspect = static_cast<double>(bw) / bh;
                int fw = bw, fh = bh;
                if (srcAspect > boxAspect)
                {
                    fh = static_cast<int>(bw / srcAspect + 0.5);
                }
                else
                {
                    fw = static_cast<int>(bh * srcAspect + 0.5);
                }
                const int cx = dest.left + (bw - fw) / 2;
                const int cy = dest.top + (bh - fh) / 2;
                dest = { cx, cy, cx + fw, cy + fh };
            }
        }

        if(t.shown==visible&&(!visible||EqualRect(&dest,&t.last))) continue;
        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        props.fSourceClientAreaOnly = FALSE;
        props.opacity = 255;
        props.fVisible = visible ? TRUE : FALSE;
        props.rcDestination = dest;
        if(SUCCEEDED(DwmUpdateThumbnailProperties(t.thumb, &props))){
            t.shown=visible;t.last=dest;
        }
    }
}

void TaskView::UnregisterThumbnails()
{
    for (auto& t : m_thumbs)
    {
        if (t.thumb)
        {
            DwmUnregisterThumbnail(t.thumb);
            t.thumb = nullptr;
        }
    }
    for (HTHUMBNAIL h : m_deskThumbs)
    {
        DwmUnregisterThumbnail(h);
    }
    m_deskThumbs.clear();
}

// Composite a live mini-preview of each desktop's open windows into its strip
// tile, on top of the wallpaper, mirroring how the native Task View renders
// desktop previews. Each window gets its own DWM thumbnail scaled to the tile.
void TaskView::BuildDesktopThumbnails()
{
    const int mw = m_monitor.right - m_monitor.left;
    const int mh = m_monitor.bottom - m_monitor.top;
    if (mw <= 0 || mh <= 0)
    {
        return;
    }
    const double scaleX = static_cast<double>(DeskW) / mw;
    const double scaleY = static_cast<double>(DeskH) / mh;

    IVirtualDesktopManager* vdm = nullptr;
    CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&vdm));

    // Bottom-to-top z-order so the topmost window registers last and draws on top.
    auto windows = WindowEnumerator::Enumerate();
    std::reverse(windows.begin(), windows.end());

    for (const auto& win : windows)
    {
        if (IsIconic(win.hwnd)||IsLogo(win.hwnd)||state.IsWindowStowed(win.hwnd))
        {
            continue;
        }

        // Find the desktop tile this window belongs to.
        int deskIndex = -1;
        if (vdm)
        {
            GUID gid{};
            if (SUCCEEDED(vdm->GetWindowDesktopId(win.hwnd, &gid)))
            {
                for (int d = 0; d < static_cast<int>(m_desktops.size()); ++d)
                {
                    if (!m_desktops[d].isNew && IsEqualGUID(m_desktops[d].id, gid))
                    {
                        deskIndex = d;
                        break;
                    }
                }
            }
        }
        if (deskIndex < 0)
        {
            // Fall back to the current desktop when the id can't be resolved.
            deskIndex = m_currentDesktop;
        }
        if (deskIndex < 0 || deskIndex >= static_cast<int>(m_desktops.size()))
        {
            continue;
        }

        RECT wr{};
        if (!GetWindowRect(win.hwnd, &wr))
        {
            continue;
        }
        const RECT tile = m_desktops[deskIndex].rect;
        RECT dest{};
        dest.left = tile.left + static_cast<int>((wr.left - m_monitor.left) * scaleX);
        dest.top = tile.top + static_cast<int>((wr.top - m_monitor.top) * scaleY);
        dest.right = tile.left + static_cast<int>((wr.right - m_monitor.left) * scaleX);
        dest.bottom = tile.top + static_cast<int>((wr.bottom - m_monitor.top) * scaleY);

        // Clamp to the tile so previews never bleed into neighbours.
        dest.left = std::max(dest.left, tile.left);
        dest.top = std::max(dest.top, tile.top);
        dest.right = std::min(dest.right, tile.right);
        dest.bottom = std::min(dest.bottom, tile.bottom);
        if (dest.right - dest.left < 4 || dest.bottom - dest.top < 4)
        {
            continue;
        }

        HTHUMBNAIL th = nullptr;
        if (SUCCEEDED(DwmRegisterThumbnail(m_hwnd, win.hwnd, &th)) && th)
        {
            DWM_THUMBNAIL_PROPERTIES props{};
            props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
            props.fSourceClientAreaOnly = FALSE;
            props.opacity = 255;
            props.fVisible = TRUE;
            props.rcDestination = dest;
            DwmUpdateThumbnailProperties(th, &props);
            m_deskThumbs.push_back(th);
        }
    }

    if (vdm)
    {
        vdm->Release();
    }
}

// Only cache the chrome, never DWM window contents. Include every value
// used to paint a card, so stale captions cannot survive an app change.
void TaskView::ValidateLayout(){
    hoverX={};
    std::wstring layout;
    auto num=[&](UINT_PTR n){layout+=std::to_wstring(n);layout+=L'/';};
    auto label=[&](const std::wstring& text){num(text.size());layout+=text;};
    for(auto& c:m_cells){
        auto& group=m_groups[c.group];
        num(c.rect.left);num(c.rect.top);num(c.rect.right);num(c.rect.bottom);
        num(group.windows.size());num(group.isPinned);num(group.isCustomGroup);
        label(DisplayLabel(group));num(UINT_PTR(group.icon));num(UINT_PTR(group.windows[targets[c.group]].hwnd));num(IsLogo(group.windows[targets[c.group]].hwnd));
        if(group.windows.size()==1)label(group.windows.front().title);
    }
    num(shelf<0?0:m_groups[shelf].windows.size());
    num(iconsOnly);num(hoverPreview);num(searchIncludeHidden);label(searchQuery);num(searchSel);
    num(recentItems.size());
    for(const auto& ri:recentItems){num(UINT_PTR(ri.hwnd));label(ri.label);label(ri.zoneTag);}
    num(perMille[0]);num(perMille[1]);num(panels[0].scroll);num(panels[1].scroll);num(panels[0].end);
    for(int i=sideStart;i<int(m_groups.size());++i){
        auto& g=m_groups[i];num(UINT_PTR(g.windows[0].hwnd));label(g.name);num(g.windows.size());num(UINT_PTR(g.icon));
        label(g.windows[targets[i]].title);label(DisplayLabel(g));num(IsLogo(g.windows[0].hwnd));num(g.isPinned);
    }
    for(auto& d:m_desktops){label(d.name);num(d.isCurrent);num(UINT_PTR(d.wallpaper.get()));}
    if(layout!=previousLayout||GetTickCount64()>=expires)overview.key=-2;
    previousLayout=std::move(layout);
    previousFocus={};previousDesk={};lastDesktop=-1;
}

void TaskView::ResetScenes(){
    overview.release();expandedView.release();previousFocus={};previousDesk={};lastDesktop=-1;
}

RECT TaskView::FocusRect() const {
    if(m_expandedGroup>=0) return m_selSub>=0&&m_selSub<int(m_subRects.size())?m_subRects[m_selSub]:RECT{};
    if(m_selCell<0||m_selCell>=int(m_cells.size()))return {};
    RECT r=m_cells[m_selCell].rect;
    int shift=std::min(int(m_groups[m_selCell].windows.size())-1,MaxStack)*StackOff;
    r.top+=shift;r.right-=shift;return r;
}

void TaskView::RedrawFocus(){
    auto edges=[&](RECT r){
        if(IsRectEmpty(&r))return;
        RECT bands[]={{r.left-4,r.top-4,r.right+4,r.top+11},{r.left-4,r.bottom-11,r.right+4,r.bottom+4},
            {r.left-4,r.top,r.left+11,r.bottom},{r.right-11,r.top,r.right+4,r.bottom}};
        for(auto b:bands)InvalidateRect(m_hwnd,&b,FALSE);
    };
    RECT next=FocusRect();
    if(!EqualRect(&previousFocus,&next)){edges(previousFocus);edges(next);}
    if(lastDesktop!=m_hotDesktop){
        if(!IsRectEmpty(&previousDesk))InvalidateRect(m_hwnd,&previousDesk,FALSE);
        if(m_hotDesktop>=0&&m_hotDesktop<int(m_desktops.size())){
            RECT r=m_desktops[m_hotDesktop].rect;InflateRect(&r,4,4);InvalidateRect(m_hwnd,&r,FALSE);
        }
    }
}

void TaskView::Render(HDC target,const RECT& dirty)
{
    RECT rc{};GetClientRect(m_hwnd,&rc);
    int w=rc.right,h=rc.bottom;
    if(w<=0||h<=0||!m_visible||IsRectEmpty(&dirty))return;
    auto& layer=m_expandedGroup<0?overview:expandedView;
    if(!layer.dc||layer.w!=w||layer.h!=h){
        layer.release();layer.dc=CreateCompatibleDC(target);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth=w;bi.bmiHeader.biHeight=-h;
        bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bi.bmiHeader.biCompression=BI_RGB;
        void* bits=nullptr;
        layer.bmp=CreateDIBSection(target,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
        if(!layer.dc||!layer.bmp){layer.release();return;}
        layer.old=static_cast<HBITMAP>(SelectObject(layer.dc,layer.bmp));layer.w=w;layer.h=h;
    }
    if(layer.key!=m_expandedGroup){
        PaintScene(layer.dc,w,h);layer.key=m_expandedGroup;
    }
    // BeginPaint's clipping region confines the copy to just the changed bands.
    BitBlt(target,dirty.left,dirty.top,dirty.right-dirty.left,dirty.bottom-dirty.top,layer.dc,dirty.left,dirty.top,SRCCOPY);
    if(dragLogo){auto mark=dragMark();DrawIconEx(target,mark.left+2,mark.top+2,dragLogo,48,48,0,nullptr,DI_NORMAL);}
    Graphics g(target);g.SetSmoothingMode(SmoothingModeAntiAlias);
    Pen border(Color(255,26,112,217),3.0f);
    RECT r=searchQuery.empty()?FocusRect():RECT{};previousFocus=r;
    if(!IsRectEmpty(&r))StrokeRound(g,border,r.left,r.top,r.right-r.left,r.bottom-r.top,9);
    if(hotRow>=0&&m_expandedGroup<0){
        RECT rr=RowRect(hotRow);
        Pen edge(Color(255,63,132,214),1.6f);
        StrokeRound(g,edge,rr.left,rr.top,rr.right-rr.left,rr.bottom-rr.top,9);
    }
    if(hotRecent>=0&&hotRecent<int(recentItems.size())&&m_expandedGroup<0){
        RECT rr=recentItems[hotRecent].rect;
        Pen edge(Color(255,33,115,212),1.8f);
        StrokeRound(g,edge,rr.left,rr.top,rr.right-rr.left,rr.bottom-rr.top,10);
    }
    if(hoverX.hwnd)DrawClose(target,hoverX.rect,true);
    if(split>=0){
        Pen guidePen(Color(255,25,117,219),3.f);
        g.DrawLine(&guidePen,guide,GridTopDynamic(),guide,m_gridBottom);
    }
    previousDesk={};lastDesktop=m_hotDesktop;
    if(m_hotDesktop>=0&&m_hotDesktop<int(m_desktops.size())){
        RECT d=m_desktops[m_hotDesktop].rect;
        Pen line(Color(255,46,125,217),3.0f);StrokeRound(g,line,d.left,d.top,DeskW,DeskH,9);
        InflateRect(&d,4,4);previousDesk=d;
    }
}

void TaskView::PaintScene(HDC dc,int w,int h){
    // Opaque gradient, no full-screen texture decoding or alpha composition.
    TRIVERTEX v[]={{0,0,0xFA00,0xFC00,0xFF00,0},{w,h,0xE800,0xF000,0xF900,0}};
    GRADIENT_RECT rect{0,1};
    GdiGradientFill(dc,v,2,&rect,1,GRADIENT_FILL_RECT_V);
    {
        Graphics g(dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

        // Title font: match the native Task View (Segoe UI Variable Text, regular),
        // falling back to Segoe UI if the variable family isn't present.
        FontFamily fam(L"Segoe UI");
        FontFamily famVar(L"Microsoft YaHei UI");
        const FontFamily* titleFam = (famVar.GetLastStatus() == Ok) ? &famVar : &fam;
        Font nameFont(titleFam, 16, FontStyleRegular, UnitPixel);
        Font titleFont(titleFam, 15, FontStyleRegular, UnitPixel);
        Font deskFont(titleFam, 15, FontStyleRegular, UnitPixel);
        SolidBrush white(Color(255, 24, 42, 68));
        SolidBrush dim(Color(255, 72, 91, 116));
        SolidBrush cardBack(Color(255, 200, 214, 231));
        SolidBrush cardBack2(Color(255, 218, 229, 242));
        SolidBrush bodyBg(Color(255, 234, 240, 247));
        SolidBrush badge(Color(255, 21, 105, 193));

        Pen accent(Color(255, 21, 105, 193), 2.5f);

        StringFormat sf;
        sf.SetLineAlignment(StringAlignmentCenter);
        sf.SetTrimming(StringTrimmingEllipsisCharacter);
        sf.SetFormatFlags(StringFormatFlagsNoWrap);
        StringFormat center;
        center.SetAlignment(StringAlignmentCenter);
        center.SetLineAlignment(StringAlignmentCenter);
        center.SetTrimming(StringTrimmingEllipsisCharacter);
        center.SetFormatFlags(StringFormatFlagsNoWrap);

        Font heading(titleFam,21,FontStyleBold,UnitPixel);
        Font star(titleFam,21,FontStyleRegular,UnitPixel);
        Font smallFont(titleFam,13,FontStyleRegular,UnitPixel);
        const bool opened=m_expandedGroup>=0;
        const int n=shelf<0?0:int(m_groups[shelf].windows.size());
        std::wstring title=opened?L"‹   "+m_groups[m_expandedGroup].name:L"窗口一览";
        SolidBrush pale(Color(255,76,97,123)), panel(Color(255,226,236,249)), active(Color(255,216,235,255));
        SolidBrush on(Color(255,255,255,255));
        g.DrawString(title.c_str(),-1,&heading,RectF(48,14,REAL(opened?std::max(140,int(topBar.searchBox.left)-60):112),48),&sf,&white);
        if (!IsRectEmpty(&topBar.searchBox))
        {
            const RECT& sb = topBar.searchBox;
            FillRound(g, on, sb.left, sb.top, sb.right - sb.left, sb.bottom - sb.top, 10);
            Pen sbPen(searchQuery.empty() ? Color(255, 188, 206, 228) : Color(255, 25, 117, 219), 1.4f);
            StrokeRound(g, sbPen, sb.left, sb.top, sb.right - sb.left, sb.bottom - sb.top, 10);
            g.DrawString(L"搜索", -1, &titleFont, RectF(REAL(sb.left + 7), REAL(sb.top), 44, REAL(sb.bottom - sb.top)), &center, &pale);
        }
        if (!IsRectEmpty(&topBar.hiddenToggle))
        {
            const RECT& hb = topBar.hiddenToggle;
            FillRound(g, searchIncludeHidden ? badge : panel, hb.left, hb.top, hb.right - hb.left, hb.bottom - hb.top, 10);
            g.DrawString(searchIncludeHidden ? L"✓ 含隐藏" : L"含隐藏", -1, &smallFont,
                         RectF(REAL(hb.left), REAL(hb.top), REAL(hb.right - hb.left), REAL(hb.bottom - hb.top)),
                         &center, searchIncludeHidden ? &on : &white);
        }
        if (!IsRectEmpty(&topBar.undoBtn))
        {
            const RECT& ub = topBar.undoBtn;
            FillRound(g, panel, ub.left, ub.top, ub.right - ub.left, ub.bottom - ub.top, 12);
            g.DrawString(L"撤销", -1, &titleFont,
                         RectF(REAL(ub.left), REAL(ub.top), REAL(ub.right - ub.left), REAL(ub.bottom - ub.top)),
                         &center, history.empty() ? &pale : &white);
        }
        if (!IsRectEmpty(&topBar.hoverBtn))
        {
            const RECT& pb = topBar.hoverBtn;
            FillRound(g, hoverPreview ? active : panel, pb.left, pb.top, pb.right - pb.left, pb.bottom - pb.top, 12);
            g.DrawString(hoverPreview ? L"✓ 悬停预览" : L"悬停预览", -1, &smallFont,
                         RectF(REAL(pb.left), REAL(pb.top), REAL(pb.right - pb.left), REAL(pb.bottom - pb.top)),
                         &center, &white);
        }
        if (!IsRectEmpty(&topBar.iconsBtn))
        {
            const RECT& ib = topBar.iconsBtn;
            FillRound(g, iconsOnly ? badge : panel, ib.left, ib.top, ib.right - ib.left, ib.bottom - ib.top, 12);
            g.DrawString(iconsOnly ? L"✓ 仅图标" : L"仅图标", -1, &titleFont,
                         RectF(REAL(ib.left), REAL(ib.top), REAL(ib.right - ib.left), REAL(ib.bottom - ib.top)),
                         &center, iconsOnly ? &on : &white);
        }
        if (!IsRectEmpty(&topBar.shelfBtn))
        {
            const RECT& fb = topBar.shelfBtn;
            FillRound(g, (n > 0 ? active : panel), fb.left, fb.top, fb.right - fb.left, fb.bottom - fb.top, 12);
            std::wstring countText = L"已隐藏   " + std::to_wstring(n);
            g.DrawString(countText.c_str(), -1, &titleFont,
                         RectF(REAL(fb.left), REAL(fb.top), REAL(fb.right - fb.left), REAL(fb.bottom - fb.top)),
                         &center, &white);
        }
        if (!IsRectEmpty(&topBar.nativeBtn))
        {
            const RECT& nb = topBar.nativeBtn;
            FillRound(g, panel, nb.left, nb.top, nb.right - nb.left, nb.bottom - nb.top, 12);
            g.DrawString(L"原生任务视图", -1, &titleFont,
                         RectF(REAL(nb.left), REAL(nb.top), REAL(nb.right - nb.left), REAL(nb.bottom - nb.top)),
                         &center, &white);
        }

        SolidBrush titleFill(Color(255,255,255,255));
        auto acrylicTitle=[&](int x,int y,int width){
            FillRound(g,titleFill,x,y,width,TitleBar,9);
            g.FillRectangle(&titleFill,x,y+TitleBar-10,width,10);
        };

        // ---- Group stacks ----
        if(m_expandedGroup<0 && searchQuery.empty())
        for (int i = 0; i < static_cast<int>(m_cells.size()); ++i)
        {
            const AppGroup& grp = m_groups[m_cells[i].group];
            const RECT cell = m_cells[i].rect;
            const int count = static_cast<int>(grp.windows.size());
            const int depth = std::min(count - 1, MaxStack);
            const RECT front{ cell.left, cell.top + depth * StackOff, cell.right - depth * StackOff, cell.bottom };
            const int fw = front.right - front.left;
            const int fh = front.bottom - front.top;

            // Back cards (peek up-right) convey the stack.
            for (int k = depth; k >= 1; --k)
            {
                const int bx = front.left + k * StackOff;
                const int by = front.top - k * StackOff;
                FillRound(g, (k == 1 ? cardBack : cardBack2), bx, by, fw, fh, 9);
            }

            // Body placeholder (DWM draws the thumbnail over it); acrylic title bar.
            FillRoundBottom(g, bodyBg, front.left, front.top + TitleBar, fw, fh - TitleBar, 9);
            acrylicTitle(front.left, front.top, fw);
            const auto& shown=grp.windows[targets[i]];
            if(IsLogo(shown.hwnd))DrawLogo(dc,shown,CellBody(front));

            Pen thin(Color(255,203,218,234),1.2f);
            StrokeRound(g,thin,front.left,front.top,fw,fh,9);
            if (grp.icon)
            {
                DrawIconEx(dc, front.left + 8, front.top + (TitleBar - GroupIcon) / 2, IsLogo(shown.hwnd)?AppIcon(shown):grp.icon, GroupIcon, GroupIcon, 0, nullptr, DI_NORMAL);
            }
            RectF nameRect(static_cast<REAL>(front.left + 8 + GroupIcon + 8), static_cast<REAL>(front.top),
                           static_cast<REAL>(std::max(1,fw - (8 + GroupIcon + 8) - (count>1?BadgeWidth(fw)+48:72))), static_cast<REAL>(TitleBar));
            DrawClose(dc,CloseBounds(front,count>1),false);
            std::wstring label=DisplayLabel(grp);
            SolidBrush amber(Color(255,159,94,7));
            g.DrawString(label.c_str(), -1, &nameFont, nameRect, &sf, grp.isPinned?&amber:&white);

            if(count==1){
                g.DrawString(grp.isPinned?L"★":L"☆",-1,&star,RectF(REAL(front.right-37),REAL(front.top),34,TitleBar),&center,grp.isPinned?&amber:&pale);
            }
            if (count > 1)
            {
                RECT r=BadgeRect(front);
                int bw=r.right-r.left,bh=r.bottom-r.top;
                SolidBrush blue(Color(255,19,95,182)),ice(Color(255,222,238,255));
                FillRound(g,ice,r.left,r.top,bw,bh,8);
                auto caption=std::to_wstring(count)+(bw>=88?L"  展开 ⌄":L"  ⌄");
                g.DrawString(caption.c_str(),-1,&titleFont,RectF(REAL(r.left),REAL(r.top-1),REAL(bw),REAL(bh)),&center,&blue);
            }

        }

        // ---- Expanded group overlay ----
        if (m_expandedGroup >= 0 && searchQuery.empty())
        {
            for (int i = 0; i < static_cast<int>(m_subRects.size()); ++i)
            {
                const RECT r = m_subRects[i];
                const int tw = r.right - r.left, th = r.bottom - r.top;
                const WindowInfo& win = m_groups[m_expandedGroup].windows[i];

                FillRoundBottom(g, bodyBg, r.left, r.top + TitleBar, tw, th - TitleBar, 9);
                acrylicTitle(r.left, r.top, tw);
                if(IsLogo(win.hwnd))DrawLogo(dc,win,CellBody(r));
                Pen thin(Color(255,203,218,234),1.2f);
                StrokeRound(g,thin,r.left,r.top,tw,th,9);
                if (win.icon)
                {
                    DrawIconEx(dc, r.left + 8, r.top + (TitleBar - 18) / 2, IsLogo(win.hwnd)?AppIcon(win):win.icon, 18, 18, 0, nullptr, DI_NORMAL);
                }
                RectF tr(static_cast<REAL>(r.left + 32), static_cast<REAL>(r.top), static_cast<REAL>(std::max(1,tw - 32 - StarSize - 42)), static_cast<REAL>(TitleBar));
                auto alias=state.Options(win.hwnd).alias;
                g.DrawString(alias.empty()?win.title.c_str():alias.c_str(), -1, &titleFont, tr, &sf, &white);

                DrawClose(dc,CloseBounds(r),false);
                const int cx = r.right - StarSize - 4, cy = r.top + (TitleBar - StarSize) / 2;
                g.DrawString(state.IsWindowPinned(win.hwnd)?L"★":L"☆",-1,&star,RectF(REAL(cx),REAL(cy),StarSize,StarSize),&center,&white);

            }
        }

        if(!opened){
            DrawRecentStrip(dc);
            DrawSidebar(dc,0);DrawSidebar(dc,1);
            if (!searchQuery.empty())
            {
                DrawSearchOverlay(dc);
            }
            else
            {
                const int topY = GridTopDynamic();
                int left=panels[0].rect.right+30;
                Font section(titleFam,17,FontStyleBold,UnitPixel);
                g.DrawString(L"常用",-1,&section,RectF(REAL(left),REAL(topY),72,34),&sf,&white);
                auto total=std::to_wstring(m_cells.size())+L" 项";
                g.DrawString(total.c_str(),-1,&titleFont,RectF(REAL(left+55),REAL(topY+1),120,34),&sf,&dim);
            }
            SolidBrush handle(Color(255,157,178,201));
            const int topY = GridTopDynamic();
            for(int k=0;k<2;k++){
                int xx=k?panels[k].rect.left-14:panels[k].rect.right+14;
                int centerY=(topY+m_gridBottom)/2;
                FillRound(g,handle,xx-2,centerY-36,4,72,2);
            }
        }
        else if (!searchQuery.empty())
        {
            DrawSearchOverlay(dc);
        }
        // ---- Desktop strip ----
        for (int i = 0; i < static_cast<int>(m_desktops.size()); ++i)
        {
            const DesktopTile& d = m_desktops[i];
            const RECT r = d.rect;
            GraphicsPath clip;
            AddRound(clip, r.left, r.top, DeskW, DeskH, 9);
            g.SetClip(&clip);
            if (d.wallpaper)
            {
                // Cover-fit (crop to fill) so the wallpaper keeps its aspect ratio.
                const double iw = d.wallpaper->GetWidth(), ih = d.wallpaper->GetHeight();
                if (iw > 0 && ih > 0)
                {
                    const double s = std::max(DeskW / iw, DeskH / ih);
                    const int dw = static_cast<int>(iw * s), dh = static_cast<int>(ih * s);
                    g.DrawImage(d.wallpaper.get(), r.left + (DeskW - dw) / 2, r.top + (DeskH - dh) / 2, dw, dh);
                }
                SolidBrush shade(Color(70, 0, 0, 0));
                g.FillRectangle(&shade, r.left, r.top, DeskW, DeskH);
            }
            else
            {
                SolidBrush deskBg(Color(255, 220, 232, 246));
                g.FillRectangle(&deskBg, r.left, r.top, DeskW, DeskH);
            }
            g.ResetClip();

            if (d.isNew)
            {
                Pen plus(Color(255, 54, 102, 167), 2.0f);
                g.DrawLine(&plus, int(r.left) + DeskW / 2 - 12, int(r.top) + DeskH / 2, int(r.left) + DeskW / 2 + 12, int(r.top) + DeskH / 2);
                g.DrawLine(&plus, int(r.left) + DeskW / 2, int(r.top) + DeskH / 2 - 12, int(r.left) + DeskW / 2, int(r.top) + DeskH / 2 + 12);
            }
            if(d.isCurrent)StrokeRound(g,accent,r.left,r.top,DeskW,DeskH,9);
            RectF lbl(static_cast<REAL>(r.left), static_cast<REAL>(r.bottom + 3), static_cast<REAL>(DeskW), 22.0f);
            g.DrawString(d.name.c_str(), -1, &deskFont, lbl, &center, d.isCurrent ? &white : &dim);
        }
    }
}

int TaskView::GroupCellAtPoint(POINT pt) const
{
    for (int i = 0; i < static_cast<int>(m_cells.size()); ++i)
    {
        const AppGroup& grp = m_groups[m_cells[i].group];
        const int depth = std::min(static_cast<int>(grp.windows.size()) - 1, MaxStack);
        const RECT cell = m_cells[i].rect;
        const RECT front{ cell.left, cell.top + depth * StackOff, cell.right - depth * StackOff, cell.bottom };
        if (pt.x >= front.left && pt.x < front.right && pt.y >= front.top && pt.y < front.bottom)
        {
            return i;
        }
    }
    return -1;
}

int TaskView::SubTileAtPoint(POINT pt) const
{
    for (int i = 0; i < static_cast<int>(m_subRects.size()); ++i)
    {
        const RECT r = m_subRects[i];
        if (pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom)
        {
            return i;
        }
    }
    return -1;
}

int TaskView::SubStarAtPoint(POINT pt) const
{
    const int i = SubTileAtPoint(pt);
    if (i < 0) return -1;
    const RECT r = m_subRects[i];
    const int cx = r.right - StarSize - 4, cy = r.top + (TitleBar - StarSize) / 2;
    if (pt.x >= cx && pt.x < cx + StarSize && pt.y >= cy && pt.y < cy + StarSize)
    {
        return i;
    }
    return -1;
}

int TaskView::DesktopAtPoint(POINT pt) const
{
    for (int i = 0; i < static_cast<int>(m_desktops.size()); ++i)
    {
        const RECT& r = m_desktops[i].rect;
        if (pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom + 24)
        {
            return i;
        }
    }
    return -1;
}

void TaskView::MoveSelection(int dx, int dy, bool expandedSpace)
{
    if (expandedSpace)
    {
        if (m_subRects.empty()) return;
        m_selSub = NearestInDirection(m_subRects, m_selSub, dx, dy);
    }
    else
    {
        if (m_cells.empty()) return;
        std::vector<RECT> rects;
        rects.reserve(m_cells.size());
        for (const auto& c : m_cells) rects.push_back(c.rect);
        m_selCell = NearestInDirection(rects, m_selCell, dx, dy);
    }
    RedrawFocus();
}

void TaskView::Remember(HWND hwnd,DWORD pid){
    // Foreground events are relayed to this thread, never saved to disk.
    if(!hwnd||!pid||pid==GetCurrentProcessId())return;
    auto& event=recent[hwnd];
    auto stamp=++serial;
    if(event.pid!=pid||!event.first)event.first=stamp;
    event.pid=pid;event.stamp=stamp;
    if(recent.size()>512){
        for(auto it=recent.begin();it!=recent.end();)
            if(serial-it->second.stamp>384||!IsWindow(it->first))it=recent.erase(it);
            else ++it;
    }
}

void TaskView::BuildShortcuts(const std::map<HWND,int>& order){
    // Freeze the target on opening. The preview, click and Enter use exactly
    // the same handle. The order inside the expanded view stays independent.
    targets.clear();
    for(auto& group:m_groups){
        int best=0,rank=INT_MAX;uint64_t newest=0;
        for(int j=0;j<int(group.windows.size());j++){
            auto& win=group.windows[j];
            if(win.hwnd==sourceWindow&&group.windows.size()>1)continue;
            auto it=recent.find(win.hwnd);
            uint64_t stamp=it!=recent.end()&&it->second.pid==win.processId?it->second.stamp:0;
            int z=order.at(win.hwnd);
            if(stamp>newest||(stamp==newest&&z<rank)){best=j;rank=z;newest=stamp;}
        }
        targets.push_back(best);
        group.icon=group.windows[best].icon;
    }
}

void TaskView::Jump(int group){
    if(group<0||group>=int(targets.size()))return;
    const auto& win=m_groups[group].windows[targets[group]];
    DWORD pid=0;
    if(!GetWindowThreadProcessId(win.hwnd,&pid)||pid!=win.processId){RefreshAfterMove();return;}
    CommitWindow(win.hwnd);
}

void TaskView::ActivateCard(int cell,bool expand){
    if(cell<0||cell>=int(m_cells.size()))return;
    int group=m_cells[cell].group;
    if(expand&&m_groups[group].windows.size()>1)Expand(group);
    else Jump(group);
}

void TaskView::Expand(int group)
{
    ClearHoverPreview();
    CloseBadgePopover();
    m_hotDesktop=-1;
    hotRow=-1;
    hotRecent=-1;
    hoverX={};
    m_expandedGroup = group;
    m_selSub = targets[group];
    m_hotSub = m_hotStar = -1;
    LayoutExpanded();
    UpdateThumbnails();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void TaskView::Collapse()
{
    hoverX={};
    ClearHoverPreview();
    CloseBadgePopover();
    m_expandedGroup = -1;
    LayoutTopBar();PositionSearchControl();
    m_hotDesktop=-1;
    m_subRects.clear();
    LayoutGroups();
    UpdateThumbnails();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void TaskView::CommitWindow(HWND hwnd)
{
    Close();
    if (hwnd && IsWindow(hwnd))
    {
        ActivateWindow(hwnd);
    }
}

void TaskView::PinWindowAt(int subIndex)
{
    if (m_expandedGroup < 0 || subIndex < 0 || subIndex >= static_cast<int>(m_groups[m_expandedGroup].windows.size()))
    {
        return;
    }
    HWND hwnd = m_groups[m_expandedGroup].windows[subIndex].hwnd;
    Checkpoint();state.SetWindowPinned(hwnd,!state.IsWindowPinned(hwnd));
    SaveRefresh();
}

void TaskView::MoveWindowsToDesktop(const std::vector<HWND>& windows, int desktopIndex)
{
    if (desktopIndex < 0 || desktopIndex >= static_cast<int>(m_desktops.size()) || m_desktops[desktopIndex].isNew)
    {
        return;
    }
    // The public IVirtualDesktopManager::MoveWindowToDesktop is blocked for other
    // processes' windows (E_ACCESSDENIED), so use the shell's internal interfaces.
    MoveWindowsToVirtualDesktop(windows, m_desktops[desktopIndex].id);
    RefreshAfterMove();
}

// Rebuild the model after a move so the desktop-strip previews and grouping
// reflect the new state, keeping the overlay open.
void TaskView::RefreshAfterMove(bool editOnly)
{
    ClearHoverPreview();
    CloseBadgePopover();
    overview.key=expandedView.key=-2;
    // Reuse unmodified DWM registrations while editing the same snapshot.
    // Opening the overlay or changing virtual desktops always enumerates anew.
    std::map<HWND,Thumb> old;
    if(editOnly){
        for(auto& t:m_thumbs)if(t.thumb)old[t.hwnd]=t;
        for(auto t:m_deskThumbs)DwmUnregisterThumbnail(t);
        m_deskThumbs.clear();
    }else UnregisterThumbnails();
    m_expandedGroup = -1;
    m_subRects.clear();
    if(editOnly){
        snapshot.erase(std::remove_if(snapshot.begin(),snapshot.end(),[](const WindowInfo& w){
            DWORD pid=0;return !GetWindowThreadProcessId(w.hwnd,&pid)||pid!=w.processId;
        }),snapshot.end());
        SortSnapshot();
        for(auto& t:m_thumbs){
            auto it=old.find(t.hwnd);
            if(it==old.end()||IsLogo(t.hwnd))continue;
            int g=t.group,i=t.indexInGroup;
            t=it->second;t.group=g;t.indexInGroup=i;old.erase(it);
        }
        for(auto& p:old)DwmUnregisterThumbnail(p.second.thumb);
    }else BuildModel();
    hotRow=-1;
    if (m_selCell >= static_cast<int>(m_cells.size()))
    {
        m_selCell = static_cast<int>(m_cells.size()) - 1; // -1 when empty; nav guards it
    }
    m_hotDesktop = m_hotCell = -1;
    if(m_selCell<0&&!m_cells.empty())m_selCell=0;
    LayoutGroups();
    ValidateLayout();
    UpdateThumbnails();
    SetTimer(m_hwnd,2,55,nullptr);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void TaskView::BeginDrag()
{
    ClearHoverPreview();
    CloseBadgePopover();
    m_dragHwnd = nullptr;
    if (m_dragIsSub)
    {
        if (m_expandedGroup >= 0 && m_dragIndex >= 0 && m_dragIndex < static_cast<int>(m_groups[m_expandedGroup].windows.size()))
        {
            m_dragHwnd = m_groups[m_expandedGroup].windows[m_dragIndex].hwnd;
            if (m_dragIndex < static_cast<int>(m_subRects.size())) m_dragOrigBody = CellBody(m_subRects[m_dragIndex]);
        }
    }
    else if (m_dragIndex >= 0 && m_dragIndex < static_cast<int>(m_cells.size()))
    {
        const int g = m_cells[m_dragIndex].group;
        m_dragHwnd = m_groups[g].windows[targets[g]].hwnd;
        const RECT cell = m_cells[m_dragIndex].rect;
        const int depth = std::min(static_cast<int>(m_groups[g].windows.size()) - 1, MaxStack);
        const RECT front{ cell.left, cell.top + depth * StackOff, cell.right - depth * StackOff, cell.bottom };
        m_dragOrigBody = CellBody(front);
    }
    else if(SideCard(m_dragIndex)){
        m_dragHwnd=m_groups[m_dragIndex].windows.front().hwnd;
        m_dragOrigBody=RowPreview(m_dragIndex);
    }
    if(m_dragHwnd&&IsLogo(m_dragHwnd)){
        int i=m_dragIsSub?m_expandedGroup:m_dragIndex;
        dragLogo=AppIcon(m_groups[i].windows[m_dragIsSub?m_dragIndex:targets[i]]);
    }
    // Bring the dragged thumbnail to the top by re-registering it last.
    for (auto& t : m_thumbs)
    {
        if (t.hwnd == m_dragHwnd && t.thumb && t.shown)
        {
            DwmUnregisterThumbnail(t.thumb);
            t.shown=false;
            if (FAILED(DwmRegisterThumbnail(m_hwnd, t.hwnd, &t.thumb))) t.thumb = nullptr;
            break;
        }
    }
    UpdateThumbnails();
}

void TaskView::EndDrag()
{
    if(dragLogo){auto area=dragMark();InvalidateRect(m_hwnd,&area,FALSE);dragLogo=nullptr;}
    m_dragHwnd = nullptr;
}

RECT TaskView::DragFloatRect() const
{
    const int ow = m_dragOrigBody.right - m_dragOrigBody.left;
    const int oh = m_dragOrigBody.bottom - m_dragOrigBody.top;
    const double sc = 0.55; // floating thumbnail is a shrunk copy
    const int fw = std::max(40, static_cast<int>(ow * sc));
    const int fh = std::max(30, static_cast<int>(oh * sc));
    return RECT{m_dragPos.x-fw/2,m_dragPos.y-fh/2,m_dragPos.x+fw/2,m_dragPos.y+fh/2};
}

LRESULT TaskView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_TABLET_QUERYSYSTEMGESTURESTATUS:
        // Turn off press-and-hold (and flick) detection so a touch drag begins
        // immediately instead of waiting out the right-click gesture timer.
        return TABLET_DISABLE_PRESSANDHOLD | TABLET_DISABLE_PENTAPFEEDBACK |
               TABLET_DISABLE_PENBARRELFEEDBACK | TABLET_DISABLE_FLICKS;

    case WM_APP+17:
        if(m_visible&&!editing&&GetForegroundWindow()!=m_hwnd&&GetFocus()!=searchEdit&&GetFocus()!=m_hwnd)Close();
        return 0;
    case WM_TIMER:
        if(wParam==CloseTimer){PollClosing();return 0;}
        if(wParam==kTimerLogo){ PollLogos();return 0; }
        if(wParam==kTimerExpire){
            if(!m_visible&&GetTickCount64()>=expires){KillTimer(hwnd,kTimerExpire);ResetScenes();previousLayout.clear();}
            return 0;
        }
        if(wParam==kTimerDesktop){
            KillTimer(hwnd,kTimerDesktop);
            if(m_visible&&m_deskThumbs.empty()) BuildDesktopThumbnails();
            return 0;
        }
        if(wParam==kTimerHover){
            KillTimer(hwnd,kTimerHover);
            if(m_visible&&!m_dragging&&split<0&&!editing&&badgePopGroup<0&&searchQuery.empty()&&hoverCandidate&&CanHoverPreview(hoverCandidate))
                ShowHoverPreview();
            return 0;
        }
        if(wParam==kTimerBadgeOpen){
            KillTimer(hwnd,kTimerBadgeOpen);
            if(m_visible&&!m_dragging&&split<0&&!editing&&m_expandedGroup<0&&searchQuery.empty()&&badgeHoverCell>=0)
                OpenBadgePopover(badgeHoverCell);
            return 0;
        }
        if(wParam==kTimerBadgeClose){
            KillTimer(hwnd,kTimerBadgeClose);
            POINT scr{}; GetCursorPos(&scr);
            POINT cli=scr; ScreenToClient(hwnd,&cli);
            if(!PointInBadgeCorridor(cli)) CloseBadgePopover();
            return 0;
        }
        return 0;

    case WM_COMMAND:
        if (HIWORD(wParam) == EN_CHANGE && reinterpret_cast<HWND>(lParam) == searchEdit && searchEdit)
        {
            const int len = GetWindowTextLengthW(searchEdit);
            std::wstring text(len, L'\0');
            if (len > 0) GetWindowTextW(searchEdit, text.data(), len + 1);
            SetSearchQuery(text, false);
            return 0;
        }
        return 0;

    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lParam) == searchEdit && searchBrush)
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, RGB(24, 42, 68));
            SetBkColor(dc, RGB(255, 255, 255));
            return reinterpret_cast<LRESULT>(searchBrush);
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        Render(ps.hdc,ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;

    case WM_KEYDOWN:
    {
        if(split>=0){if(wParam==VK_ESCAPE)FinishSplit(false);return 0;}
        if(!m_visible||editing)return 0;
        const bool expanded = m_expandedGroup >= 0;
        switch (wParam)
        {
        case 'F': if(GetKeyState(VK_CONTROL)&0x8000){ searchExplicitFocus=true; if(searchEdit){SetFocus(searchEdit);SendMessageW(searchEdit,EM_SETSEL,0,-1);} } return 0;
        case 'H': if(GetKeyState(VK_CONTROL)&0x8000){
            if(!searchQuery.empty()){ searchIncludeHidden=!searchIncludeHidden; RebuildSearchHits(); LayoutSearchHits(); overview.key=expandedView.key=-2; InvalidateRect(hwnd,nullptr,FALSE); }
            else ToggleHoverPreview();
        } return 0;
        case 'L': if(GetKeyState(VK_CONTROL)&0x8000)ToggleIcons();return 0;
        case '0': if(GetKeyState(VK_CONTROL)&0x8000)ResetSizes();return 0;
        case VK_F2: if(shelf>=0){ClearSearch();Expand(shelf);}return 0;
        case 'Z': if(GetKeyState(VK_CONTROL)&0x8000)Undo();return 0;
        case '1':case '2':case '3':case '4':case '5':case '6':case '7':case '8':case '9':{
            if(!searchQuery.empty()) return 0;
            int item=int(wParam-'1');
            if(expanded){if(item<int(m_groups[m_expandedGroup].windows.size()))CommitWindow(m_groups[m_expandedGroup].windows[item].hwnd);}
            else ActivateCard(item);
            return 0;
        }
        case VK_APPS:
        {
            if(!searchQuery.empty()) return 0;
            if(expanded || (m_selCell>=0 && m_selCell<int(m_cells.size()))){
                RECT r=expanded?m_subRects[m_selSub]:m_cells[m_selCell].rect;
                Context({(r.left+r.right)/2,(r.top+r.bottom)/2});
            }
            return 0;
        }
        case VK_ESCAPE:
            if (!searchQuery.empty()) { ClearSearch(); return 0; }
            if (badgePopGroup >= 0) { CloseBadgePopover(); return 0; }
            expanded ? Collapse() : Close();
            return 0;
        case VK_SPACE:
            if(searchQuery.empty()&&!expanded&&m_selCell>=0&&m_selCell<int(m_cells.size())&&m_groups[m_selCell].windows.size()>1)
                ActivateCard(m_selCell,true);
            return 0;
        case VK_RETURN:
            if (!searchQuery.empty()) { CommitSearchSelection(); return 0; }
            if (expanded) CommitWindow(m_groups[m_expandedGroup].windows[m_selSub].hwnd);
            else ActivateCard(m_selCell);
            return 0;
        case VK_LEFT: if(searchQuery.empty()) MoveSelection(-1, 0, expanded); return 0;
        case VK_RIGHT: if(searchQuery.empty()) MoveSelection(1, 0, expanded); return 0;
        case VK_UP:
            if (!searchQuery.empty()) { if(!searchHits.empty()){searchSel=(searchSel+int(searchHits.size())-1)%int(searchHits.size()); overview.key=expandedView.key=-2; InvalidateRect(hwnd,&searchPanelRect,FALSE);} return 0; }
            MoveSelection(0, -1, expanded); return 0;
        case VK_DOWN:
            if (!searchQuery.empty()) { if(!searchHits.empty()){searchSel=(searchSel+1)%int(searchHits.size()); overview.key=expandedView.key=-2; InvalidateRect(hwnd,&searchPanelRect,FALSE);} return 0; }
            MoveSelection(0, 1, expanded); return 0;
        case VK_TAB:
            if (!searchQuery.empty()) {
                if(!searchHits.empty()){
                    int step = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
                    searchSel = (searchSel + int(searchHits.size()) + step) % int(searchHits.size());
                    overview.key = expandedView.key = -2;
                    InvalidateRect(hwnd, &searchPanelRect, FALSE);
                }
                return 0;
            }
            MoveSelection((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1, 0, expanded); return 0;
        default: return 0;
        }
    }

    case WM_LBUTTONDBLCLK:{
        POINT pt{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        if(FindClose(pt).hwnd){ignoreUp=true;return 0;}
        if(SplitAt(pt)>=0){ignoreUp=true;ResetSizes();return 0;}
        return WndProc(hwnd,WM_LBUTTONDOWN,wParam,lParam);
    }
    case WM_LBUTTONDOWN:
    {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ClearHoverPreview();
        CloseBadgePopover();
        if (PtInRect(&topBar.searchBox, pt))
        {
            searchExplicitFocus = true;
            if (searchEdit) SetFocus(searchEdit);
            return 0;
        }
        if (!searchQuery.empty() && RowAt(pt)<0)
        {
            return 0;
        }
        ignoreUp=false;
        pressedX=FindClose(pt);
        if(pressedX.hwnd){SetCapture(hwnd);SetCloseHover(pressedX);return 0;}
        m_mouseDown = false;
        m_dragging = false;
        m_dragIndex = -1;
        split=SplitAt(pt);
        if(split>=0){guide=pt.x;SetCapture(hwnd);SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));Guide(pt.x);return 0;}
        if (m_expandedGroup >= 0)
        {
            const int sub = SubTileAtPoint(pt);
            if (sub >= 0 && SubStarAtPoint(pt) < 0) // don't drag from the star button
            {
                m_mouseDown = true; m_dragIsSub = true; m_dragIndex = sub;
                m_dragStart = pt; m_dragPos = pt; SetCapture(hwnd);
            }
        }
        else if (RecentAtPoint(pt) < 0)
        {
            int cell = searchQuery.empty() ? GroupCellAtPoint(pt) : -1;
            int row=RowAt(pt);
            if(row>=0){
                auto r=RowRect(row);
                if(pt.x<r.right-38||pt.y>r.top+36)cell=row;
            }
            if (cell >= 0)
            {
                m_mouseDown = true; m_dragIsSub = false; m_dragIndex = cell;
                m_dragStart = pt; m_dragPos = pt; SetCapture(hwnd);
            }
        }
        return 0;
    }

    case WM_MOUSEWHEEL:{
        POINT pt{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};ScreenToClient(hwnd,&pt);
        int k=PanelAt(pt);
        if(m_expandedGroup<0&&k>=0)ScrollBy(k,GET_WHEEL_DELTA_WPARAM(wParam)>0?-1:1);
        return 0;
    }
    case WM_SETCURSOR:{
        POINT pt{};GetCursorPos(&pt);ScreenToClient(hwnd,&pt);
        if(split>=0||SplitAt(pt)>=0){SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));return TRUE;}
    }
        if (m_dragging)
        {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_CAPTURECHANGED:
        pressedX={};
        if(split>=0)FinishSplit(false);
        if (m_dragging) { EndDrag(); m_dragging=false; m_hotDesktop=-1; UpdateThumbnails(); RedrawFocus(); }
        m_mouseDown = false;
        m_dragging = false;
        m_dragIndex = -1;
        return 0;

    case WM_MOUSELEAVE:
        if(badgePopGroup<0)CloseBadgePopover();
        SetCloseHover({});
        trackingMouse = false;
        SetHotRecent(-1);
        ClearHoverPreview();
        if (badgePopGroup >= 0) SetTimer(hwnd, kTimerBadgeClose, kBadgeCloseDelayMs, nullptr);
        return 0;

    case WM_MOUSEMOVE:
    {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (!trackingMouse)
        {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            trackingMouse = true;
        }
        auto hit=FindClose(pt);SetCloseHover(hit);
        if(pressedX.hwnd)return 0;
        if(hit.hwnd&&!m_mouseDown){ClearHoverPreview();CloseBadgePopover();return 0;}
        const int desk = DesktopAtPoint(pt);

        if(split>=0){Guide(pt.x);return 0;}
        // Drag in progress: track the cursor and the desktop drop target.
        if (m_mouseDown)
        {
            if (!m_dragging)
            {
                const int dx = pt.x - m_dragStart.x, dy = pt.y - m_dragStart.y;
                if (dx * dx + dy * dy > 100) // ~10px threshold
                {
                    m_dragging = true;
                    m_dragPos = pt;
                    BeginDrag();
                }
            }
            if (m_dragging)
            {
                if(dragLogo){auto old=dragMark();InvalidateRect(hwnd,&old,FALSE);}
                m_dragPos = pt;
                if(dragLogo){auto next=dragMark();InvalidateRect(hwnd,&next,FALSE);}
                m_hotDesktop = desk;
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                UpdateThumbnails();
                RedrawFocus();
                return 0;
            }
        }

        SetHotRecent(RecentAtPoint(pt));
        SetHotRow(RowAt(pt));
        if (!searchQuery.empty())
        {
            const int hit = SearchHitAtPoint(pt);
            if (hit != searchHot)
            {
                searchHot = hit;
                if (hit >= 0) searchSel = hit;
                overview.key = expandedView.key = -2;
                InvalidateRect(hwnd, &searchPanelRect, FALSE);
            }
            ClearHoverPreview();
            CloseBadgePopover();
            return 0;
        }

        UpdateBadgeHover(pt);
        UpdateHoverCandidate(pt);

        if (m_expandedGroup >= 0)
        {
            const int sub = SubTileAtPoint(pt);
            const int close = SubStarAtPoint(pt);
            if (sub != m_hotSub || close != m_hotStar || desk != m_hotDesktop)
            {
                m_hotSub = sub; m_hotStar = close; m_hotDesktop = desk;
                if (sub >= 0) m_selSub = sub;
                RedrawFocus();
            }
        }
        else
        {
            const int cell = GroupCellAtPoint(pt);
            if (cell != m_hotCell || desk != m_hotDesktop)
            {
                m_hotCell = cell; m_hotDesktop = desk;
                if (cell >= 0) m_selCell = cell;
                RedrawFocus();
            }
        }
        return 0;
    }

    case WM_LBUTTONUP:
    {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if(pressedX.hwnd){
            auto old=pressedX;pressedX={};
            auto hit=FindClose(pt);
            if(GetCapture()==hwnd)ReleaseCapture();
            SetCloseHover({});
            if(old.hwnd==hit.hwnd&&old.pid==hit.pid)RequestClose(old.hwnd,old.pid);
            return 0;
        }
        if(ignoreUp){ignoreUp=false;return 0;}
        if(split>=0){Guide(pt.x);FinishSplit(true);return 0;}
        const bool wasDragging = m_dragging;
        const bool dragIsSub = m_dragIsSub;
        const int dragIndex = m_dragIndex;
        m_mouseDown = m_dragging = false;
        if (GetCapture()==hwnd) ReleaseCapture();
        m_dragIndex = -1;
        if (wasDragging) EndDrag();

        if(!wasDragging&&pt.y<64){
            if (PtInRect(&topBar.searchBox, pt)) { searchExplicitFocus = true; if (searchEdit) SetFocus(searchEdit); return 0; }
            if (PtInRect(&topBar.hiddenToggle, pt)) {
                searchIncludeHidden = !searchIncludeHidden;
                if (!searchQuery.empty()) { RebuildSearchHits(); LayoutSearchHits(); }
                overview.key = expandedView.key = -2;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (!IsRectEmpty(&topBar.hoverBtn) && PtInRect(&topBar.hoverBtn, pt)) { ToggleHoverPreview(); return 0; }
            if (!IsRectEmpty(&topBar.iconsBtn) && PtInRect(&topBar.iconsBtn, pt)) { ToggleIcons(); return 0; }
            if (!IsRectEmpty(&topBar.undoBtn) && PtInRect(&topBar.undoBtn, pt)) { Undo(); return 0; }
            if (!IsRectEmpty(&topBar.nativeBtn) && PtInRect(&topBar.nativeBtn, pt)) { Close(); if(nativeView)nativeView(); return 0; }
            if (!IsRectEmpty(&topBar.shelfBtn) && PtInRect(&topBar.shelfBtn, pt) && shelf>=0) {
                if (!searchQuery.empty()) ClearSearch();
                if(m_expandedGroup==shelf)Collapse();else Expand(shelf);
                return 0;
            }
            if(m_expandedGroup>=0&&pt.x<int(topBar.searchBox.left)) { Collapse(); return 0; }
            Close();
            return 0;
        }
        const int desk = DesktopAtPoint(pt);

        // A completed drag = drop the window(s) onto the target desktop.
        if (wasDragging)
        {
            if((m_expandedGroup<0&&PanelAt(pt)>=0)
               ||(!IsRectEmpty(&topBar.shelfBtn)&&PtInRect(&topBar.shelfBtn,pt))){
                int group=dragIsSub?m_expandedGroup:dragIndex;
                if(!dragIsSub&&SideCard(group)&&Track(group)==PanelAt(pt)){UpdateThumbnails();return 0;}
                if(group>=0)MoveCard(group,dragIsSub?dragIndex:-1,PtInRect(&topBar.shelfBtn,pt)?2:(PanelAt(pt)==0?3:1));
                return 0;
            }
            if(!dragIsSub&&SideCard(dragIndex)&&pt.x>panels[0].rect.right&&pt.x<panels[1].rect.left&&pt.y>=GridTopDynamic()&&pt.y<m_gridBottom){
                MoveCard(dragIndex,-1,0);
                return 0;
            }
            if (desk >= 0 && !m_desktops[desk].isNew)
            {
                std::vector<HWND> toMove;
                if (dragIsSub && m_expandedGroup >= 0)
                {
                    if (dragIndex >= 0 && dragIndex < static_cast<int>(m_groups[m_expandedGroup].windows.size()))
                        toMove.push_back(m_groups[m_expandedGroup].windows[dragIndex].hwnd);
                }
                else if (!dragIsSub && dragIndex >= 0 && dragIndex < static_cast<int>(m_cells.size()))
                {
                    for (const auto& w : m_groups[m_cells[dragIndex].group].windows)
                        toMove.push_back(w.hwnd);
                }
                else if(!dragIsSub&&SideCard(dragIndex))toMove.push_back(m_groups[dragIndex].windows.front().hwnd);
                if (!toMove.empty())
                {
                    MoveWindowsToDesktop(toMove, desk);
                    return 0;
                }
            }
            // Cancelled drop: restore the floated thumbnail to its tile.
            m_hotDesktop = -1;
            UpdateThumbnails();
            return 0;
        }

        const int recentIdx = RecentAtPoint(pt);
        if (recentIdx >= 0 && recentIdx < int(recentItems.size()))
        {
            const auto& item = recentItems[recentIdx];
            DWORD pid = 0;
            if (!GetWindowThreadProcessId(item.hwnd, &pid) || pid != item.processId) { RefreshAfterMove(); return 0; }
            CommitWindow(item.hwnd);
            return 0;
        }

        if (!searchQuery.empty())
        {
            const int hit = SearchHitAtPoint(pt);
            if (hit >= 0 && hit < int(searchHits.size()))
            {
                const auto& sh = searchHits[hit];
                DWORD pid = 0;
                if (!GetWindowThreadProcessId(sh.hwnd, &pid) || pid != sh.processId) { RefreshAfterMove(); return 0; }
                CommitWindow(sh.hwnd);
                return 0;
            }
            if (PtInRect(&searchPanelRect, pt)) return 0;
            if(RowAt(pt)<0){Close();return 0;}
        }

        int row=RowAt(pt);
        if(row>=0){
            auto r=RowRect(row);
            if(pt.x>=r.right-38&&pt.y<=r.top+36){
                auto hw=m_groups[row].windows[0].hwnd;
                Checkpoint();state.SetWindowPinned(hw,!state.IsWindowPinned(hw));SaveRefresh();
            }else Jump(row);
            return 0;
        }
        // Otherwise it's a plain click.
        if (desk >= 0)
        {
            const bool isNew = m_desktops[desk].isNew;
            const int target = m_desktops[desk].index;
            const int current = m_currentDesktop;
            Close();
            isNew ? VirtualDesktops::CreateNew() : VirtualDesktops::SwitchTo(target, current);
            return 0;
        }
        if (m_expandedGroup >= 0)
        {
            const int close = SubStarAtPoint(pt);
            if (close >= 0) { PinWindowAt(close); return 0; }
            const int sub = SubTileAtPoint(pt);
            if (sub >= 0) { CommitWindow(m_groups[m_expandedGroup].windows[sub].hwnd); return 0; }
            Close(); // click outside a window
            return 0;
        }
        const int cell = GroupCellAtPoint(pt);
        if (cell >= 0) {
            const RECT r=m_cells[cell].rect;
            if(m_groups[cell].windows.size()==1 && pt.x>=r.right-37 && pt.y<r.top+TitleBar){
                HWND target=m_groups[cell].windows.front().hwnd;
                Checkpoint();state.SetWindowPinned(target,!state.IsWindowPinned(target));SaveRefresh();
            }else{
                RECT front=r;
                int depth=std::min(int(m_groups[cell].windows.size())-1,MaxStack);
                front.right-=depth*StackOff;front.top+=depth*StackOff;
                RECT badge=BadgeRect(front);InflateRect(&badge,5,4);
                ActivateCard(cell,PtInRect(&badge,pt)!=0);
            }
        }else Close();
        return 0;
    }

    case WM_RBUTTONUP:
        if(!searchQuery.empty())return 0;
        if(!editing&&!m_mouseDown)Context({GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)});
        return 0;
    case WM_CLOSE: if(!editing)Close(); return 0;
    case WM_KILLFOCUS:
    {
        HWND next = reinterpret_cast<HWND>(wParam);
        if (!editing && next != searchEdit && next != badgePopupHwnd && next != hoverPopupHwnd &&
            (!next || !IsChild(hwnd, next)))
            Close();
        return 0;
    }

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void TaskView::ActivateWindow(HWND hwnd)
{
    if (IsIconic(hwnd))
    {
        ShowWindow(hwnd, SW_RESTORE);
    }
    HWND foreground = GetForegroundWindow();
    DWORD fgThread = GetWindowThreadProcessId(foreground, nullptr);
    DWORD me = GetCurrentThreadId();
    DWORD target = GetWindowThreadProcessId(hwnd, nullptr);
    if (fgThread != me) AttachThreadInput(me, fgThread, TRUE);
    if (target != me && target != fgThread) AttachThreadInput(me, target, TRUE);
    AllowSetForegroundWindow(ASFW_ANY);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    if (target != me && target != fgThread) AttachThreadInput(me, target, FALSE);
    if (fgThread != me) AttachThreadInput(me, fgThread, FALSE);
}

void TaskView::SaveRefresh(){
    state.SaveToIni(Settings::FilePath());
    if(m_visible)RefreshAfterMove(true);
}
void TaskView::Context(POINT pt){
    ClearHoverPreview();
    CloseBadgePopover();
    int row=RowAt(pt);
    const bool expanded=m_expandedGroup>=0;
    const int i=expanded?m_expandedGroup:(row>=0?row:GroupCellAtPoint(pt));
    if(i<0||i>=int(m_groups.size()))return;
    const auto group=m_groups[i];
    const int sub=expanded?SubTileAtPoint(pt):0;
    if(sub<0||sub>=int(group.windows.size()))return;
    const bool one=expanded||group.windows.size()==1;
    const WindowInfo targetWin=group.windows[one?sub:targets[i]];
    HWND target=targetWin.hwnd;
    auto groups=state.CustomGroups();
    auto rules=state.WindowRules();
    const WindowRule* matchedRule=state.FindMatchingRule(targetWin);
    HMENU menu=CreatePopupMenu();
    auto add=[&](int id,const std::wstring& name){AppendMenuW(menu,MF_STRING,id,name.c_str());};
    auto sep=[&](){AppendMenuW(menu,MF_SEPARATOR,0,nullptr);};
    if(one){
        add(1,state.IsWindowPinned(target)?L"取消本区置顶":L"在本区置顶");
        HMENU levels=CreatePopupMenu();
        for(int k=0;k<=4;k++){
            auto label=k?L"第 "+std::to_wstring(k)+L" 优先级":std::wstring(L"无优先级（最近使用）");
            AppendMenuW(levels,MF_STRING|(state.IsWindowPinned(target)&&state.Options(target).priority==k?MF_CHECKED:0),20+k,label.c_str());
        }
        AppendMenuW(menu,MF_POPUP,UINT_PTR(levels),state.IsWindowPinned(target)?L"置顶优先级":L"置顶并设优先级");
        add(11,L"重命名窗口…");
        if(!state.Options(target).alias.empty())add(12,L"恢复原窗口名");
    }else{
        add(3,L"展开，选择单个窗口");
        add(11,L"重命名封面窗口…");
    }
    if(!expanded)SlotMenu(menu,i);
    HMENU display=CreatePopupMenu();
    int mode=state.Options(target).display;
    if(!one)for(auto& w:group.windows)if(mode!=state.Options(w.hwnd).display)mode=-1;
    const wchar_t* styles[]={L"跟随全局",L"仅显示应用图标",L"显示窗口预览"};
    for(int m=0;m<3;m++)AppendMenuW(display,MF_STRING|(m==mode?MF_CHECKED:0),30+m,styles[m]);
    AppendMenuW(menu,MF_POPUP,UINT_PTR(display),one?L"窗口显示方式":L"整组显示方式");
    HMENU ruleMenu=CreatePopupMenu();
    AppendMenuW(ruleMenu,MF_STRING,40,state.IsWindowPinned(target)?L"按应用记住置顶、位置与显示（仅一个）":L"按本应用记住当前分区与显示");
    AppendMenuW(ruleMenu,MF_STRING,41,state.IsWindowPinned(target)?L"按标题记住置顶、位置与显示（仅一个）…":L"按标题特征记住当前分区与显示…");
    if(matchedRule){
        AppendMenuW(ruleMenu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(ruleMenu,MF_STRING,42,L"清除本窗口已记住的规则");
    }
    if(!rules.empty()){
        HMENU delRules=CreatePopupMenu();
        for(size_t k=0;k<rules.size()&&k<40;++k){
            const auto& r=rules[k];
            std::wstring lbl=r.appMatch.empty()?L"任意应用":r.appMatch;
            if(!r.titleContains.empty())lbl+=L" · 含「"+r.titleContains+L"」";
            lbl+=L" → ";
            lbl+=AreaNameZh(r.area);
            lbl+=L" / ";
            lbl+=DisplayNameZh(r.display);
              if(r.pinOne)lbl+=L" · ★ 仅一个";
              if(r.slot)lbl+=L" · 第 "+std::to_wstring(r.slot)+L" 位";
            for(size_t pos=0;(pos=lbl.find(L'&',pos))!=std::wstring::npos;pos+=2)lbl.insert(pos,1,L'&');
            AppendMenuW(delRules,MF_STRING,500+k,lbl.c_str());
        }
        AppendMenuW(ruleMenu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(ruleMenu,MF_POPUP,UINT_PTR(delRules),L"删除已记住的规则");
    }
    AppendMenuW(menu,MF_POPUP,UINT_PTR(ruleMenu),L"记住规则（跨重启生效）");
    AppendMenuW(menu,MF_STRING|(hoverPreview?MF_CHECKED:0),45,L"图标模式悬停预览");
    sep();
    if(i==shelf||row>=0)add(14,L"移回常用区");
    if(row<0||Track(row)!=1)add(15,L"移到右侧 · 次常用");
    if(row<0||Track(row)!=0)add(17,L"移到左侧 · 偶尔用");
    if(i!=shelf)add(16,one?L"隐藏窗口":L"隐藏整组");
    sep();
    add(5,(row>=0||i==shelf)?L"移回常用区并新建分组…":one?L"新建分组…":L"将整组放入新分组…");
    if(!groups.empty()){
        HMENU subMenu=CreatePopupMenu();
        for(size_t k=0;k<groups.size();++k){
            auto label=groups[k].name;
            for(size_t pos=0;(pos=label.find(L'&',pos))!=std::wstring::npos;pos+=2)label.insert(pos,1,L'&');
            AppendMenuW(subMenu,MF_STRING,100+k,label.c_str());
        }
        AppendMenuW(menu,MF_POPUP,UINT_PTR(subMenu),(row>=0||i==shelf)?L"移入常用区分组":one?L"移入分组":L"整组移入");
    }
    if(one&&!state.WindowCustomGroupId(target).empty())add(6,L"移回原应用组");
    if(group.isCustomGroup&&!group.isPinned){
        sep();add(7,L"重命名分组…");add(8,L"解散分组，保留窗口");
    }
    if(i==shelf){sep();add(9,L"还原本桌面所有隐藏窗口");}
    sep();add(9801,one?L"关闭此窗口":L"仅关闭封面窗口");
    POINT screen=pt;ClientToScreen(m_hwnd,&screen);
    editing=true;
    int cmd=TrackPopupMenu(menu,TPM_RIGHTBUTTON|TPM_RETURNCMD,screen.x,screen.y,0,m_hwnd,nullptr);
    DestroyMenu(menu);
    std::wstring name;
    if(cmd==5||cmd==7){
        if(!ShowChineseInputDialog(m_hinstance,m_hwnd,cmd==5?L"新建分组":L"重命名分组",
            L"分组名称",cmd==5?state.SuggestNewGroupName():group.name,name))cmd=0;
    }else if(cmd==41){
        if(!ShowChineseInputDialog(m_hinstance,m_hwnd,L"按标题特征记住规则",
            L"输入固定的标题关键词，例如“法语学习”",L"",name)||TrimView(name).empty())cmd=0;
    }
    editing=false;
    if(m_visible)SetFocus(searchEdit?searchEdit:m_hwnd);
    if(!cmd||!m_visible)return;
    if(cmd==45){ToggleHoverPreview();return;}
    if(cmd==9801){const auto& w=group.windows[one?sub:targets[i]];RequestClose(w.hwnd,w.processId);return;}
    if(cmd==3){Expand(i);return;}
    if(cmd==11){const auto& win=group.windows[one?sub:targets[i]];Rename(win.hwnd,win.title);return;}
    if(cmd>=14&&cmd<=17){MoveCard(i,one?sub:-1,cmd-14);return;}
    if(cmd>=4000){FixSlot(i,cmd-4000);return;}
    Checkpoint();
    if(cmd==40||cmd==41){
        std::wstring appMatch=!targetWin.appKey.empty()?targetWin.appKey:(!targetWin.originalAppName.empty()?targetWin.originalAppName:targetWin.appName);
        int curArea=state.WindowArea(target);
        int curDisp=state.Options(target).display;
        state.AddWindowRule(appMatch,cmd==41?name:L"",curArea,curDisp,target);
    }
    if(cmd==42){state.RemoveMatchingRules(targetWin);}
    if(cmd>=500&&cmd-500<int(rules.size())){state.RemoveWindowRule(rules[cmd-500].id);}
    if(cmd>=30&&cmd<=32)for(auto& win:group.windows)if(!one||win.hwnd==target)state.Options(win.hwnd).display=cmd-30;
    if(cmd==12)state.Options(target).alias.clear();
    if(cmd>=20&&cmd<=24){
        if(!state.IsWindowPinned(target))state.SetWindowPinned(target,true);
        auto& st=state.Options(target);
        if(st.priority!=cmd-20)st.slot=0;
        st.priority=cmd-20;
    }
    if(cmd==1)state.SetWindowPinned(target,!state.IsWindowPinned(target));
    if(cmd==9)for(auto& win:group.windows)state.MoveTo(win.hwnd,0);
    if(cmd==6)state.RemoveWindowFromCustomGroup(target);
    if(cmd==7)state.RenameCustomGroup(group.customGroupId,name);
    if(cmd==8)state.DissolveCustomGroup(group.customGroupId);
    if(cmd==5||(cmd>=100&&cmd-100<int(groups.size()))){
        std::wstring id=cmd==5?state.CreateCustomGroup(name):groups[cmd-100].id;
        for(auto& win:group.windows)if(!one||win.hwnd==target)state.AssignWindowToGroup(win.hwnd,id);
    }
    SaveRefresh();
}



RECT TaskView::RowRect(int index)const{
    auto& p=panels[Track(index)];RECT panelRect=p.rect;
    const int rh=RowHeight();
    int top=panelRect.top+58+(index-p.start-p.scroll)*rh;
    return {panelRect.left+11,top,panelRect.right-11,top+rh-4};
}

int TaskView::RowAt(POINT pt)const{
    int k=PanelAt(pt);if(k<0||m_expandedGroup>=0)return -1;
    auto& p=panels[k];int first=p.start+p.scroll;
    for(int i=first;i<std::min(first+maxRows,p.end);i++){
        auto r=RowRect(i);
        if(PtInRect(&r,pt))return i;
    }
    return -1;
}

void TaskView::SetHotRow(int row){
    if(row==hotRow)return;
    auto mark=[&](int k){if(k>=0){auto r=RowRect(k);InflateRect(&r,3,3);InvalidateRect(m_hwnd,&r,FALSE);}};
    mark(hotRow);hotRow=row;mark(hotRow);
}

void TaskView::ScrollBy(int which,int steps){
    auto& p=panels[which];auto& scroll=p.scroll;auto panelRect=p.rect;
    int limit=std::max(0,p.end-p.start-maxRows);
    int n=std::clamp(scroll+steps,0,limit);
    if(n==scroll)return;
    scroll=n;hotRow=-1;hoverX={};overview.key=-2;previousLayout.clear();
    UpdateThumbnails();InvalidateRect(m_hwnd,&panelRect,FALSE);
}

void TaskView::DrawSidebar(HDC dc,int which){
    auto& p=panels[which];auto panelRect=p.rect;int scroll=p.scroll,sidebarWidth=panelRect.right-panelRect.left;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    FontFamily face(L"Microsoft YaHei UI");
    Font main(&face,18,FontStyleBold,UnitPixel),name(&face,16,FontStyleRegular,UnitPixel),small(&face,13,FontStyleRegular,UnitPixel);
    SolidBrush ink(Color(255,25,43,68)),muted(Color(255,78,101,128)),blue(Color(255,17,93,180));
    SolidBrush paper(Color(255,255,255,255)),chip(Color(255,229,241,255)),wash(Color(255,246,249,253));
    Pen outline(Color(255,207,222,239),1.0f);
    StringFormat fmt,mid;
    for(auto f:{&fmt,&mid}){
        f->SetTrimming(StringTrimmingEllipsisCharacter);f->SetFormatFlags(StringFormatFlagsNoWrap);
        f->SetLineAlignment(StringAlignmentCenter);
    }
    mid.SetAlignment(StringAlignmentCenter);
    auto text=[&](const std::wstring& str,Font& font,Brush& brush,int x,int y,int w,int h,bool center=false){
        g.DrawString(str.c_str(),-1,&font,RectF(REAL(x),REAL(y),REAL(w),REAL(h)),center?&mid:&fmt,&brush);
    };
    int x=panelRect.left,y=panelRect.top,w=sidebarWidth,h=panelRect.bottom-y;
    int total=p.end-p.start;
    FillRound(g,paper,x,y,w,h,18);StrokeRound(g,outline,x,y,w,h,18);
    text(which?L"次常用":L"偶尔用",main,ink,x+22,y+8,104,44);
    text(std::to_wstring(total)+L" 个窗口",small,muted,x+w-106,y+9,90,44,true);
    int first=p.start+scroll;
    if(!total){
        int midY=y+h/2;
        FillRound(g,wash,x+14,midY-53,w-28,106,14);
        text(L"＋",main,blue,x+12,midY-42,w-24,32,true);
        text(L"拖入窗口",name,ink,x+12,midY-11,w-24,28,true);
        text(L"单独显示，随时切换",small,muted,x+12,midY+16,w-24,26,true);
    }
    for(int i=first;i<std::min(first+maxRows,p.end);++i){
        const auto& group=m_groups[i];const auto& win=group.windows.front();
        auto r=RowRect(i);auto preview=RowPreview(i);
        const int rowH=r.bottom-r.top;
        const bool compact=rowH<66;
        FillRound(g,wash,r.left,r.top,r.right-r.left,rowH,9);
        FillRound(g,chip,preview.left-1,preview.top-1,preview.right-preview.left+2,preview.bottom-preview.top+2,6);
        int tx=preview.right+10,width=r.right-tx-8;
        if(!compact && win.icon)DrawIconEx(dc,tx,r.top+15,IsLogo(win.hwnd)?AppIcon(win):win.icon,18,18,0,nullptr,DI_NORMAL);
        auto& st=state.Options(win.hwnd);
        auto tag=st.priority?L"P"+std::to_wstring(st.priority)+L" ":std::wstring();
        const int nameX = compact ? tx : tx+24;
        const int nameY = compact ? r.top+5 : r.top+10;
        const int nameH = compact ? 20 : 28;
        text(tag+group.name,small,st.pinned?blue:muted,nameX,nameY,std::max(1,int(r.right)-nameX-71),nameH);
        DrawClose(dc,CloseBounds(r,false,true),false);
        text(st.pinned?L"★":L"☆",main,st.pinned?blue:muted,r.right-34,r.top+(compact?4:7),30,compact?24:30,true);
        if(IsLogo(win.hwnd))DrawLogo(dc,win,preview);
        auto alias=state.Options(win.hwnd).alias;
        text((Slot(group)?L"◆  ":L"")+(alias.empty()?win.title:alias),compact?small:name,ink,tx,r.top+(compact?27:37),width,compact?26:34);
    }
    if(total>maxRows){
        int track=RowHeight()*maxRows-6,bar=std::max(15,track*maxRows/total);
        FillRound(g,chip,x+w-8,y+58+(track-bar)*scroll/(total-maxRows),4,bar,2);
    }
    text(!total?L"拖动分隔线调整宽度":total>maxRows?L"滚轮翻页    ·    右键整理":L"单击切换    ·    右键整理",small,muted,x+14,y+h-43,w-28,36,true);
}

RECT TaskView::RowPreview(int i)const{
    auto r=RowRect(i);
    const int rh=r.bottom-r.top;
    if(iconsOnly && i>=0 && i<int(m_groups.size()) && !m_groups[i].windows.empty()){
        const PerWindowState* st=state.FindOptions(m_groups[i].windows.front().hwnd);
        const bool isLogoMode=!st||st->display==1||(st->display==0&&iconsOnly);
        if(isLogoMode){
            const int sz=std::max(28,rh-12);
            return {r.left+8,r.top+6,r.left+8+sz,r.bottom-6};
        }
    }
    return {r.left+9,r.top+9,r.left+std::min(124,int(r.right-r.left)*38/100),r.bottom-9};
}

int TaskView::Band(const AppGroup& g){
    if(g.windows.empty())return 9;
    auto& st=state.Options(g.windows.front().hwnd);
    int zone=st.stowed?(st.side?st.side:2):0;
    return 10*zone+(st.pinned?(st.priority?st.priority:5):6);
}

int TaskView::Slot(const AppGroup& g){
    for(auto& w:g.windows)if(auto slot=state.Options(w.hwnd).slot)return slot;
    return 0;
}

void TaskView::OrderCards(const std::map<HWND,int>& order){
    auto timestamp=[&](const WindowInfo& w){
        auto it=recent.find(w.hwnd);
        return it==recent.end()||it->second.pid!=w.processId?uint64_t(0):it->second.stamp;
    };
    auto sortRange=[&](int begin,int end){
    std::stable_sort(m_groups.begin()+begin,m_groups.begin()+end,[&](const AppGroup& a,const AppGroup& b){
        int ba=Band(a),bb=Band(b);
        if(ba!=bb)return ba<bb;
        if(!a.isPinned)return false;
        auto& x=a.windows.front();auto& y=b.windows.front();
        auto tx=timestamp(x),ty=timestamp(y);
        return tx==ty?order.at(x.hwnd)<order.at(y.hwnd):tx>ty;
    });
    };
    sortRange(0,shelf<0?sideStart:shelf);
    for(auto& p:panels)sortRange(p.start,p.end);
    if(shelf>=0){
        auto& ws=m_groups[shelf].windows;
        std::stable_sort(ws.begin(),ws.end(),[&](const WindowInfo& a,const WindowInfo& b){
            auto rank=[&](HWND h){auto& st=state.Options(h);return !st.pinned?6:(st.priority?st.priority:5);};
            if(rank(a.hwnd)!=rank(b.hwnd))return rank(a.hwnd)<rank(b.hwnd);
            if(!state.IsWindowPinned(a.hwnd))return false;
            return timestamp(a)==timestamp(b)?order.at(a.hwnd)<order.at(b.hwnd):timestamp(a)>timestamp(b);
        });
    }
    // Fixed slots only constrain their own priority band. Reserve exact
    // matches before filling any remaining gaps in recency order.
    for(int first=0;first<int(m_groups.size());){
        if(first==shelf){first++;continue;}
        int last=first+1;
        while(last<int(m_groups.size())&&last!=shelf&&Band(m_groups[first])==Band(m_groups[last]))last++;
        const int count=last-first;
        std::vector<int> ids(count,-1);std::vector<bool> used(count);
        for(int j=0;j<count;j++){
            int slot=Slot(m_groups[first+j])-1;
            if(slot>=0&&slot<count&&ids[slot]<0){ids[slot]=j;used[j]=true;}
        }
        for(int j=0;j<count;j++)if(!used[j]&&Slot(m_groups[first+j])){
            for(int k=count-1;k>=0;k--)if(ids[k]<0){ids[k]=j;used[j]=true;break;}
        }
        int next=0;
        for(int& index:ids)if(index<0){
            while(next<count&&used[next])next++;
            index=next++;
        }
        std::vector<AppGroup> tmp;tmp.reserve(count);
        for(int index:ids)tmp.push_back(std::move(m_groups[first+index]));
        for(int i=0;i<count;i++)m_groups[first+i]=std::move(tmp[i]);
        first=last;
    }
}

void TaskView::SlotMenu(HMENU parent,int index){
    auto& group=m_groups[index];int band=Band(group),position=0,count=0;
    for(int i=0;i<int(m_groups.size());++i)if(i!=shelf&&Band(m_groups[i])==band){
        count++;if(i==index)position=count;
    }
    HMENU menu=CreatePopupMenu();
    int slot=Slot(group);
    AppendMenuW(menu,MF_STRING|(slot?0:MF_CHECKED),4000,L"自动排序");
    if(position)AppendMenuW(menu,MF_STRING,4000+position,L"固定在当前位置");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    for(int n=1;n<=std::min(1999,count);n++){
        auto label=L"第 "+std::to_wstring(n)+L" 位";
        AppendMenuW(menu,MF_STRING|(n==slot?MF_CHECKED:0),4000+n,label.c_str());
    }
    AppendMenuW(parent,MF_POPUP,UINT_PTR(menu),group.isPinned?L"固定顺序（同级内）":L"固定顺序（本区内）");
}

void TaskView::FixSlot(int index,int position){
    int band=Band(m_groups[index]);Checkpoint();
    for(int i=0;i<int(m_groups.size());++i){
        if(i==shelf||Band(m_groups[i])!=band)continue;
        if(i==index||(position&&Slot(m_groups[i])==position))
            for(auto& win:m_groups[i].windows)state.Options(win.hwnd).slot=i==index?position:0;
    }
    SaveRefresh();
}

std::wstring TaskView::DisplayLabel(const AppGroup& g){
    const auto& w=g.windows[targets[int(&g-m_groups.data())]];
    auto& st=state.Options(w.hwnd);
    std::wstring label;
    if(g.isPinned&&st.priority)label=L"P"+std::to_wstring(st.priority)+L"   ";
    if(Slot(g))label+=L"◆  ";
    if(!st.alias.empty()){
        if(g.windows.size()>1||g.isCustomGroup)label+=g.name+L"   ·   ";
        return label+st.alias;
    }
    label+=g.name;
    if(!g.isPinned&&!g.isCustomGroup&&g.windows.size()==1&&w.title.find(g.name)==std::wstring::npos)
        label+=L"   ·   "+w.title;
    return label;
}

void TaskView::Checkpoint(){
    if(history.size()>=16)history.erase(history.begin());
    history.push_back(state);
}
void TaskView::Undo(){
    if(history.empty())return;
    state=std::move(history.back());history.pop_back();state.PruneDeadWindows();SaveRefresh();
}
void TaskView::Rename(HWND target,const std::wstring& title){
    std::wstring name,base=state.Options(target).alias;
    editing=true;
    bool ok=ShowChineseInputDialog(m_hinstance,m_hwnd,L"重命名窗口",L"仅更改面板内的显示名称",base.empty()?title:base,name);
    editing=false;
    if(ok&&m_visible&&IsWindow(target)){
        Checkpoint();state.Options(target).alias=name;SaveRefresh();
    }
}
void TaskView::MoveCard(int group,int sub,int area){
    if(group<0||group>=int(m_groups.size()))return;
    Checkpoint();auto& members=m_groups[group].windows;
    for(int k=0;k<int(members.size());k++)if(sub<0||k==sub)state.MoveTo(members[k].hwnd,area);
    if(area==1||area==3){auto& p=panels[area==1?1:0];p.scroll=std::max(0,p.end-p.start+int(sub<0?members.size():1)-maxRows);}
    SaveRefresh();
}


bool TaskView::InViewport(int index)const{
    auto& p=panels[Track(index)];
    return index>=p.start+p.scroll&&index<p.start+p.scroll+maxRows;
}
int TaskView::PanelAt(POINT pt)const{
    for(int i=0;i<2;i++)if(PtInRect(&panels[i].rect,pt))return i;
    return -1;
}
int TaskView::SplitAt(POINT pt)const{
    if(m_expandedGroup>=0||pt.y<GridTopDynamic()||pt.y>m_gridBottom)return -1;
    if(abs(int(pt.x-panels[0].rect.right-14))<=13)return 0;
    if(abs(int(pt.x-panels[1].rect.left+14))<=13)return 1;
    return -1;
}
int TaskView::ClampGuide(int x)const{
    int w=m_monitor.right-m_monitor.left;
    int low=std::min(220,w/5),high=std::max(low,w*37/100);
    int pos=split? w-x-40:x-40;
    auto other=panels[1-split].rect;
    high=std::min(high,w-std::min(400,w/3)-int(other.right-other.left)-108);
    pos=std::clamp(pos,low,std::max(low,high));
    return split?w-pos-40:pos+40;
}
void TaskView::Guide(int x){
    auto mark=[&](){RECT r{guide-4,GridTopDynamic()-2,guide+4,m_gridBottom+2};InvalidateRect(m_hwnd,&r,FALSE);};
    mark();guide=ClampGuide(x);mark();
}
void TaskView::FinishSplit(bool commit){
    int w=m_monitor.right-m_monitor.left;
    int old=split;split=-1;
    if(GetCapture()==m_hwnd)ReleaseCapture();
    if(commit&&w>0&&old>=0){
        int pixels=old?w-guide-40:guide-40;
        perMille[old]=MulDiv(pixels,1000,w);
        Relayout(true);
    }else{
        RECT r{guide-5,GridTopDynamic()-3,guide+5,m_gridBottom+3};InvalidateRect(m_hwnd,&r,FALSE);
    }
}
void TaskView::ResetSizes(){
    if(m_expandedGroup>=0)Collapse();
    perMille[0]=166;perMille[1]=205;Relayout(true);
}
void TaskView::Relayout(bool persist){
    if(persist){
        auto path=Settings::FilePath();
        WritePrivateProfileStringW(L"View",L"Left",std::to_wstring(perMille[0]).c_str(),path.c_str());
        WritePrivateProfileStringW(L"View",L"Right",std::to_wstring(perMille[1]).c_str(),path.c_str());
    }
    LayoutGroups();ValidateLayout();overview.key=-2;UpdateThumbnails();InvalidateRect(m_hwnd,nullptr,FALSE);
}
bool TaskView::IsLogo(HWND h){
    int mode=state.Options(h).display;
    return mode==1||(mode==0&&iconsOnly);
}
void TaskView::ToggleIcons(){
    iconsOnly=!iconsOnly;
    ClearHoverPreview();
    CloseBadgePopover();
    WritePrivateProfileStringW(L"View",L"Icons",iconsOnly?L"1":L"0",Settings::FilePath().c_str());
    UnregisterThumbnails();
    for(auto& t:m_thumbs){t.shown=false;t.last={};}
    LayoutGroups();
    if(m_expandedGroup>=0)LayoutExpanded();
    ValidateLayout();
    overview.key=expandedView.key=-2;previousLayout.clear();
    UpdateThumbnails();
    if(m_hwnd){SetTimer(m_hwnd,kTimerDesktop,55,nullptr);InvalidateRect(m_hwnd,nullptr,FALSE);}
}
void TaskView::DrawLogo(HDC dc,const WindowInfo& win,RECT r){
    int w=r.right-r.left,h=r.bottom-r.top;
    if(w<8||h<8)return;
    HBRUSH fill=CreateSolidBrush(RGB(249,251,254));FillRect(dc,&r,fill);DeleteObject(fill);
    int size=std::clamp(std::min(w,h)*45/100,16,112);
    size=std::min(size,std::min(w,h));
    HICON icon=AppIcon(win);
    DrawIconEx(dc,r.left+(w-size)/2,r.top+(h-size)/2,icon,size,size,0,nullptr,DI_NORMAL);
}


// Use the application's icon rather than a page favicon. Never load an
// executable on the UI thread. Only paths obtained from the process are used.
HICON TaskView::AppIcon(const WindowInfo& w){
    const auto& path=w.executable;
    if(path.size()>3&&path[1]==L':'){
        auto it=logos.find(path);
        if(it!=logos.end()){
            if(it->second)return it->second.get();
        }else if(logos.size()<192){
            logos.emplace(path,Logo{});
            pendingLogos.push_back(path);
            SetTimer(m_hwnd,4,24,nullptr);
        }
    }
    return w.icon?w.icon:LoadIconW(nullptr,IDI_APPLICATION);
}
void TaskView::PollLogos(){
    if(logoJob.valid()){
        if(logoJob.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        auto batch=logoJob.get();
        for(auto& pair:batch)logos[pair.first]=std::move(pair.second);
        if(!batch.empty()){
            overview.key=expandedView.key=-2;
            if(m_visible)InvalidateRect(m_hwnd,nullptr,FALSE);
        }
    }
    if(pendingLogos.empty()){KillTimer(m_hwnd,4);return;}
    std::vector<std::wstring> paths;paths.swap(pendingLogos);
    logoJob=std::async(std::launch::async,[paths=std::move(paths)]{
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        Logos batch;
        for(auto& path:paths){
            HICON icon=nullptr;
            if(PrivateExtractIconsW(path.c_str(),0,128,128,&icon,nullptr,1,0)==1&&icon)
                batch.emplace(path,Logo(icon,[](HICON h){DestroyIcon(h);}));
        }
        return batch;
    });
}

RECT TaskView::CloseBounds(RECT tile,bool stack,bool side)const{
    int right=stack?BadgeRect(tile).left-6:tile.right-38;
    int y=tile.top+(side?5:3);
    if(right-tile.left<56)return {};
    return {right-32,y,right,y+30};
}

TaskView::CloseHit TaskView::FindClose(POINT pt)const{
    if(!m_visible||editing||split>=0||m_dragging||(!searchQuery.empty()&&RowAt(pt)<0))return {};
    auto match=[&](const WindowInfo& w,RECT r){
        return PtInRect(&r,pt)?CloseHit{w.hwnd,w.processId,r}:CloseHit{};
    };
    if(m_expandedGroup>=0){
        int sub=SubTileAtPoint(pt);
        if(sub>=0)return match(m_groups[m_expandedGroup].windows[sub],CloseBounds(m_subRects[sub]));
    }else{
        int row=RowAt(pt);
        if(row>=0)return match(m_groups[row].windows[0],CloseBounds(RowRect(row),false,true));
        int i=GroupCellAtPoint(pt);
        if(i>=0){
            auto& group=m_groups[i];
            RECT front=m_cells[i].rect;
            int shift=std::min(int(group.windows.size())-1,MaxStack)*StackOff;
            front.right-=shift;front.top+=shift;
            return match(group.windows[targets[i]],CloseBounds(front,group.windows.size()>1));
        }
    }
    return {};
}

void TaskView::DrawClose(HDC dc,RECT r,bool hot){
    if(IsRectEmpty(&r))return;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
    if(hot){
        SolidBrush fill(Color(255,201,44,57));
        FillRound(g,fill,r.left+1,r.top+1,r.right-r.left-2,r.bottom-r.top-2,7);
    }
    Pen ink(hot?Color(255,255,255,255):Color(255,82,103,127),1.8f);
    int x=(r.left+r.right)/2,y=(r.top+r.bottom)/2;
    g.DrawLine(&ink,x-5,y-5,x+5,y+5);
    g.DrawLine(&ink,x+5,y-5,x-5,y+5);
}

void TaskView::SetCloseHover(CloseHit hit){
    if(hoverX.hwnd==hit.hwnd&&EqualRect(&hoverX.rect,&hit.rect))return;
    if(hoverX.hwnd)InvalidateRect(m_hwnd,&hoverX.rect,FALSE);
    hoverX=hit;
    if(hoverX.hwnd)InvalidateRect(m_hwnd,&hoverX.rect,FALSE);
}

void TaskView::RequestClose(HWND h,DWORD expected){
    if(!h||!expected||!m_visible||pendingClose.count(h))return;
    ClearHoverPreview();CloseBadgePopover();
    DWORD pid=0;
    if(!GetWindowThreadProcessId(h,&pid)||pid!=expected||h==m_hwnd){
        RefreshAfterMove();return;
    }
    // Delegate to the application's normal close handler. A cancellation,
    // blocked message or a timeout must never escalate to process termination.
    if(!IsWindowEnabled(h)){
        HWND popup=GetLastActivePopup(h);
        Close();
        if(popup&&IsWindowVisible(popup))ActivateWindow(popup);
        return;
    }
    HMENU sys=GetSystemMenu(h,FALSE);
    UINT flags=sys?GetMenuState(sys,SC_CLOSE,MF_BYCOMMAND):UINT(-1);
    if((flags!=UINT(-1)&&(flags&(MF_GRAYED|MF_DISABLED)))||!PostMessageW(h,WM_CLOSE,0,0)){
        MessageBeep(MB_ICONWARNING);return;
    }
    pendingClose[h]={pid,GetTickCount64()};
    SetTimer(m_hwnd,CloseTimer,65,nullptr);
}

void TaskView::PollClosing(){
    bool changed=false;
    for(auto it=pendingClose.begin();it!=pendingClose.end();){
        HWND h=it->first;
        DWORD pid=0;
        if(!GetWindowThreadProcessId(h,&pid)||pid!=it->second.pid||!IsWindowVisible(h)){
            it=pendingClose.erase(it);changed=true;continue;
        }
        HWND popup=GetLastActivePopup(h);
        if(!IsWindowEnabled(h)||(popup&&popup!=h&&IsWindowVisible(popup))){
            Close();
            if(popup&&popup!=h&&IsWindowVisible(popup))ActivateWindow(popup);
            return;
        }
        if(GetTickCount64()-it->second.started>2800){it=pendingClose.erase(it);continue;}
        ++it;
    }
    if(changed&&m_visible){
        if(m_mouseDown||split>=0||editing||pressedX.hwnd){refreshAfterClose=true;return;}
        bool wasHidden=m_expandedGroup>=0&&m_expandedGroup==shelf;
        std::wstring key=m_expandedGroup>=0?m_groups[m_expandedGroup].key:L"";
        RefreshAfterMove();
        if(wasHidden&&shelf>=0)Expand(shelf);
        else if(!key.empty())for(int i=0;i<int(m_cells.size());++i){
            if(m_groups[i].key==key&&m_groups[i].windows.size()>1){Expand(i);break;}
        }
    }
    if(refreshAfterClose&&!m_mouseDown&&split<0&&!editing&&!pressedX.hwnd){
        refreshAfterClose=false;if(!changed&&m_visible)RefreshAfterMove();
    }
    if(pendingClose.empty()&&!refreshAfterClose)KillTimer(m_hwnd,CloseTimer);
}

// Top bar and keyboard routing. The edit control owns IME composition.
void TaskView::LayoutTopBar(){
    topBar={};
    int width=m_monitor.right-m_monitor.left, x=width-(width<1200?16:48);
    auto place=[&](RECT& r,int size){r={x-size,17,x,57};x-=size+12;};
    place(topBar.nativeBtn,width<1100?111:156);
    place(topBar.shelfBtn,width<1100?100:130);
    if(width>=880)place(topBar.iconsBtn,width<1100?90:126);
    if(width>=1100)place(topBar.hoverBtn,116);
    if(width>=990)place(topBar.undoBtn,82);
    if(width>=790)place(topBar.hiddenToggle,86);
    int left=m_expandedGroup>=0?std::min(340,std::max(172,x-238)):168;
    topBar.searchBox={left,17,std::min(left+454,x),57};
}
void TaskView::CreateSearchControl(){
    searchEdit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,0,0,1,1,m_hwnd,(HMENU)UINT_PTR(ID_SEARCH_EDIT),m_hinstance,nullptr);
    if(!searchEdit)return;
    searchFont=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    searchBrush=CreateSolidBrush(RGB(255,255,255));
    SendMessageW(searchEdit,WM_SETFONT,WPARAM(searchFont),FALSE);
    SendMessageW(searchEdit,EM_SETLIMITTEXT,160,0);
    SendMessageW(searchEdit,EM_SETCUEBANNER,TRUE,LPARAM(L"窗口、别名或应用"));
    SetWindowSubclass(searchEdit,SearchEditSubclass,1,DWORD_PTR(this));
}
void TaskView::DestroySearchControl(){
    if(searchEdit){RemoveWindowSubclass(searchEdit,SearchEditSubclass,1);DestroyWindow(searchEdit);searchEdit=nullptr;}
    if(searchFont){DeleteObject(searchFont);searchFont=nullptr;}
    if(searchBrush){DeleteObject(searchBrush);searchBrush=nullptr;}
}
void TaskView::PositionSearchControl(){
    RECT r=topBar.searchBox;
    if(searchEdit)SetWindowPos(searchEdit,HWND_TOP,r.left+57,r.top+9,std::max(15,int(r.right-r.left)-68),24,SWP_NOACTIVATE);
}
LRESULT CALLBACK TaskView::SearchEditSubclass(HWND h,UINT msg,WPARAM key,LPARAM l,UINT_PTR,DWORD_PTR data){
    auto& v=*reinterpret_cast<TaskView*>(data);
    bool empty=v.searchQuery.empty(),ctrl=GetKeyState(VK_CONTROL)&0x8000;
    bool digit=key>='1'&&key<='9';
    if(msg==WM_IME_STARTCOMPOSITION)v.imeComposing=true;
    if(msg==WM_IME_ENDCOMPOSITION)v.imeComposing=false;
    if(msg==WM_LBUTTONDOWN){v.searchExplicitFocus=true;v.ClearHoverPreview();v.CloseBadgePopover();}
    if(msg==WM_KILLFOCUS&&v.m_visible&&!v.editing&&HWND(key)!=v.m_hwnd&&HWND(key)!=v.badgePopupHwnd&&HWND(key)!=v.hoverPopupHwnd)
        PostMessageW(v.m_hwnd,WM_APP+17,0,0);
    if(msg==WM_KEYDOWN&&!v.imeComposing&&key!=VK_PROCESSKEY){
        bool nav=key==VK_RETURN||key==VK_TAB||key==VK_ESCAPE||key==VK_UP||key==VK_DOWN||key==VK_F2;
        bool quick=empty&&!v.searchExplicitFocus&&(digit||key==VK_SPACE||key==VK_LEFT||key==VK_RIGHT||key==VK_APPS);
        bool command=ctrl&&(key=='F'||key=='L'||key=='H'||key=='0'||(key=='Z'&&empty));
        if(nav||quick||command)return SendMessageW(v.m_hwnd,msg,key,l);
    }
    if(msg==WM_CHAR&&!v.imeComposing){
        if(key==13||key==27||key==9||(ctrl&&key!=1&&key!=3&&key!=22&&key!=24&&key!=26))return 0;
        if(empty&&!v.searchExplicitFocus&&(digit||key==32))return 0;
    }
    return DefSubclassProc(h,msg,key,l);
}
void TaskView::SetSearchQuery(const std::wstring& q,bool sync){
    if(sync&&searchEdit)SetWindowTextW(searchEdit,q.c_str());
    if(q==searchQuery)return;
    searchQuery=q;
    ClearHoverPreview();CloseBadgePopover();SetCloseHover({});
    if(!m_visible)return;
    searchSel=0;searchHot=-1;
    RebuildSearchHits();LayoutSearchHits();
    overview.key=expandedView.key=-2;UpdateThumbnails();InvalidateRect(m_hwnd,nullptr,FALSE);
}
void TaskView::ClearSearch(){
    searchExplicitFocus=false;SetSearchQuery(L"");
}
void TaskView::RebuildSearchHits(){
    searchHits.clear();auto term=ToLowerView(TrimView(searchQuery));searchSel=0;searchHot=-1;
    if(term.empty())return;
    for(int i=0;i<int(m_groups.size());++i){
        if(i==shelf&&!searchIncludeHidden)continue;
        auto& group=m_groups[i];
        for(int n=0;n<int(group.windows.size());++n){
            auto& w=group.windows[n];auto& st=state.Options(w.hwnd);
            auto title=st.alias.empty()?w.title:st.alias;
            auto primary=ToLowerView(title);
            auto hay=ToLowerView(title+L" "+w.title+L" "+w.appName+L" "+group.name+L" "+w.originalAppName);
            if(hay.find(term)==std::wstring::npos)continue;
            int score=primary==term?5:primary.find(term)==0?4:primary.find(term)!=std::wstring::npos?3:1;
            searchHits.push_back({w.hwnd,w.processId,i,n,title,w.appName,AreaNameZh(state.WindowArea(w.hwnd)),i==shelf,score,w.icon,{}});
        }
    }
    std::stable_sort(searchHits.begin(),searchHits.end(),[](auto& a,auto& b){return a.score>b.score;});
}
void TaskView::LayoutSearchHits(){
    int w=m_monitor.right-m_monitor.left;
    int left=m_expandedGroup>=0?60:panels[0].rect.right+23;
    int right=m_expandedGroup>=0?w-60:panels[1].rect.left-23;
    int half=std::min(440,(right-left)/2),mid=(right+left)/2;
    searchPanelRect={mid-half,GridTopDynamic()+4,mid+half,CenterBottom()};
    int cap=std::max(1,int(searchPanelRect.bottom-searchPanelRect.top-52)/52);
    int first=std::max(0,searchSel-cap+1);
    for(int i=0;i<int(searchHits.size());++i){
        int y=searchPanelRect.top+46+(i-first)*52;
        searchHits[i].rect=i>=first&&i<first+cap?RECT{mid-half+6,y,mid+half-6,y+48}:RECT{};
    }
}
void TaskView::CommitSearchSelection(){
    if(searchSel<0||searchSel>=int(searchHits.size()))return;
    auto hit=searchHits[searchSel];DWORD pid=0;
    if(GetWindowThreadProcessId(hit.hwnd,&pid)&&pid==hit.processId)CommitWindow(hit.hwnd);
    else RefreshAfterMove();
}
int TaskView::SearchHitAtPoint(POINT pt)const{
    for(int i=0;i<int(searchHits.size());++i)if(PtInRect(&searchHits[i].rect,pt))return i;
    return -1;
}
namespace {
void Caption(Graphics& g,const std::wstring& str,RECT r,int size=15,bool muted=false){
    FontFamily face(L"Microsoft YaHei UI");Font font(&face,size,FontStyleRegular,UnitPixel);
    SolidBrush b(muted?Color(255,79,104,134):Color(255,22,47,78));
    StringFormat fmt;fmt.SetTrimming(StringTrimmingEllipsisCharacter);fmt.SetFormatFlags(StringFormatFlagsNoWrap);fmt.SetLineAlignment(StringAlignmentCenter);
    if(r.right>r.left)g.DrawString(str.c_str(),-1,&font,RectF(REAL(r.left),REAL(r.top),REAL(r.right-r.left),REAL(r.bottom-r.top)),&fmt,&b);
}
}
void TaskView::DrawSearchOverlay(HDC dc){
    LayoutSearchHits();
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    SolidBrush paper(Color(255,255,255,255)),focus(Color(255,224,239,255));
    auto r=searchPanelRect;
    FillRound(g,paper,r.left,r.top,r.right-r.left,r.bottom-r.top,14);
    Caption(g,searchHits.empty()?L"未找到窗口，试试其他关键词":std::to_wstring(searchSel+1)+L" / "+std::to_wstring(searchHits.size())+L"    ↑ ↓ 选择     Enter 切换     Esc 清空",{r.left+17,r.top,r.right-12,r.top+46},14,true);
    for(int i=0;i<int(searchHits.size());++i){
        auto& hit=searchHits[i];auto b=hit.rect;if(IsRectEmpty(&b))continue;
        if(i==searchSel)FillRound(g,focus,b.left,b.top,b.right-b.left,48,8);
        if(hit.icon)DrawIconEx(dc,b.left+12,b.top+12,hit.icon,24,24,0,nullptr,DI_NORMAL);
        Caption(g,hit.primary,{b.left+46,b.top,b.right-92,b.top+26},15);
        Caption(g,hit.secondary,{b.left+46,b.top+24,b.right-92,b.bottom},12,true);
        Caption(g,hit.zoneLabel,{b.right-77,b.top,b.right-6,b.bottom},13,true);
    }
}
void TaskView::BuildRecentStrip(const std::map<HWND,int>& order){
    recentItems.clear();hotRecent=-1;
    for(int i=0;i<int(m_groups.size());++i){
        if(i==shelf)continue;
        auto& group=m_groups[i];
        for(int k=0;k<int(group.windows.size());++k){
            auto& w=group.windows[k];
            if(w.hwnd==sourceWindow)continue;
            auto& st=state.Options(w.hwnd);
            auto label=st.alias.empty()?w.title:st.alias;
            if(label.empty())label=w.appName;
            recentItems.push_back({w.hwnd,w.processId,i,k,label,AreaNameZh(state.WindowArea(w.hwnd)),w.icon,{}});
        }
    }
    auto time=[&](auto& item){auto it=recent.find(item.hwnd);return it!=recent.end()&&it->second.pid==item.processId?it->second.stamp:0;};
    std::stable_sort(recentItems.begin(),recentItems.end(),[&](auto& a,auto& b){
        auto x=time(a),y=time(b);return x==y?order.at(a.hwnd)<order.at(b.hwnd):x>y;
    });
    if(recentItems.size()>kMaxRecentItems)recentItems.resize(kMaxRecentItems);
}
void TaskView::LayoutRecentStrip(){
    const int left=panels[0].rect.right+28, right=panels[1].rect.left-28;
    const int gap=10, start=left+96, room=right-start;
    const int n=std::min(int(recentItems.size()),std::max(1,(room+gap)/140));
    const int height=m_gridBottom>=650?68:50;
    const int y=(CenterBottom()+m_gridBottom-height)/2;
    for(int i=0;i<int(recentItems.size());++i){
        auto& r=recentItems[i].rect;
        r={};
        if(i<n && room>64)
            r={start+(room+gap)*i/n,y,start+(room+gap)*(i+1)/n-gap,y+height};
    }
}
void TaskView::DrawRecentStrip(HDC dc){
    if(recentItems.empty()||IsRectEmpty(&recentItems.front().rect))return;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    const RECT first=recentItems.front().rect;
    SolidBrush bg(Color(255,255,255,255));
    Pen line(Color(255,202,220,242),1.f);
    Caption(g,L"最近使用",{first.left-96,first.top,first.left-6,first.bottom},19);
    for(auto& item:recentItems){
        RECT r=item.rect;if(IsRectEmpty(&r))continue;
        FillRound(g,bg,r.left,r.top,r.right-r.left,r.bottom-r.top,12);
        StrokeRound(g,line,r.left,r.top,r.right-r.left,r.bottom-r.top,12);
        const int icon=r.bottom-r.top>=60?36:30;
        if(item.icon)DrawIconEx(dc,r.left+12,(r.top+r.bottom-icon)/2,item.icon,icon,icon,0,nullptr,DI_NORMAL);
        Caption(g,item.label,{r.left+icon+22,r.top,r.right-10,r.bottom},18);
    }
}
int TaskView::RecentAtPoint(POINT pt)const{
    if(m_expandedGroup<0)for(int i=0;i<int(recentItems.size());++i)if(PtInRect(&recentItems[i].rect,pt))return i;
    return -1;
}
void TaskView::SetHotRecent(int idx){
    if(idx==hotRecent)return;
    auto mark=[&](int i){if(i>=0&&i<int(recentItems.size())){auto r=recentItems[i].rect;InflateRect(&r,3,3);InvalidateRect(m_hwnd,&r,FALSE);}};
    mark(hotRecent);hotRecent=idx;mark(hotRecent);
}

RECT TaskView::CardFrontRect(int i)const{
    RECT r=m_cells[i].rect;
    int shift=std::min(int(m_groups[i].windows.size())-1,MaxStack)*StackOff;
    r.top+=shift;r.right-=shift;return r;
}
int TaskView::BadgeAtPoint(POINT pt)const{
    if(m_expandedGroup>=0||!searchQuery.empty())return -1;
    int i=GroupCellAtPoint(pt);
    if(i<0||m_groups[i].windows.size()<2)return -1;
    auto b=BadgeRect(CardFrontRect(i));return PtInRect(&b,pt)?i:-1;
}
bool TaskView::CanHoverPreview(HWND h){
    if(!hoverPreview||!iconsOnly||!h||(m_expandedGroup==shelf&&shelf>=0))return false;
    // A per-window logo override is a hard opt-out, including in global logo mode.
    auto st=state.FindOptions(h);
    return st&&st->display==0&&(!st->stowed||st->side);
}
void TaskView::ClearHoverPreview(){
    if(m_hwnd)KillTimer(m_hwnd,kTimerHover);
    hoverCandidate=nullptr;hoverPreviewTarget=nullptr;
    if(hoverThumb){DwmUnregisterThumbnail(hoverThumb);hoverThumb=nullptr;}
    if(hoverPopupHwnd&&IsWindowVisible(hoverPopupHwnd))ShowWindow(hoverPopupHwnd,SW_HIDE);
}
void TaskView::ToggleHoverPreview(){
    ClearHoverPreview();hoverPreview=!hoverPreview;
    WritePrivateProfileStringW(L"View",L"HoverPreview",hoverPreview?L"1":L"0",Settings::FilePath().c_str());
    overview.key=expandedView.key=-2;InvalidateRect(m_hwnd,nullptr,FALSE);
}
void TaskView::UpdateHoverCandidate(POINT pt){
    HWND h=nullptr;RECT r{};
    if(iconsOnly&&hoverPreview&&badgeHoverCell<0&&badgePopGroup<0&&!m_mouseDown){
        if(m_expandedGroup>=0){
            int i=SubTileAtPoint(pt);
            if(i>=0){r=m_subRects[i];h=m_groups[m_expandedGroup].windows[i].hwnd;}
        }else{
            int i=GroupCellAtPoint(pt),row=RowAt(pt);
            if(i>=0){r=CardFrontRect(i);h=m_groups[i].windows[targets[i]].hwnd;}
            else if(row>=0){r=RowRect(row);h=m_groups[row].windows.front().hwnd;}
        }
    }
    if(!CanHoverPreview(h)||pt.y<r.top+28)h=nullptr;
    if(h==hoverCandidate)return;
    ClearHoverPreview();
    if(h){hoverCandidate=h;hoverCandidateAnchor=r;SetTimer(m_hwnd,kTimerHover,kHoverDelayMs,nullptr);}
}
RECT TaskView::ComputeHoverPreviewRect(const RECT& r)const{
    int w=m_monitor.right-m_monitor.left,h=m_monitor.bottom-m_monitor.top;
    int width=std::min(420,w/3),height=width*9/16;
    int x=r.right+width+18<w?r.right+10:r.left-width-10;
    x=std::clamp(x,6,std::max(6,w-width-6));
    int y=std::clamp(int((r.top+r.bottom-height)/2),6,std::max(6,h-height-6));
    return {x,y,x+width,y+height};
}
void TaskView::ShowHoverPreview(){
    if(!CanHoverPreview(hoverCandidate))return;
    DWORD pid=0;GetWindowThreadProcessId(hoverCandidate,&pid);
    if(!pid||std::none_of(snapshot.begin(),snapshot.end(),[&](auto& w){return w.hwnd==hoverCandidate&&w.processId==pid;}))return;
    if(!hoverPopupHwnd)hoverPopupHwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,HoverPopupClassName,L"",WS_POPUP,0,0,0,0,m_hwnd,nullptr,m_hinstance,this);
    if(!hoverPopupHwnd||FAILED(DwmRegisterThumbnail(hoverPopupHwnd,hoverCandidate,&hoverThumb)))return;
    auto r=ComputeHoverPreviewRect(hoverCandidateAnchor);
    SIZE src{};int w=r.right-r.left,h=r.bottom-r.top;
    if(SUCCEEDED(DwmQueryThumbnailSourceSize(hoverThumb,&src))&&src.cx>0&&src.cy>0){
        double ratio=std::min((w-12.)/src.cx,(h-12.)/src.cy);
        w=int(src.cx*ratio)+12;h=int(src.cy*ratio)+12;
    }
    SetWindowPos(hoverPopupHwnd,HWND_TOPMOST,r.left+m_monitor.left,r.top+m_monitor.top,w,h,SWP_NOACTIVATE);
    DWM_THUMBNAIL_PROPERTIES props{};props.dwFlags=DWM_TNP_VISIBLE|DWM_TNP_RECTDESTINATION;props.fVisible=TRUE;props.rcDestination={6,6,w-6,h-6};
    if(FAILED(DwmUpdateThumbnailProperties(hoverThumb,&props))){ClearHoverPreview();return;}
    hoverPreviewTarget=hoverCandidate;ShowWindow(hoverPopupHwnd,SW_SHOWNOACTIVATE);
}
LRESULT CALLBACK TaskView::HoverPopupProcStatic(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_NCHITTEST)return HTTRANSPARENT;
    if(msg==WM_PAINT){PAINTSTRUCT ps;auto dc=BeginPaint(h,&ps);FillRect(dc,&ps.rcPaint,(HBRUSH)GetStockObject(WHITE_BRUSH));EndPaint(h,&ps);return 0;}
    return DefWindowProcW(h,msg,w,l);
}

void TaskView::CloseBadgePopover(){
    if(m_hwnd){KillTimer(m_hwnd,kTimerBadgeOpen);KillTimer(m_hwnd,kTimerBadgeClose);}
    if(badgePopupHwnd&&IsWindowVisible(badgePopupHwnd))ShowWindow(badgePopupHwnd,SW_HIDE);
    badgePopItems.clear();badgePopGroup=badgePopCell=badgeHoverCell=badgePopHot=-1;
}
bool TaskView::PointInBadgeCorridor(POINT p)const{
    if(badgePopGroup<0)return false;
    RECT zone=badgePopRect;InflateRect(&zone,3,10);
    return PtInRect(&zone,p)||PtInRect(&badgeAnchorRect,p);
}
void TaskView::UpdateBadgeHover(POINT pt){
    int cell=BadgeAtPoint(pt);
    if(badgePopGroup>=0&&PointInBadgeCorridor(pt)){KillTimer(m_hwnd,kTimerBadgeClose);return;}
    if(cell==badgeHoverCell)return;
    CloseBadgePopover();
    if(cell>=0&&!m_mouseDown){badgeHoverCell=cell;SetTimer(m_hwnd,kTimerBadgeOpen,kBadgeOpenDelayMs,nullptr);}
}
RECT TaskView::ComputeBadgePopRect(const RECT& b,const RECT&,int count,bool more)const{
    int w=m_monitor.right-m_monitor.left,h=m_monitor.bottom-m_monitor.top;
    int x=std::clamp(int(b.right-286),6,std::max(6,w-292)),height=(count+int(more))*40+12;
    int y=b.bottom+height+10<h?b.bottom+4:b.top-height-4;
    y=std::clamp(y,4,std::max(4,h-height-4));
    return {x,y,x+286,y+height};
}
void TaskView::OpenBadgePopover(int cell){
    if(cell<0||cell>=int(m_cells.size())||m_mouseDown||pressedX.hwnd)return;
    auto& group=m_groups[cell];if(group.windows.size()<2)return;
    ClearHoverPreview();
    badgePopCell=badgePopGroup=cell;badgePopItems.clear();
    auto front=CardFrontRect(cell);badgeAnchorRect=BadgeRect(front);
    int total=int(group.windows.size()),n=std::min(total,kMaxBadgePopItems);
    badgePopHasMore=n<total;badgePopMoreCount=total-n;
    badgePopRect=ComputeBadgePopRect(badgeAnchorRect,front,n,badgePopHasMore);
    for(int i=0;i<n;++i){
        auto& win=group.windows[i];auto& st=state.Options(win.hwnd);
        auto text=st.alias.empty()?win.title:st.alias;
        badgePopItems.push_back({win.hwnd,win.processId,std::to_wstring(i+1)+L"   "+text,i==targets[cell],st.pinned,win.icon,{5,6+i*40,281,46+i*40}});
    }
    if(!badgePopupHwnd)badgePopupHwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,BadgePopupClassName,L"",WS_POPUP|WS_BORDER,0,0,0,0,m_hwnd,nullptr,m_hinstance,this);
    auto r=badgePopRect;
    if(!badgePopupHwnd){CloseBadgePopover();return;}
    SetWindowPos(badgePopupHwnd,HWND_TOPMOST,m_monitor.left+r.left,m_monitor.top+r.top,r.right-r.left,r.bottom-r.top,SWP_SHOWWINDOW|SWP_NOACTIVATE);
    InvalidateRect(badgePopupHwnd,nullptr,FALSE);
}
LRESULT CALLBACK TaskView::BadgePopupProcStatic(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_NCCREATE)SetWindowLongPtrW(h,GWLP_USERDATA,LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto self=reinterpret_cast<TaskView*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    return self?self->BadgePopupProc(h,msg,w,l):DefWindowProcW(h,msg,w,l);
}
LRESULT TaskView::BadgePopupProc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(msg==WM_PAINT){
        PAINTSTRUCT ps;auto dc=BeginPaint(h,&ps);FillRect(dc,&ps.rcPaint,(HBRUSH)GetStockObject(WHITE_BRUSH));
        {Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        SolidBrush active(Color(255,221,238,255));
        for(int i=0;i<int(badgePopItems.size());i++){
            auto& item=badgePopItems[i];auto r=item.rect;
            if(i==badgePopHot)FillRound(g,active,r.left,r.top,r.right-r.left,39,7);
            if(item.icon)DrawIconEx(dc,12,r.top+10,item.icon,19,19,0,nullptr,DI_NORMAL);
            Caption(g,item.label,{38,r.top,244,r.bottom},14);
            if(item.isDefaultTarget)Caption(g,L"↵",{251,r.top,279,r.bottom},17,true);
        }
        int y=int(badgePopItems.size())*40+6;
        if(badgePopHasMore)Caption(g,L"展开全部窗口",{14,y,274,y+38},14,true);}
        EndPaint(h,&ps);return 0;
    }
    if(msg==WM_MOUSELEAVE){SetTimer(m_hwnd,kTimerBadgeClose,kBadgeCloseDelayMs,nullptr);return 0;}
    if(msg==WM_MOUSEMOVE||msg==WM_LBUTTONUP){
        POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};int hit=-1;
        for(int i=0;i<int(badgePopItems.size());i++)if(PtInRect(&badgePopItems[i].rect,pt))hit=i;
        if(msg==WM_MOUSEMOVE){
            KillTimer(m_hwnd,kTimerBadgeClose);
            TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,h,0};TrackMouseEvent(&t);
            if(hit!=badgePopHot){badgePopHot=hit;InvalidateRect(h,nullptr,FALSE);}
        }else if(hit>=0){
            auto item=badgePopItems[hit];DWORD pid=0;
            CloseBadgePopover();
            if(GetWindowThreadProcessId(item.hwnd,&pid)&&pid==item.processId)CommitWindow(item.hwnd);
            else RefreshAfterMove();
        }else if(badgePopHasMore&&pt.y>=int(badgePopItems.size())*40+6){int i=badgePopGroup;CloseBadgePopover();Expand(i);}
        return 0;
    }
    return DefWindowProcW(h,msg,w,l);
}
