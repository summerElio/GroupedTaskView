#pragma once

#include <Windows.h>
#include <shellapi.h>
#include <functional>

// A minimal notification-area (system tray) icon with Chinese menu.
// Gives the user quick access to the grouped view, native Task View, settings,
// and graceful exit (which restores the original Win+Tab shortcut).
class TrayIcon
{
public:
    bool Create(HINSTANCE hinstance,
                DWORD mainThreadId,
                std::function<void()> onOpenGrouped = {},
                std::function<void()> onOpenNative = {});
    ~TrayIcon();

private:
    static LRESULT CALLBACK WndProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
    void ShowMenu();

    HINSTANCE m_hinstance = nullptr;
    DWORD m_mainThreadId = 0;
    HWND m_hwnd = nullptr;
    NOTIFYICONDATAW m_nid{};
    std::function<void()> m_onOpenGrouped;
    std::function<void()> m_onOpenNative;
};
