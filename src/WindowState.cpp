#include "pch.h"
#include "WindowState.h"

#include <algorithm>
#include <cwctype>
#include <set>
#include <unordered_set>

namespace
{
    std::wstring TrimStr(std::wstring s)
    {
        const auto b = s.find_first_not_of(L" \t\r\n");
        if (b == std::wstring::npos) return L"";
        const auto e = s.find_last_not_of(L" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    std::wstring ToLowerStr(std::wstring s)
    {
        for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
        return s;
    }

    std::wstring BaseNameLower(const std::wstring& path)
    {
        if (path.empty()) return L"";
        const auto pos = path.find_last_of(L"\\/");
        return ToLowerStr(pos == std::wstring::npos ? path : path.substr(pos + 1));
    }

    bool RuleMatchesWindow(const WindowRule& rule, const WindowInfo& win)
    {
        if (rule.appMatch.empty() && rule.titleContains.empty()) return false;
        if (!rule.appMatch.empty())
        {
            const std::wstring want = ToLowerStr(rule.appMatch);
            const std::wstring key = ToLowerStr(win.appKey);
            const std::wstring app = ToLowerStr(win.appName);
            const std::wstring orig = ToLowerStr(win.originalAppName);
            const std::wstring exe = BaseNameLower(win.executable);
            if (key != want && app != want && orig != want && exe != want)
            {
                return false;
            }
        }
        if (!rule.titleContains.empty())
        {
            const std::wstring needle = ToLowerStr(rule.titleContains);
            const std::wstring hay = ToLowerStr(win.title);
            if (hay.find(needle) == std::wstring::npos)
            {
                return false;
            }
        }
        return true;
    }

    bool DefaultIsAlive(HWND hwnd)
    {
        return hwnd != nullptr && IsWindow(hwnd) != FALSE;
    }

    bool DefaultVerifyAlivePid(HWND hwnd, DWORD expectedPid)
    {
        if (!hwnd || !IsWindow(hwnd)) return false;
        if (expectedPid == 0) return true;
        DWORD actualPid = 0;
        GetWindowThreadProcessId(hwnd, &actualPid);
        return actualPid == expectedPid;
    }
}

PerWindowState& WindowStateManager::EnsureWindow(HWND hwnd, DWORD pid)
{
    const uintptr_t k = KeyOf(hwnd);
    auto it = m_windows.find(k);
    if (it == m_windows.end())
    {
        PerWindowState st{};
        st.firstSeenOrder = m_nextOrder++;
        st.lastPid = pid;
        auto res = m_windows.emplace(k, std::move(st));
        return res.first->second;
    }
    if (pid && it->second.lastPid && it->second.lastPid!=pid)it->second=PerWindowState{};
    if (pid != 0)
    {
        it->second.lastPid = pid;
    }
    if (it->second.firstSeenOrder == 0)
    {
        it->second.firstSeenOrder = m_nextOrder++;
    }
    return it->second;
}

void WindowStateManager::Clear()
{
    m_customGroups.clear();
    m_windowRules.clear();
    m_windows.clear();
    m_groupFirstSeenOrder.clear();
    m_nextOrder = 1;
    m_nextGroupSeq = 1;
    m_nextRuleSeq = 1;
}

const PerWindowState* WindowStateManager::FindOptions(HWND h) const
{
    auto it = m_windows.find(KeyOf(h));
    return it == m_windows.end() ? nullptr : &it->second;
}

int WindowStateManager::WindowArea(HWND h) const
{
    const PerWindowState* st = FindOptions(h);
    if (!st || !st->stowed) return 0;
    return (st->side == 1 || st->side == 3) ? st->side : 2;
}

std::wstring WindowStateManager::AddWindowRule(const std::wstring& appMatch,
                                               const std::wstring& titleContains,
                                               int area,
                                               int display, HWND source)
{
    const std::wstring cleanApp = ToLowerStr(TrimStr(appMatch));
    const std::wstring cleanTitle = TrimStr(titleContains);
    if (cleanApp.empty() && cleanTitle.empty()) return L"";
    const int normArea = (area >= 0 && area <= 3) ? area : -1;
    const int normDisp = (display >= 0 && display <= 2) ? display : -1;
    if (normArea < 0 && normDisp < 0) return L"";

    auto capture=[&](WindowRule& rule){
        if(!source)return;
        for(auto& pair:m_windows)if(pair.second.pinRule==rule.id)pair.second.pinRule.clear();
        auto& st=EnsureWindow(source);
        rule.pinOne=st.pinned;
        rule.priority=rule.pinOne?st.priority:0;
        rule.slot=rule.pinOne?st.slot:0;
        if(rule.pinOne)st.pinRule=rule.id;
    };
    const std::wstring lowerTitle = ToLowerStr(cleanTitle);
    for (auto& r : m_windowRules)
    {
        if (r.appMatch == cleanApp && ToLowerStr(r.titleContains) == lowerTitle)
        {
            r.titleContains = cleanTitle;
            r.area = normArea;
            r.display = normDisp;
            capture(r);
            return r.id;
        }
    }
    const std::wstring id = L"wr_" + std::to_wstring(m_nextRuleSeq++);
    WindowRule rule;
    rule.id=id;rule.appMatch=cleanApp;rule.titleContains=cleanTitle;
    rule.area=normArea;rule.display=normDisp;capture(rule);
    m_windowRules.push_back(std::move(rule));
    return id;
}

bool WindowStateManager::RemoveWindowRule(const std::wstring& ruleId)
{
    const size_t before = m_windowRules.size();
    m_windowRules.erase(
        std::remove_if(m_windowRules.begin(), m_windowRules.end(),
                       [&](const WindowRule& r) { return r.id == ruleId; }),
        m_windowRules.end());
    for(auto& kv:m_windows)if(kv.second.pinRule==ruleId)kv.second.pinRule.clear();
    return m_windowRules.size() != before;
}

int WindowStateManager::RemoveMatchingRules(const WindowInfo& win)
{
    const size_t before = m_windowRules.size();
    m_windowRules.erase(
        std::remove_if(m_windowRules.begin(), m_windowRules.end(),
                       [&](const WindowRule& r) { return RuleMatchesWindow(r, win); }),
        m_windowRules.end());
    for(auto& kv:m_windows){
        auto& id=kv.second.pinRule;
        if(!id.empty()&&std::none_of(m_windowRules.begin(),m_windowRules.end(),[&](auto& r){return r.id==id;}))id.clear();
    }
    return static_cast<int>(before - m_windowRules.size());
}

const WindowRule* WindowStateManager::FindMatchingRule(const WindowInfo& win) const
{
    const WindowRule* best = nullptr;
    int bestSpec = -1;
    for (const auto& r : m_windowRules)
    {
        if (!RuleMatchesWindow(r, win)) continue;
        const int spec = (!r.titleContains.empty() ? 2 : 0) + (!r.appMatch.empty() ? 1 : 0);
        if (spec >= bestSpec)
        {
            bestSpec = spec;
            best = &r;
        }
    }
    return best;
}

void WindowStateManager::ClearWindowRules()
{
    for(auto& kv:m_windows)kv.second.pinRule.clear();
    m_windowRules.clear();
}

void WindowStateManager::PruneDeadWindows(const std::function<bool(HWND)>& isAlive)
{
    for (auto it = m_windows.begin(); it != m_windows.end();)
    {
        HWND hwnd = reinterpret_cast<HWND>(it->first);
        if (!isAlive(hwnd))
        {
            it = m_windows.erase(it);
        }
        else
        {
            ++it;
        }
    }
    CleanupEmptyCustomGroups();
}

void WindowStateManager::PruneDeadWindows()
{
    PruneDeadWindows(DefaultIsAlive);
}

void WindowStateManager::CleanupEmptyCustomGroups()
{
    std::unordered_set<std::wstring> used;
    for (const auto& kv : m_windows)
    {
        if (!kv.second.customGroupId.empty())
        {
            used.insert(kv.second.customGroupId);
        }
    }
    m_customGroups.erase(
        std::remove_if(m_customGroups.begin(), m_customGroups.end(),
                       [&](const CustomGroupDef& g) { return used.find(g.id) == used.end(); }),
        m_customGroups.end());
}

std::wstring WindowStateManager::SuggestNewGroupName() const
{
    std::set<std::wstring> existing;
    for (const auto& g : m_customGroups)
    {
        existing.insert(g.name);
    }
    for (int i = 1; i <= 999; ++i)
    {
        std::wstring cand = L"\u81ea\u5b9a\u4e49\u5206\u7ec4 " + std::to_wstring(i); // 自定义分组 N
        if (existing.find(cand) == existing.end())
        {
            return cand;
        }
    }
    return L"\u65b0\u5206\u7ec4"; // 新分组
}

const CustomGroupDef* WindowStateManager::FindCustomGroup(const std::wstring& groupId) const
{
    for (const auto& g : m_customGroups)
    {
        if (g.id == groupId)
        {
            return &g;
        }
    }
    return nullptr;
}

std::wstring WindowStateManager::CreateCustomGroup(const std::wstring& name)
{
    std::wstring clean = TrimStr(name);
    if (clean.empty())
    {
        clean = SuggestNewGroupName();
    }
    const std::wstring id = L"cg_" + std::to_wstring(m_nextGroupSeq++);
    m_customGroups.push_back(CustomGroupDef{ id, clean });
    return id;
}

bool WindowStateManager::RenameCustomGroup(const std::wstring& groupId, const std::wstring& newName)
{
    std::wstring clean = TrimStr(newName);
    if (clean.empty()) return false;
    for (auto& g : m_customGroups)
    {
        if (g.id == groupId)
        {
            g.name = clean;
            return true;
        }
    }
    return false;
}

bool WindowStateManager::DissolveCustomGroup(const std::wstring& groupId)
{
    bool found = false;
    for (auto& kv : m_windows)
    {
        if (kv.second.customGroupId == groupId)
        {
            kv.second.customGroupId.clear();
            found = true;
        }
    }
    const size_t before = m_customGroups.size();
    m_customGroups.erase(
        std::remove_if(m_customGroups.begin(), m_customGroups.end(),
                       [&](const CustomGroupDef& g) { return g.id == groupId; }),
        m_customGroups.end());
    return found || m_customGroups.size() != before;
}

void WindowStateManager::AssignWindowToGroup(HWND hwnd, const std::wstring& groupId)
{
    if (!hwnd || !FindCustomGroup(groupId)) return;
    PerWindowState& st = EnsureWindow(hwnd);
    st.slot=st.priority=0; st.side=false;
    st.customGroupId = groupId;
    // Explicitly moving a window into a group makes it active in that group.
    st.stowed = false;
    st.pinned = false;
    CleanupEmptyCustomGroups();
}

void WindowStateManager::RemoveWindowFromCustomGroup(HWND hwnd)
{
    if (!hwnd) return;
    auto it = m_windows.find(KeyOf(hwnd));
    if (it == m_windows.end()) return;
    it->second.slot=0;
    it->second.customGroupId.clear();
    CleanupEmptyCustomGroups();
}

std::wstring WindowStateManager::SplitWindowToNewGroup(HWND hwnd, const std::wstring& groupName)
{
    if (!hwnd) return L"";
    const std::wstring gid = CreateCustomGroup(groupName);
    AssignWindowToGroup(hwnd, gid);
    return gid;
}

void WindowStateManager::SetWindowPinned(HWND hwnd, bool pinned)
{
    if (!hwnd) return;
    PerWindowState& st = EnsureWindow(hwnd);
    st.priority=st.slot=0;
    if (pinned)
    {
        st.pinned = true;
        st.pinOrder = m_nextOrder++;
    }
    else
    {
        st.pinned = false;
    }
}

void WindowStateManager::SetWindowStowed(HWND hwnd, bool stowed)
{
    if (!hwnd) return;
    PerWindowState& st = EnsureWindow(hwnd);
    st.side=false;st.priority=st.slot=0;
    if (stowed)
    {
        st.stowed = true;
        st.stowedOrder = m_nextOrder++;
        st.pinned = false;
    }
    else
    {
        st.stowed = false;
    }
}

void WindowStateManager::StowWindows(const std::vector<HWND>& hwnds)
{
    for (HWND h : hwnds)
    {
        SetWindowStowed(h, true);
    }
}

void WindowStateManager::UnstowAll()
{
    for (auto& kv : m_windows)
    {
        kv.second.stowed = false;
    }
}

bool WindowStateManager::IsWindowPinned(HWND hwnd) const
{
    auto it = m_windows.find(KeyOf(hwnd));
    return it != m_windows.end() && it->second.pinned;
}

bool WindowStateManager::IsWindowStowed(HWND hwnd) const
{
    auto it = m_windows.find(KeyOf(hwnd));
    return it != m_windows.end() && it->second.stowed;
}

std::wstring WindowStateManager::WindowCustomGroupId(HWND hwnd) const
{
    auto it = m_windows.find(KeyOf(hwnd));
    if (it == m_windows.end() || it->second.customGroupId.empty()) return L"";
    if (!FindCustomGroup(it->second.customGroupId)) return L"";
    return it->second.customGroupId;
}

std::wstring WindowStateManager::WindowCustomGroupName(HWND hwnd) const
{
    const std::wstring gid = WindowCustomGroupId(hwnd);
    if (gid.empty()) return L"";
    const CustomGroupDef* g = FindCustomGroup(gid);
    return g ? g->name : L"";
}

ViewModelResult WindowStateManager::BuildViewModel(std::vector<WindowInfo> resolvedWindows, bool stableOrderEnabled)
{
    ViewModelResult out;
    bindingChanged=false;

    // 1. Register any new HWNDs with stable firstSeenOrder and apply explicit
    // remembered rules only to newly seen (or PID-reused) windows.
    for (const auto& win : resolvedWindows)
    {
        auto it = m_windows.find(KeyOf(win.hwnd));
        const bool isFresh = (it == m_windows.end()) ||
                             (win.processId != 0 && it->second.lastPid != 0 && it->second.lastPid != win.processId);
        PerWindowState& st = EnsureWindow(win.hwnd, win.processId);
        if (isFresh)
        {
            if (const WindowRule* rule = FindMatchingRule(win); rule && !rule->pinOne)
            {
                if (rule->area >= 0 && rule->area <= 3)
                {
                    st.slot = 0;
                    st.side = (rule->area == 1 || rule->area == 3) ? rule->area : 0;
                    st.stowed = (rule->area != 0);
                    st.stowedOrder = st.stowed ? m_nextOrder++ : 0;
                }
                if (rule->display >= 0 && rule->display <= 2)
                {
                    st.display = rule->display;
                }
            }
        }
    }

    // Reserve just one matching window. Existing bindings survive Z-order
    // changes, tab title changes and warm panel restarts. A fresh application
    // can acquire its pin even if its initial title was a loading placeholder.
    for(const auto& rule:m_windowRules){
        if(!rule.pinOne)continue;
        bool claimed=false;
        for(const auto& item:m_windows)if(item.second.pinRule==rule.id){claimed=true;break;}
        if(claimed)continue;
        PerWindowState* chosen=nullptr;
        uint64_t earliest=UINT64_MAX;
        for(const auto& win:resolvedWindows){
            auto& st=m_windows.at(KeyOf(win.hwnd));
            if(!st.pinRule.empty()||FindMatchingRule(win)!=&rule)continue;
            if(st.stowed && WindowArea(win.hwnd)!=rule.area)continue;
            if(!st.customGroupId.empty())continue;
            uint64_t rank=win.firstActivation?win.firstActivation:UINT64_MAX;
            if(!chosen||(st.pinned&&!chosen->pinned)||
               (st.pinned==chosen->pinned&&(rank<earliest||
               (rank==earliest&&st.firstSeenOrder<chosen->firstSeenOrder)))){
                chosen=&st;earliest=rank;
            }
        }
        if(!chosen)continue;
        auto& st=*chosen;
        st.pinRule=rule.id;
        if(!st.pinned){st.pinned=true;st.pinOrder=m_nextOrder++;}
        st.priority=rule.priority;st.slot=rule.slot;
        if(rule.display>=0)st.display=rule.display;
        if(rule.area>=0){
            st.side=(rule.area==1||rule.area==3)?rule.area:0;
            st.stowed=rule.area!=0;
            if(st.stowed&&!st.stowedOrder)st.stowedOrder=m_nextOrder++;
        }
        bindingChanged=true;
    }

    // 2. Partition into pinned single-window tiles, stowed shelf windows, and active grouped windows.
    struct PinnedEntry
    {
        WindowInfo win;
        uint64_t order;
    };
    struct StowedEntry
    {
        WindowInfo win;
        uint64_t order;
    };

    std::vector<PinnedEntry> pinnedEntries;
    std::vector<StowedEntry> stowedEntries;
    std::vector<AppGroup> normalGroups;
    std::unordered_map<std::wstring, size_t> groupIdxByKey;

    for (auto& win : resolvedWindows)
    {
        const PerWindowState& st = EnsureWindow(win.hwnd, win.processId);

        if (st.pinned&&!st.stowed)
        {
            pinnedEntries.push_back(PinnedEntry{ std::move(win), st.pinOrder });
            continue;
        }
        if (st.stowed)
        {
            stowedEntries.push_back(StowedEntry{ std::move(win), st.stowedOrder });
            continue;
        }

        std::wstring gKey = win.appKey;
        std::wstring gName = win.appName;
        bool isCustom = false;
        std::wstring cgId;
        if (!st.customGroupId.empty())
        {
            if (const CustomGroupDef* cg = FindCustomGroup(st.customGroupId))
            {
                gKey = L"custom:" + cg->id;
                gName = cg->name;
                isCustom = true;
                cgId = cg->id;
            }
        }

        auto it = groupIdxByKey.find(gKey);
        if (it == groupIdxByKey.end())
        {
            AppGroup grp{};
            grp.key = gKey;
            grp.name = gName;
            grp.matchHint = win.originalAppName.empty() ? win.appName : win.originalAppName;
            grp.icon = win.icon;
            grp.isCustomGroup = isCustom;
            grp.customGroupId = cgId;
            grp.isPinned = false;
            groupIdxByKey[gKey] = normalGroups.size();
            grp.windows.push_back(std::move(win));
            normalGroups.push_back(std::move(grp));
        }
        else
        {
            normalGroups[it->second].windows.push_back(std::move(win));
        }
    }

    // 3. Assign stable first-seen order to groups and sort if enabled.
    for (const auto& grp : normalGroups)
    {
        if (m_groupFirstSeenOrder.find(grp.key) == m_groupFirstSeenOrder.end())
        {
            m_groupFirstSeenOrder[grp.key] = m_nextOrder++;
        }
    }

    if (stableOrderEnabled)
    {
        for (auto& grp : normalGroups)
        {
            std::stable_sort(grp.windows.begin(), grp.windows.end(),
                             [&](const WindowInfo& a, const WindowInfo& b) {
                                 return m_windows[KeyOf(a.hwnd)].firstSeenOrder <
                                        m_windows[KeyOf(b.hwnd)].firstSeenOrder;
                             });
            if (!grp.windows.empty())
            {
                grp.icon = grp.windows.front().icon;
            }
        }

        std::stable_sort(normalGroups.begin(), normalGroups.end(),
                         [&](const AppGroup& a, const AppGroup& b) {
                             return m_groupFirstSeenOrder[a.key] < m_groupFirstSeenOrder[b.key];
                         });
    }

    // Pinned tiles always stay in deterministic pinOrder at the very front.
    std::stable_sort(pinnedEntries.begin(), pinnedEntries.end(),
                     [](const PinnedEntry& a, const PinnedEntry& b) { return a.order < b.order; });

    out.mainGroups.reserve(pinnedEntries.size() + normalGroups.size());
    for (auto& pe : pinnedEntries)
    {
        AppGroup pg{};
        pg.key = L"pinned:" + std::to_wstring(KeyOf(pe.win.hwnd));
        pg.name = pe.win.title.empty() ? pe.win.appName : pe.win.title;
        pg.matchHint = pe.win.originalAppName.empty() ? pe.win.appName : pe.win.originalAppName;
        pg.icon = pe.win.icon;
        pg.isPinned = true;
        const std::wstring cgId = WindowCustomGroupId(pe.win.hwnd);
        if (!cgId.empty())
        {
            pg.isCustomGroup = true;
            pg.customGroupId = cgId;
        }
        pg.windows.push_back(std::move(pe.win));
        out.mainGroups.push_back(std::move(pg));
    }
    for (auto& ng : normalGroups)
    {
        out.mainGroups.push_back(std::move(ng));
    }

    // Stowed windows sorted by stowedOrder so the folded shelf also never shuffles.
    if (stableOrderEnabled)
    {
        std::stable_sort(stowedEntries.begin(), stowedEntries.end(),
                         [](const StowedEntry& a, const StowedEntry& b) { return a.order < b.order; });
    }
    out.stowedWindows.reserve(stowedEntries.size());
    for (auto& se : stowedEntries)
    {
        out.stowedWindows.push_back(std::move(se.win));
    }

    return out;
}

void WindowStateManager::SaveToIni(const std::wstring& iniPath) const
{
    if (iniPath.empty()) return;

    HANDLE f=CreateFileW(iniPath.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f!=INVALID_HANDLE_VALUE){ DWORD written;WORD bom=0xFEFF;WriteFile(f,&bom,2,&written,nullptr);CloseHandle(f); }
    // Store each section in one write. Per-field writes repeatedly rewrote
    // the entire file while dragging or pinning several windows.
    struct Section {
        std::wstring data;
        void add(const wchar_t* key,const wchar_t* value){
            data+=key; data+=L'='; data+=value; data+=L'\0';
        }
        void save(const wchar_t* name,const wchar_t* file)const{
            // data ends in NUL, c_str() contributes the second terminator.
            WritePrivateProfileSectionW(name,data.c_str(),file);
        }
    } groups,windows;
    groups.add(L"count", std::to_wstring(m_customGroups.size()).c_str());
    groups.add(L"nextSeq", std::to_wstring(m_nextGroupSeq).c_str());
    groups.add(L"nextOrder", std::to_wstring(m_nextOrder).c_str());
    for (size_t i = 0; i < m_customGroups.size(); ++i)
    {
        const std::wstring ki = L"id" + std::to_wstring(i);
        const std::wstring kn = L"name" + std::to_wstring(i);
        groups.add(ki.c_str(), m_customGroups[i].id.c_str());
        groups.add(kn.c_str(), m_customGroups[i].name.c_str());
    }

    size_t idx = 0;
    for (const auto& kv : m_windows)
    {
        const PerWindowState& st = kv.second;
        // Persist windows that have custom group, pin, stow, or pid recorded.
        if (st.customGroupId.empty() && !st.pinned && !st.stowed && !st.slot && !st.display && st.alias.empty() && st.pinRule.empty())
        {
            continue;
        }
        const std::wstring prefix = L"w" + std::to_wstring(idx++);
        auto put=[&](const wchar_t* suffix,const std::wstring& value){
            windows.add((prefix+suffix).c_str(), value.c_str());
        };
        if(!st.pinRule.empty())put(L"_pinRule",st.pinRule);
        if(st.slot)put(L"_slot",std::to_wstring(st.slot));
        if(st.priority)put(L"_priority",std::to_wstring(st.priority));
        if(st.side)put(L"_side",std::to_wstring(st.side));
        if(st.display)put(L"_display",std::to_wstring(st.display));
        if(!st.alias.empty())put(L"_alias",L":"+st.alias);
        windows.add((prefix + L"_hwnd").c_str(), std::to_wstring(kv.first).c_str());
        windows.add((prefix + L"_pid").c_str(), std::to_wstring(st.lastPid).c_str());
        windows.add((prefix + L"_group").c_str(), st.customGroupId.c_str());
        windows.add((prefix + L"_pinned").c_str(), st.pinned ? L"1" : L"0");
        windows.add((prefix + L"_pinOrder").c_str(), std::to_wstring(st.pinOrder).c_str());
        windows.add((prefix + L"_stowed").c_str(), st.stowed ? L"1" : L"0");
        windows.add((prefix + L"_stowedOrder").c_str(), std::to_wstring(st.stowedOrder).c_str());
        windows.add((prefix + L"_seen").c_str(), std::to_wstring(st.firstSeenOrder).c_str());
    }
    windows.add(L"count", std::to_wstring(idx).c_str());
    groups.save(L"CustomGroups",iniPath.c_str());
    windows.save(L"WindowStates",iniPath.c_str());
    if (!m_windowRules.empty())
    {
        Section rules;
        rules.add(L"count", std::to_wstring(m_windowRules.size()).c_str());
        rules.add(L"nextRuleSeq", std::to_wstring(m_nextRuleSeq).c_str());
        for (size_t i = 0; i < m_windowRules.size(); ++i)
        {
            const std::wstring prefix = L"r" + std::to_wstring(i);
            const auto& r = m_windowRules[i];
            rules.add((prefix + L"_id").c_str(), r.id.c_str());
            if (!r.appMatch.empty()) rules.add((prefix + L"_app").c_str(), (L":" + r.appMatch).c_str());
            if (!r.titleContains.empty()) rules.add((prefix + L"_title").c_str(), (L":" + r.titleContains).c_str());
            if(r.pinOne){
                rules.add((prefix+L"_pinOne").c_str(),L"1");
                rules.add((prefix+L"_priority").c_str(),std::to_wstring(r.priority).c_str());
                rules.add((prefix+L"_slot").c_str(),std::to_wstring(r.slot).c_str());
            }
            rules.add((prefix + L"_area").c_str(), std::to_wstring(r.area).c_str());
            rules.add((prefix + L"_display").c_str(), std::to_wstring(r.display).c_str());
        }
        rules.save(L"WindowRules", iniPath.c_str());
    }
    else
    {
        WritePrivateProfileStringW(L"WindowRules", nullptr, nullptr, iniPath.c_str());
    }
}

void WindowStateManager::LoadFromIni(const std::wstring& iniPath,
                                     const std::function<bool(HWND, DWORD)>& verifyAlivePid)
{
    Clear();
    if (iniPath.empty()) return;

    auto readU64 = [&](const wchar_t* sec, const wchar_t* key, uint64_t defVal) -> uint64_t {
        wchar_t buf[64] = {};
        GetPrivateProfileStringW(sec, key, L"", buf, ARRAYSIZE(buf), iniPath.c_str());
        if (!buf[0]) return defVal;
        try { return std::stoull(buf); }
        catch (...) { return defVal; }
    };

    const int gCount = GetPrivateProfileIntW(L"CustomGroups", L"count", 0, iniPath.c_str());
    m_nextGroupSeq = std::max<uint64_t>(1, readU64(L"CustomGroups", L"nextSeq", 1));
    m_nextOrder = std::max<uint64_t>(1, readU64(L"CustomGroups", L"nextOrder", 1));

    for (int i = 0; i < gCount && i < 1000; ++i)
    {
        wchar_t idBuf[128] = {};
        wchar_t nameBuf[256] = {};
        GetPrivateProfileStringW(L"CustomGroups", (L"id" + std::to_wstring(i)).c_str(), L"", idBuf, ARRAYSIZE(idBuf), iniPath.c_str());
        GetPrivateProfileStringW(L"CustomGroups", (L"name" + std::to_wstring(i)).c_str(), L"", nameBuf, ARRAYSIZE(nameBuf), iniPath.c_str());
        if (idBuf[0] && nameBuf[0])
        {
            m_customGroups.push_back(CustomGroupDef{ idBuf, nameBuf });
        }
    }

    const int wCount = GetPrivateProfileIntW(L"WindowStates", L"count", 0, iniPath.c_str());
    for (int i = 0; i < wCount && i < 2000; ++i)
    {
        const std::wstring prefix = L"w" + std::to_wstring(i);
        const uint64_t hwndVal = readU64(L"WindowStates", (prefix + L"_hwnd").c_str(), 0);
        const DWORD pid = static_cast<DWORD>(readU64(L"WindowStates", (prefix + L"_pid").c_str(), 0));
        if (hwndVal == 0) continue;
        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(hwndVal));
        if (!verifyAlivePid(hwnd, pid)) continue;

        PerWindowState st{};
        wchar_t grpBuf[128] = {};
        GetPrivateProfileStringW(L"WindowStates", (prefix + L"_group").c_str(), L"", grpBuf, ARRAYSIZE(grpBuf), iniPath.c_str());
        if (grpBuf[0] && FindCustomGroup(grpBuf))
        {
            st.customGroupId = grpBuf;
        }
        st.pinned = GetPrivateProfileIntW(L"WindowStates", (prefix + L"_pinned").c_str(), 0, iniPath.c_str()) != 0;
        st.pinOrder = readU64(L"WindowStates", (prefix + L"_pinOrder").c_str(), 0);
        st.stowed = GetPrivateProfileIntW(L"WindowStates", (prefix + L"_stowed").c_str(), 0, iniPath.c_str()) != 0;
        st.stowedOrder = readU64(L"WindowStates", (prefix + L"_stowedOrder").c_str(), 0);
        st.firstSeenOrder = readU64(L"WindowStates", (prefix + L"_seen").c_str(), 0);
        wchar_t bound[64]={};
        GetPrivateProfileStringW(L"WindowStates",(prefix+L"_pinRule").c_str(),L"",bound,64,iniPath.c_str());
        st.pinRule=bound;
        st.slot=int(std::min<uint64_t>(2000,readU64(L"WindowStates",(prefix+L"_slot").c_str(),0)));
        st.priority=int(std::min<uint64_t>(4,readU64(L"WindowStates",(prefix+L"_priority").c_str(),0)));
        auto area=readU64(L"WindowStates",(prefix+L"_side").c_str(),0);
        st.side=st.stowed&&(area==1||area==3)?int(area):0;
        st.display=int(std::min<uint64_t>(2,readU64(L"WindowStates",(prefix+L"_display").c_str(),0)));
        wchar_t alias[160]={};
        GetPrivateProfileStringW(L"WindowStates",(prefix+L"_alias").c_str(),L"",alias,160,iniPath.c_str());
        if(alias[0]==L':')st.alias=alias+1;
        st.lastPid = pid;
        if (st.firstSeenOrder == 0) st.firstSeenOrder = m_nextOrder++;
        m_nextOrder = std::max(m_nextOrder, std::max(st.firstSeenOrder, std::max(st.pinOrder, st.stowedOrder)) + 1);
        m_windows[static_cast<uintptr_t>(hwndVal)] = std::move(st);
    }

    const int rCount = GetPrivateProfileIntW(L"WindowRules", L"count", 0, iniPath.c_str());
    m_nextRuleSeq = std::max<uint64_t>(1, readU64(L"WindowRules", L"nextRuleSeq", 1));
    for (int i = 0; i < rCount && i < 500; ++i)
    {
        const std::wstring prefix = L"r" + std::to_wstring(i);
        wchar_t idBuf[64] = {}, appBuf[260] = {}, titleBuf[260] = {};
        GetPrivateProfileStringW(L"WindowRules", (prefix + L"_id").c_str(), L"", idBuf, ARRAYSIZE(idBuf), iniPath.c_str());
        GetPrivateProfileStringW(L"WindowRules", (prefix + L"_app").c_str(), L"", appBuf, ARRAYSIZE(appBuf), iniPath.c_str());
        GetPrivateProfileStringW(L"WindowRules", (prefix + L"_title").c_str(), L"", titleBuf, ARRAYSIZE(titleBuf), iniPath.c_str());
        const int area = GetPrivateProfileIntW(L"WindowRules", (prefix + L"_area").c_str(), -1, iniPath.c_str());
        const int disp = GetPrivateProfileIntW(L"WindowRules", (prefix + L"_display").c_str(), -1, iniPath.c_str());
        WindowRule r{};
        r.id = idBuf[0] ? std::wstring(idBuf) : (L"wr_" + std::to_wstring(m_nextRuleSeq++));
        if (appBuf[0] == L':') r.appMatch = ToLowerStr(TrimStr(appBuf + 1));
        if (titleBuf[0] == L':') r.titleContains = TrimStr(titleBuf + 1);
        r.pinOne=readU64(L"WindowRules",(prefix+L"_pinOne").c_str(),0)==1;
        r.priority=int(std::min<uint64_t>(4,readU64(L"WindowRules",(prefix+L"_priority").c_str(),0)));
        r.slot=int(std::min<uint64_t>(2000,readU64(L"WindowRules",(prefix+L"_slot").c_str(),0)));
        r.area = (area >= 0 && area <= 3) ? area : -1;
        r.display = (disp >= 0 && disp <= 2) ? disp : -1;
        if ((!r.appMatch.empty() || !r.titleContains.empty()) && (r.area >= 0 || r.display >= 0))
        {
            m_windowRules.push_back(std::move(r));
        }
    }

    for(auto& kv:m_windows)if(!kv.second.pinRule.empty()){
        auto& id=kv.second.pinRule;
        if(std::none_of(m_windowRules.begin(),m_windowRules.end(),[&](auto& r){return r.id==id&&r.pinOne;}))id.clear();
    }
    CleanupEmptyCustomGroups();
}

void WindowStateManager::LoadFromIni(const std::wstring& iniPath)
{
    LoadFromIni(iniPath, DefaultVerifyAlivePid);
}
