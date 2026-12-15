#pragma once

#include <string>
#include <vector>

// A user-defined grouping rule. Any window whose app identity (executable path /
// AppUserModelID) or app name contains `match` (case-insensitive) is placed in a
// group named `name`. One rule with a unique match renames a single app's group;
// several rules sharing the same `name` merge those apps into one group.
struct GroupRule
{
    std::wstring match;
    std::wstring name;
};

namespace Settings
{
    void SetCustomPath(const std::wstring& path);
    std::wstring FilePath(); // %LOCALAPPDATA%\GroupedTaskView\settings.ini (or custom override)

    std::vector<GroupRule> LoadRules();
    void SaveRules(const std::vector<GroupRule>& rules);

    // When true, the grouped overlay also replaces the system Task View when it
    // is opened by means other than the Win+Tab keyboard shortcut (the taskbar
    // Task View button, the touch edge-swipe gesture, etc.). Defaults to false
    // so the taskbar native Task View entry remains intact.
    bool OverrideSystemTaskView();
    void SetOverrideSystemTaskView(bool enabled);

    // When true (default), windows and groups preserve first-seen stable order
    // instead of reshuffling every time the user switches windows.
    bool StableOrder();
    void SetStableOrder(bool enabled);

    // If a rule matches, fills outKey (a merge key) and outName and returns true.
    bool ApplyRules(const std::vector<GroupRule>& rules,
                    const std::wstring& identity,
                    const std::wstring& appName,
                    std::wstring& outKey,
                    std::wstring& outName);
}
