#pragma once

#include "AppGrouping.h"
#include "WindowState.h"
#include "VirtualDesktops.h"

#include <Windows.h>
#include <dwmapi.h>

#include <memory>
#include <string>
#include <vector>
#include <future>
#include <map>

namespace Gdiplus
{
    class Image;
    class Bitmap;
}

// A full-screen, Task-View-style overlay (Win+Tab) that lays every window out as
// a fluid grid of per-app *stacks*: one tile per application, sized so the whole
// set fits on a single screen with no scrolling. Clicking a multi-window stack
// expands it into its individual windows. A virtual-desktop strip with live
// wallpaper previews runs along the bottom.
class TaskView
{
public:
    void SetNativeTaskViewCallback(std::function<void()> f){ nativeView=f; }
    bool Initialize(HINSTANCE hinstance);
    void Toggle();
    void Remember(HWND hwnd,DWORD pid);
    void Close();
    bool Visible() const { return m_visible; }

private:
    // A close request belongs to one HWND/PID, never to a whole app or stack.
    struct CloseHit {
        HWND hwnd=nullptr;
        DWORD pid=0;
        RECT rect{};
    };
    CloseHit pressedX,hoverX;
    static constexpr UINT_PTR CloseTimer=8101;
    struct PendingClose { DWORD pid; ULONGLONG started; };
    std::map<HWND,PendingClose> pendingClose;
    RECT CloseBounds(RECT tile, bool stack=false, bool side=false) const;
    CloseHit FindClose(POINT pt) const;
    void SetCloseHover(CloseHit hit);
    void RequestClose(HWND h,DWORD pid);
    void PollClosing();
    void DrawClose(HDC dc,RECT r,bool hot);
    bool refreshAfterClose=false;
    std::future<void> fontWarmup;
    WindowStateManager state;
    bool loaded=false, editing=false;
    int shelf=-1,sideStart=0;
    std::vector<WindowStateManager> history;
    void Checkpoint();
    void Undo();
    void Rename(HWND target,const std::wstring& title);
    void MoveCard(int group,int sub,int area);
    void SlotMenu(HMENU parent,int index);
    void FixSlot(int index,int position);
    std::wstring DisplayLabel(const AppGroup& group);
    int Band(const AppGroup& group);
    int Slot(const AppGroup& group);
    bool SideCard(int i)const{return i>=sideStart && i<int(m_groups.size());}
    RECT RowPreview(int i) const;
    void OrderCards(const std::map<HWND,int>& order);
    HWND sourceWindow=nullptr;
    struct Use { DWORD pid; uint64_t stamp; uint64_t first=0; };
    std::map<HWND,Use> recent;
    uint64_t serial=0;
    std::vector<int> targets;
    void BuildShortcuts(const std::map<HWND,int>& order);
    void Jump(int group);
    struct Panel{RECT rect{};int scroll=0,start=0,end=0;};
    Panel panels[2];
    int perMille[2]={166,205};
    int split=-1,guide=0,maxRows=0,hotRow=-1;
    int SplitAt(POINT pt) const;
    int ClampGuide(int x) const;
    void Guide(int x);
    void Relayout(bool persist);
    void FinishSplit(bool commit);
    int PanelAt(POINT pt)const;
    bool InViewport(int index)const;
    int Track(int index)const{return index<panels[1].start?0:1;}
    bool iconsOnly=false,ignoreUp=false;
    bool hoverPreview=true;
    int RowHeight() const { return iconsOnly ? 62 : 86; }
    int GridTopDynamic() const { return 76; }
    int CenterBottom() const {
        return m_expandedGroup < 0 && !recentItems.empty()
            ? m_gridBottom - (m_gridBottom >= 650 ? 94 : 70) : m_gridBottom; }
    std::vector<RECT> CompactIconLayout(int count, RECT area) const;

    // Top bar hit/paint geometry.
    struct TopBarRects {
        RECT searchBox{};
        RECT hiddenToggle{};
        RECT undoBtn{};
        RECT hoverBtn{};
        RECT iconsBtn{};
        RECT shelfBtn{};
        RECT nativeBtn{};
    } topBar;
    void LayoutTopBar();

    // Feature 1: icon-mode temporary hover preview (~300ms, privacy-safe, click-through).
    HWND hoverCandidate = nullptr;
    RECT hoverCandidateAnchor{};
    HWND hoverPreviewTarget = nullptr;
    RECT hoverPreviewRect{};
    std::wstring hoverPreviewLabel;
    HWND hoverPopupHwnd = nullptr;
    HTHUMBNAIL hoverThumb = nullptr;
    bool CanHoverPreview(HWND h);
    RECT ComputeHoverPreviewRect(const RECT& anchor) const;
    void UpdateHoverCandidate(POINT pt);
    void ShowHoverPreview();
    void ClearHoverPreview();
    void ToggleHoverPreview();
    static LRESULT CALLBACK HoverPopupProcStatic(HWND, UINT, WPARAM, LPARAM);

    // Feature 2: multi-window badge hover popover (one-click member switching).
    struct BadgePopItem {
        HWND hwnd = nullptr;
        DWORD processId = 0;
        std::wstring label;
        bool isDefaultTarget = false;
        bool isPinned = false;
        HICON icon = nullptr;
        RECT rect{};
    };
    int badgeHoverCell = -1;
    int badgePopGroup = -1;
    int badgePopCell = -1;
    int badgePopHot = -1;
    RECT badgeAnchorRect{};
    RECT badgePopRect{};
    std::vector<BadgePopItem> badgePopItems;
    bool badgePopHasMore = false;
    int badgePopMoreCount = 0;
    HWND badgePopupHwnd = nullptr;
    RECT CardFrontRect(int cell) const;
    int BadgeAtPoint(POINT pt) const;
    RECT ComputeBadgePopRect(const RECT& badgeRect, const RECT& frontRect, int itemCount, bool hasMore) const;
    void UpdateBadgeHover(POINT pt);
    void OpenBadgePopover(int cell);
    void CloseBadgePopover();
    bool PointInBadgeCorridor(POINT clientPt) const;
    static LRESULT CALLBACK BadgePopupProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT BadgePopupProc(HWND, UINT, WPARAM, LPARAM);

    // Feature 3: instant search (Chinese IME, alias/title/app, active hidden search).
    struct SearchHit {
        HWND hwnd = nullptr;
        DWORD processId = 0;
        int groupIndex = -1;
        int subIndex = -1;
        std::wstring primary;
        std::wstring secondary;
        std::wstring zoneLabel;
        bool isHidden = false;
        int score = 0;
        HICON icon = nullptr;
        RECT rect{};
    };
    HWND searchEdit = nullptr;
    HFONT searchFont = nullptr;
    HBRUSH searchBrush = nullptr;
    bool imeComposing = false;
    bool searchExplicitFocus = false;
    bool searchIncludeHidden = false;
    std::wstring searchQuery;
    std::vector<SearchHit> searchHits;
    int searchSel = 0;
    int searchHot = -1;
    RECT searchPanelRect{};
    void CreateSearchControl();
    void DestroySearchControl();
    void PositionSearchControl();
    void SetSearchQuery(const std::wstring& q, bool syncEdit = true);
    void ClearSearch();
    void RebuildSearchHits();
    void LayoutSearchHits();
    void CommitSearchSelection();
    int SearchHitAtPoint(POINT pt) const;
    void DrawSearchOverlay(HDC dc);
    static LRESULT CALLBACK SearchEditSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

    // Feature 5: clean cross-zone recent bar (excludes hidden, preserves layout).
    struct RecentItem {
        HWND hwnd = nullptr;
        DWORD processId = 0;
        int groupIndex = -1;
        int subIndex = -1;
        std::wstring label;
        std::wstring zoneTag;
        HICON icon = nullptr;
        RECT rect{};
    };
    std::vector<RecentItem> recentItems;
    int hotRecent = -1;
    RECT recentBarRect{};
    void BuildRecentStrip(const std::map<HWND, int>& order);
    void LayoutRecentStrip();
    int RecentAtPoint(POINT pt) const;
    void SetHotRecent(int idx);
    void DrawRecentStrip(HDC dc);

    bool trackingMouse = false;
    using Logo = std::shared_ptr<std::remove_pointer_t<HICON>>;
    using Logos = std::map<std::wstring,Logo>;
    Logos logos;
    std::vector<std::wstring> pendingLogos;
    std::future<Logos> logoJob;
    void PollLogos();
    HICON AppIcon(const WindowInfo& w);
    HICON dragLogo=nullptr;
    RECT dragMark() const {return {m_dragPos.x-26,m_dragPos.y-26,m_dragPos.x+26,m_dragPos.y+26};}
    bool IsLogo(HWND h);
    void DrawLogo(HDC dc,const WindowInfo& win,RECT r);
    void ToggleIcons();
    void ResetSizes();
    int FirstOther() const;
    RECT RowRect(int index) const;
    int RowAt(POINT pt) const;
    void SetHotRow(int index);
    void DrawSidebar(HDC dc,int which);
    void ScrollBy(int which,int steps);

    std::function<void()> nativeView;
    void Context(POINT pt);
    void SaveRefresh();
    // One tile in the top-level grid = one application group.
    struct Cell
    {
        int group = 0;
        RECT rect{}; // whole tile
    };
    // A registered live thumbnail for one window.
    struct Thumb
    {
        HWND hwnd = nullptr;
        int group = 0;
        int indexInGroup = 0;
        HTHUMBNAIL thumb = nullptr;
        SIZE source{}; bool shown=false; RECT last{};
    };
    struct DesktopTile
    {
        GUID id{};
        std::wstring name;
        bool isCurrent = false;
        bool isNew = false;
        int index = 0;
        RECT rect{};
        std::shared_ptr<Gdiplus::Image> wallpaper;
    };

    static LRESULT CALLBACK WndProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);

    void CreateOverlayWindow(); // (re)create on the active desktop
    using Tiles=std::map<std::wstring,std::shared_ptr<Gdiplus::Image>>;
    std::future<Tiles> loading;
    Tiles tiles;
    void PrepareTiles(const std::vector<DesktopInfo>& desks);
    void RedrawFocus();
    RECT FocusRect() const;
    void ResetScenes();
    void Open();
    std::vector<WindowInfo> snapshot;
    void SortSnapshot();
    void BuildModel();
    void LayoutGroups();
    void LayoutExpanded();
    void UpdateThumbnails();
    void UnregisterThumbnails();
    void BuildDesktopThumbnails(); // live mini-previews of each desktop's windows
    void Render(HDC target, const RECT& dirty);
    void PaintScene(HDC dc, int w, int h);

    // Fit `count` tiles of body aspect into `area`, returning per-tile rects
    // (rows centered). Never overflows: shrinks tiles until everything fits.
    std::vector<RECT> FluidGrid(int count, RECT area, int titleBar) const;
    // Like the native Task View: rows of uniform height, each tile's width set by
    // its window aspect ratio (so thumbnails are never stretched), scaled to fill.
    std::vector<RECT> JustifiedLayout(const std::vector<double>& aspects, RECT area, int titleBar) const;
    static double AspectOf(HWND hwnd);

    RECT CellBody(const RECT& cell) const;

    int GroupCellAtPoint(POINT pt) const;
    int SubTileAtPoint(POINT pt) const;
    int SubStarAtPoint(POINT pt) const;
    int DesktopAtPoint(POINT pt) const;

    void BeginDrag();   // lift the dragged thumbnail off its tile
    void EndDrag();     // stop the lift animation / floating state
    RECT DragFloatRect() const; // current floating rect of the dragged thumbnail

    void MoveSelection(int dx, int dy, bool expandedSpace);
    void ActivateCard(int cell, bool expand=false);
    void Expand(int group);
    void Collapse();
    void CommitWindow(HWND hwnd);
    void PinWindowAt(int subIndex);

    // Move windows to another virtual desktop (drag-and-drop onto the strip).
    void MoveWindowsToDesktop(const std::vector<HWND>& windows, int desktopIndex);
    void RefreshAfterMove(bool editOnly=false);

    static void ActivateWindow(HWND hwnd);

    HINSTANCE m_hinstance = nullptr;
    HWND m_hwnd = nullptr;
    bool m_visible = false;

    RECT m_monitor{};
    int m_gridBottom = 0;
    struct Surface {
        HDC dc=nullptr; HBITMAP bmp=nullptr, old=nullptr;
        int key=-2, w=0,h=0;
        void release(){
            if(dc&&old)SelectObject(dc,old);
            if(bmp)DeleteObject(bmp);
            if(dc)DeleteDC(dc);
            old=nullptr;bmp=nullptr;dc=nullptr;key=-2;
        }
        ~Surface(){release();}
    } overview, expandedView;
    RECT previousFocus{},previousDesk{};
    int lastDesktop=-1;
    std::wstring previousLayout;
    void ValidateLayout();
    ULONGLONG expires=0;

    std::vector<AppGroup> m_groups;
    std::vector<Cell> m_cells;
    std::vector<Thumb> m_thumbs;
    std::vector<DesktopTile> m_desktops;
    std::vector<HTHUMBNAIL> m_deskThumbs; // composited window previews in the strip
    int m_currentDesktop = 0;

    int m_expandedGroup = -1;
    std::vector<RECT> m_subRects; // expanded group's window tiles
    RECT m_expandArea{};

    int m_selCell = 0; // selection in group view
    int m_selSub = 0; // selection in expanded view
    int m_hotCell = -1;
    int m_hotSub = -1;
    int m_hotStar = -1;
    int m_hotDesktop = -1;

    // Drag-and-drop (tile -> desktop strip) state.
    bool m_mouseDown = false;
    bool m_dragging = false;
    bool m_dragIsSub = false;
    int m_dragIndex = -1; // group cell index, or expanded sub index
    POINT m_dragStart{};
    POINT m_dragPos{};
    HWND m_dragHwnd = nullptr; // the window whose live thumbnail floats with the cursor
    RECT m_dragOrigBody{}; // the tile body the dragged thumbnail lifted from

};
