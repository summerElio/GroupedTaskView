#pragma once

#include "TaskView.h"

#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <thread>

// Core controller for the grouped Task View. It installs a low-level keyboard
// hook to intercept Win+Tab before the shell opens the built-in Task View, and
// toggles a full-screen, app-grouped overlay (TaskView) in its place.
// Win+Shift+Tab (and tray/overlay menu entries) open the native Windows Task View.
class AltTabGrouped
{
public:
    AltTabGrouped(HINSTANCE hinstance, DWORD mainThreadId);
    ~AltTabGrouped();

    AltTabGrouped(const AltTabGrouped&) = delete;
    AltTabGrouped& operator=(const AltTabGrouped&) = delete;

    // Opens or closes the grouped overlay (callable from tray menu / self-test).
    void ToggleOverlay();
    void ShowForSelfTest();

    // Closes our overlay (if open) and invokes the native Windows Task View.
    void OpenNativeTaskView();

    // True if the low-level Win+Tab keyboard hook is currently installed.
    bool IsHookInstalled() const { return m_keyboardHook != nullptr; }

private:
    static LRESULT CALLBACK KeyboardHookProc(int code, WPARAM wParam, LPARAM lParam);
    bool HandleKey(WPARAM message, const KBDLLHOOKSTRUCT& info); // returns true to swallow

    static LRESULT CALLBACK ControlWndProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT ControlWndProc(HWND, UINT, WPARAM, LPARAM);

    void HookThreadMain(); // owns the keyboard hook + its message pump
    static void SuppressStartMenu();

    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD);
    void OnForegroundChanged(HWND hwnd);

    HINSTANCE m_hinstance = nullptr;
    DWORD m_mainThreadId = 0;
    HWND m_controlWnd = nullptr;

    std::thread m_hookThread;
    DWORD m_hookThreadId = 0;
    HHOOK m_keyboardHook = nullptr;
    HWINEVENTHOOK m_winEventHook = nullptr;
    HANDLE m_hookReady = nullptr;

    TaskView m_taskView;
    bool m_winDown = false;
    std::atomic<uint64_t> m_bypassOverrideUntil{ 0 };

    static AltTabGrouped* s_instance;
};
