#include "pch.h"
#include "AltTabGrouped.h"
#include "Logging.h"
#include "Settings.h"

#include <shellapi.h>

namespace
{
    const wchar_t ControlWindowClassName[] = L"GroupedTaskView_Control";

    enum ControlMessage : UINT
    {
        WM_ATG_TOGGLE = WM_APP + 1,
        WM_ATG_OVERRIDE = WM_APP + 2,
        WM_ATG_OPEN_NATIVE = WM_APP + 3,
        WM_ATG_RECENT = WM_APP + 4,
    };

    // True if `hwnd` is the shell's built-in Task View window (English or Chinese Win10/11).
    bool IsSystemTaskView(HWND hwnd)
    {
        wchar_t cls[128] = {};
        GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
        if (wcscmp(cls, L"MultitaskingViewFrame") == 0)
        {
            return true;
        }
        if (wcscmp(cls, L"XamlExplorerHostIslandWindow") == 0)
        {
            wchar_t title[128] = {};
            GetWindowTextW(hwnd, title, ARRAYSIZE(title));
            return wcsstr(title, L"Task View") != nullptr ||
                   wcsstr(title, L"\u4efb\u52a1\u89c6\u56fe") != nullptr; // 任务视图
        }
        return false;
    }

    void TriggerNativeTaskViewShell()
    {
        // Primary: invoke Windows Shell's official Window Switcher / Task View CLSID.
        // This works cleanly even if Win or Shift keys are physically still held.
        HINSTANCE res = ShellExecuteW(nullptr, L"open", L"explorer.exe",
                                      L"shell:::{3080F90E-D7AD-11D9-BD98-0000947B0257}",
                                      nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) > 32)
        {
            return;
        }

        // Fallback: inject Win+Tab (tagged events pass through our own keyboard hook).
        INPUT inputs[6] = {};
        int idx = 0;
        if (GetAsyncKeyState(VK_LSHIFT) & 0x8000)
        {
            inputs[idx].type = INPUT_KEYBOARD;
            inputs[idx].ki.wVk = VK_LSHIFT;
            inputs[idx].ki.dwFlags = KEYEVENTF_KEYUP;
            ++idx;
        }
        if (GetAsyncKeyState(VK_RSHIFT) & 0x8000)
        {
            inputs[idx].type = INPUT_KEYBOARD;
            inputs[idx].ki.wVk = VK_RSHIFT;
            inputs[idx].ki.dwFlags = KEYEVENTF_KEYUP;
            ++idx;
        }
        inputs[idx].type = INPUT_KEYBOARD;
        inputs[idx].ki.wVk = VK_LWIN;
        ++idx;
        inputs[idx].type = INPUT_KEYBOARD;
        inputs[idx].ki.wVk = VK_TAB;
        ++idx;
        inputs[idx].type = INPUT_KEYBOARD;
        inputs[idx].ki.wVk = VK_TAB;
        inputs[idx].ki.dwFlags = KEYEVENTF_KEYUP;
        ++idx;
        inputs[idx].type = INPUT_KEYBOARD;
        inputs[idx].ki.wVk = VK_LWIN;
        inputs[idx].ki.dwFlags = KEYEVENTF_KEYUP;
        ++idx;
        for(int n=0;n<idx;n++)inputs[n].ki.dwExtraInfo=0x47545631;
        SendInput(static_cast<UINT>(idx), inputs, sizeof(INPUT));
    }
}

AltTabGrouped* AltTabGrouped::s_instance = nullptr;

AltTabGrouped::AltTabGrouped(HINSTANCE hinstance, DWORD mainThreadId) :
    m_hinstance(hinstance), m_mainThreadId(mainThreadId)
{
    s_instance = this;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = ControlWndProcStatic;
    wc.hInstance = hinstance;
    wc.lpszClassName = ControlWindowClassName;
    RegisterClassExW(&wc);
    m_controlWnd = CreateWindowExW(0, ControlWindowClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hinstance, this);

    m_taskView.Initialize(hinstance);
    m_taskView.SetNativeTaskViewCallback([this]() { OpenNativeTaskView(); });

    // Run the hook on a dedicated thread; wait until it is installed.
    m_hookReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_hookThread = std::thread(&AltTabGrouped::HookThreadMain, this);
    if (m_hookReady)
    {
        WaitForSingleObject(m_hookReady, 5000);
    }
}

void AltTabGrouped::HookThreadMain()
{
    m_hookThreadId = GetCurrentThreadId();

    m_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardHookProc, m_hinstance, 0);
    if (!m_keyboardHook)
    {
        Logger::error(L"Failed to install the low-level keyboard hook for AltTabGrouped");
    }
    else
    {
        Logger::info(L"AltTabGrouped keyboard hook installed (Win+Tab) on dedicated thread");
    }

    m_winEventHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                     nullptr, WinEventProc, 0, 0,
                                     WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    if (m_hookReady)
    {
        SetEvent(m_hookReady);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (m_winEventHook)
    {
        UnhookWinEvent(m_winEventHook);
        m_winEventHook = nullptr;
    }
    if (m_keyboardHook)
    {
        UnhookWindowsHookEx(m_keyboardHook);
        m_keyboardHook = nullptr;
    }
}

void CALLBACK AltTabGrouped::WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG, LONG, DWORD, DWORD)
{
    if (event == EVENT_SYSTEM_FOREGROUND && hwnd && s_instance)
    {
        s_instance->OnForegroundChanged(hwnd);
    }
}

void AltTabGrouped::OnForegroundChanged(HWND hwnd)
{
    DWORD pid=0;
    if(GetWindowThreadProcessId(hwnd,&pid)&&pid!=GetCurrentProcessId())
        PostMessageW(m_controlWnd,WM_ATG_RECENT,WPARAM(hwnd),LPARAM(pid));
    if (GetTickCount64() < m_bypassOverrideUntil.load())
    {
        return;
    }
    if (!IsSystemTaskView(hwnd) || !Settings::OverrideSystemTaskView())
    {
        return;
    }

    INPUT esc[2] = {};
    esc[0].type = INPUT_KEYBOARD;
    esc[0].ki.wVk = VK_ESCAPE;
    esc[1].type = INPUT_KEYBOARD;
    esc[1].ki.wVk = VK_ESCAPE;
    esc[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(ARRAYSIZE(esc), esc, sizeof(INPUT));

    PostMessageW(m_controlWnd, WM_ATG_OVERRIDE, 0, 0);
}

AltTabGrouped::~AltTabGrouped()
{
    m_taskView.Close();
    if (m_hookThreadId)
    {
        PostThreadMessageW(m_hookThreadId, WM_QUIT, 0, 0);
    }
    if (m_hookThread.joinable())
    {
        m_hookThread.join();
    }
    if (m_hookReady)
    {
        CloseHandle(m_hookReady);
        m_hookReady = nullptr;
    }
    if (m_controlWnd)
    {
        DestroyWindow(m_controlWnd);
        m_controlWnd = nullptr;
    }
    s_instance = nullptr;
}

LRESULT CALLBACK AltTabGrouped::KeyboardHookProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && s_instance)
    {
        const auto* info = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (info->dwExtraInfo != 0x47545631)
        {
            if (s_instance->HandleKey(wParam, *info))
            {
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

bool AltTabGrouped::HandleKey(WPARAM message, const KBDLLHOOKSTRUCT& info)
{
    const bool keyDown = (message == WM_KEYDOWN || message == WM_SYSKEYDOWN);
    const bool keyUp = (message == WM_KEYUP || message == WM_SYSKEYUP);

    if (info.vkCode == VK_LWIN || info.vkCode == VK_RWIN)
    {
        if (keyDown)
        {
            m_winDown = true;
        }
        else if (keyUp)
        {
            m_winDown = false;
        }
        return false;
    }

    static bool toggled=false;
    if(keyUp&&info.vkCode==VK_TAB){bool was=toggled;toggled=false;return was;}
    if (keyDown && info.vkCode == VK_TAB && m_winDown)
    {
        const bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool altDown = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        if (ctrlDown || altDown)
        {
            return false;
        }

        if(toggled)return true;
        toggled=true;
        const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        if (shiftDown)
        {
            // Win+Shift+Tab opens the native Windows Task View directly.
            PostMessageW(m_controlWnd, WM_ATG_OPEN_NATIVE, 0, 0);
            SuppressStartMenu();
            return true;
        }

        // Win+Tab toggles our grouped Task View instead of the shell's.
        PostMessageW(m_controlWnd, WM_ATG_TOGGLE, 0, 0);
        SuppressStartMenu();
        return true;
    }

    return false;
}

void AltTabGrouped::SuppressStartMenu()
{
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = 0xFF;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = 0xFF;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(ARRAYSIZE(inputs), inputs, sizeof(INPUT));
}

void AltTabGrouped::ToggleOverlay()
{
    if (m_controlWnd)
    {
        PostMessageW(m_controlWnd, WM_ATG_TOGGLE, 0, 0);
    }
}

void AltTabGrouped::ShowForSelfTest()
{
    ToggleOverlay();
}

void AltTabGrouped::OpenNativeTaskView()
{
    if (m_controlWnd)
    {
        PostMessageW(m_controlWnd, WM_ATG_OPEN_NATIVE, 0, 0);
    }
}

LRESULT CALLBACK AltTabGrouped::ControlWndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* self = (msg == WM_NCCREATE)
                     ? reinterpret_cast<AltTabGrouped*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams)
                     : reinterpret_cast<AltTabGrouped*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE)
    {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->ControlWndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT AltTabGrouped::ControlWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_ATG_RECENT:
        m_taskView.Remember(HWND(wParam),DWORD(lParam));
        return 0;
    case WM_ATG_TOGGLE:
        m_taskView.Toggle();
        return 0;
    case WM_ATG_OVERRIDE:
        if (!m_taskView.Visible())
        {
            m_taskView.Toggle();
        }
        return 0;
    case WM_ATG_OPEN_NATIVE:
        if (m_taskView.Visible())
        {
            m_taskView.Close();
        }
        m_bypassOverrideUntil.store(GetTickCount64() + 2000);
        TriggerNativeTaskViewShell();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}
