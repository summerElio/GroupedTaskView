#pragma once

#include "AppGrouping.h"

#include <Windows.h>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

struct CustomGroupDef
{
    std::wstring id;
    std::wstring name;
};

// Explicit user-remembered rule for matching future/restarted windows by app
// identity and/or an explicitly chosen title substring. Never populated
// automatically.
struct WindowRule
{
    std::wstring id;
    std::wstring appMatch;       // lowercased appKey / appName
    std::wstring titleContains;  // optional explicit title keyword (empty = app-wide)
    int area = -1;               // -1 unchanged, 0 main, 1 right, 2 hidden, 3 left
    bool pinOne=false;
    int priority=0,slot=0;
    int display = -1;            // -1 unchanged, 0 follow global, 1 icon only, 2 preview
};

struct PerWindowState
{
    std::wstring customGroupId; // empty = default app grouping
    std::wstring pinRule; // claim retained across manual edits to this live window
    bool pinned = false;
    int priority=0,slot=0;
    int side=0,display=0; // 1 right, 3 left; display 1 logo / 2 preview
    std::wstring alias;
    uint64_t pinOrder = 0;
    bool stowed = false;
    uint64_t stowedOrder = 0;
    uint64_t firstSeenOrder = 0;
    DWORD lastPid = 0;
};

struct ViewModelResult
{
    std::vector<AppGroup> mainGroups;     // pinned single-window tiles first, then active groups
    std::vector<WindowInfo> stowedWindows; // low-frequency windows in folded shelf
};

// Manages per-window custom grouping (keyed by HWND so identical-title windows
// of the same app are individually addressable), pinning, stowing into the
// folded shelf, and stable ordering that prevents reshuffling after switching.
class WindowStateManager
{
public:
    // Prune HWNDs that are no longer alive (injectable predicate for unit tests).
    void PruneDeadWindows(const std::function<bool(HWND)>& isAlive);
    void PruneDeadWindows();

    // Custom group CRUD.
    std::wstring CreateCustomGroup(const std::wstring& name);
    bool RenameCustomGroup(const std::wstring& groupId, const std::wstring& newName);
    bool DissolveCustomGroup(const std::wstring& groupId);
    const std::vector<CustomGroupDef>& CustomGroups() const { return m_customGroups; }
    std::wstring SuggestNewGroupName() const;
    const CustomGroupDef* FindCustomGroup(const std::wstring& groupId) const;

    // Per-window operations (exact HWND).
    void AssignWindowToGroup(HWND hwnd, const std::wstring& groupId);
    void RemoveWindowFromCustomGroup(HWND hwnd);
    std::wstring SplitWindowToNewGroup(HWND hwnd, const std::wstring& groupName);
    void SetWindowPinned(HWND hwnd, bool pinned);
    PerWindowState& Options(HWND h){return EnsureWindow(h);}
    const PerWindowState* FindOptions(HWND h) const;
    void MoveTo(HWND h,int area){
        auto& st=EnsureWindow(h);
        st.slot=0;st.side=(area==1||area==3)?area:0;st.stowed=area!=0;
        st.stowedOrder=st.stowed?m_nextOrder++:0;
    }
    int WindowArea(HWND h) const;

    // Explicit remembered rules (undoable as part of WindowStateManager, persisted in [WindowRules]).
    std::wstring AddWindowRule(const std::wstring& appMatch, const std::wstring& titleContains, int area, int display, HWND source=nullptr);
    bool HasNewBinding() const {return bindingChanged;}
    bool RemoveWindowRule(const std::wstring& ruleId);
    int RemoveMatchingRules(const WindowInfo& win);
    const std::vector<WindowRule>& WindowRules() const { return m_windowRules; }
    const WindowRule* FindMatchingRule(const WindowInfo& win) const;
    void ClearWindowRules();
    void SetWindowStowed(HWND hwnd, bool stowed);
    void StowWindows(const std::vector<HWND>& hwnds);
    void UnstowAll();

    // Queries.
    bool IsWindowPinned(HWND hwnd) const;
    bool IsWindowStowed(HWND hwnd) const;
    std::wstring WindowCustomGroupId(HWND hwnd) const;
    std::wstring WindowCustomGroupName(HWND hwnd) const;

    // Builds the display model from already-resolved windows (with appKey,
    // appName, originalAppName, icon filled). Does not mutate window OS state.
    ViewModelResult BuildViewModel(std::vector<WindowInfo> resolvedWindows, bool stableOrderEnabled);

    // Optional INI persistence so custom groups, pins, stowed windows, and
    // ordering survive restarting GroupedTaskView while windows remain open.
    void SaveToIni(const std::wstring& iniPath) const;
    void LoadFromIni(const std::wstring& iniPath,
                     const std::function<bool(HWND, DWORD)>& verifyAlivePid);
    void LoadFromIni(const std::wstring& iniPath);

    void Clear();

private:
    PerWindowState& EnsureWindow(HWND hwnd, DWORD pid = 0);
    void CleanupEmptyCustomGroups();
    static uintptr_t KeyOf(HWND hwnd) { return reinterpret_cast<uintptr_t>(hwnd); }

    std::vector<CustomGroupDef> m_customGroups;
    std::vector<WindowRule> m_windowRules;
    std::unordered_map<uintptr_t, PerWindowState> m_windows;
    std::unordered_map<std::wstring, uint64_t> m_groupFirstSeenOrder;
    uint64_t m_nextOrder = 1;
    uint64_t m_nextGroupSeq = 1;
    uint64_t m_nextRuleSeq = 1;
    bool bindingChanged=false;
};
