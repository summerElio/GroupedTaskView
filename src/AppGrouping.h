#pragma once

#include "WindowEnumerator.h"

#include <string>
#include <vector>

// A set of windows that belong to the same application group, custom cross-app
// group, or a standalone pinned single-window tile.
struct AppGroup
{
    std::wstring key; // normalized app/custom/pinned identity
    std::wstring name; // header text shown above the group
    std::wstring matchHint; // original app name, used to author rename rules
    std::wstring customGroupId; // non-empty when representing a user custom group
    bool isCustomGroup = false;
    bool isPinned = false; // standalone pinned single-window tile at the front
    HICON icon = nullptr; // representative icon (not owned)
    std::vector<WindowInfo> windows; // windows in display order
};

// Resolves the app identity of each window and clusters windows that share an
// identity into AppGroups.
class AppGrouping
{
public:
    static std::vector<WindowInfo> ResolveWindows(std::vector<WindowInfo> windows);
    static std::vector<AppGroup> Group(std::vector<WindowInfo> windows);

private:
    static void ResolveIdentity(WindowInfo& info);
    static std::wstring ResolveAumid(HWND hwnd);
    static std::wstring ExecutablePath(DWORD processId);
    static std::wstring FriendlyName(const std::wstring& exePath, const std::wstring& aumid);
    static HICON ResolveIcon(HWND hwnd, const std::wstring& exePath);
};
