#include "pch.h"
#include "TrayIcon.h"
#include "resource.h"
#include "SettingsWindow.h"
#include "Settings.h"

namespace
{
    const wchar_t TrayWindowClassName[] = L"GroupedTaskView_Tray";
    constexpr UINT WM_ATG_TRAY = WM_APP + 100;
    constexpr UINT ID_TRAY_STARTUP = 8;
    constexpr UINT ID_TRAY_EXIT = 1;
    constexpr wchar_t runPath[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr wchar_t runName[]=L"GroupedTaskView.Flora";
    std::wstring AppCommand(){
        wchar_t path[2048]={};
        GetModuleFileNameW(nullptr,path,2048);
        return L"\""+std::wstring(path)+L"\"";
    }
    bool Startup(){
        wchar_t buf[4096]={}; DWORD size=sizeof(buf);
        return RegGetValueW(HKEY_CURRENT_USER,runPath,runName,RRF_RT_REG_SZ,nullptr,buf,&size)==ERROR_SUCCESS&&AppCommand()==buf;
    }
    void ToggleStartup(HWND owner){
        auto cmd=AppCommand();
        LONG status;
        if(Startup()) status=RegDeleteKeyValueW(HKEY_CURRENT_USER,runPath,runName);
        else status=RegSetKeyValueW(HKEY_CURRENT_USER,runPath,runName,REG_SZ,cmd.c_str(),DWORD((cmd.size()+1)*sizeof(wchar_t)));
        if(status!=ERROR_SUCCESS) MessageBoxW(owner,L"未能保存登录启动设置。",L"分组任务视图",MB_OK|MB_ICONWARNING);
    }
    const UINT trayReset=RegisterWindowMessageW(L"TaskbarCreated");
    constexpr UINT ID_TRAY_TITLE = 2;
    constexpr UINT ID_TRAY_SETTINGS = 3;
    constexpr UINT ID_TRAY_OVERRIDE = 4;
    constexpr UINT ID_TRAY_OPEN_GROUPED = 5;
    constexpr UINT ID_TRAY_OPEN_NATIVE = 6;
    constexpr UINT ID_TRAY_STABLE_ORDER = 7;
}

bool TrayIcon::Create(HINSTANCE hinstance,
                      DWORD mainThreadId,
                      std::function<void()> onOpenGrouped,
                      std::function<void()> onOpenNative)
{
    m_hinstance = hinstance;
    m_mainThreadId = mainThreadId;
    m_onOpenGrouped = std::move(onOpenGrouped);
    m_onOpenNative = std::move(onOpenNative);

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = hinstance;
    wc.lpszClassName = TrayWindowClassName;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(0, TrayWindowClassName, L"", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, hinstance, this);
    if (!m_hwnd)
    {
        return false;
    }

    m_nid.cbSize = sizeof(m_nid);
    m_nid.hWnd = m_hwnd;
    m_nid.uID = 1;
    m_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    m_nid.uCallbackMessage = WM_ATG_TRAY;
    m_nid.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON));
    if (!m_nid.hIcon)
    {
        m_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    wcscpy_s(m_nid.szTip, L"\u5206\u7ec4\u4efb\u52a1\u89c6\u56fe (Win+Tab)"); // 分组任务视图 (Win+Tab)
    return Shell_NotifyIconW(NIM_ADD, &m_nid) == TRUE;
}

TrayIcon::~TrayIcon()
{
    if (m_hwnd)
    {
        Shell_NotifyIconW(NIM_DELETE, &m_nid);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

LRESULT CALLBACK TrayIcon::WndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* self = (msg == WM_NCCREATE)
                     ? reinterpret_cast<TrayIcon*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams)
                     : reinterpret_cast<TrayIcon*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE)
    {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->WndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayIcon::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if(msg==trayReset){Shell_NotifyIconW(NIM_ADD,&m_nid);return 0;}
    switch (msg)
    {
    case WM_ATG_TRAY:
        if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU)
        {
            ShowMenu();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case ID_TRAY_OPEN_GROUPED:
            if (m_onOpenGrouped) m_onOpenGrouped();
            break;
        case ID_TRAY_OPEN_NATIVE:
            if (m_onOpenNative) m_onOpenNative();
            break;
        case ID_TRAY_STABLE_ORDER:
            Settings::SetStableOrder(!Settings::StableOrder());
            break;
        case ID_TRAY_OVERRIDE:
            Settings::SetOverrideSystemTaskView(!Settings::OverrideSystemTaskView());
            break;
        case ID_TRAY_STARTUP: ToggleStartup(hwnd);break;
        case ID_TRAY_SETTINGS:
            ShowSettingsWindow(m_hinstance);
            break;
        case ID_TRAY_EXIT:
            PostThreadMessageW(m_mainThreadId, WM_QUIT, 0, 0);
            break;
        default:
            break;
        }
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void TrayIcon::ShowMenu()
{
    POINT pt;
    GetCursorPos(&pt);

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, ID_TRAY_TITLE,
                L"\u5206\u7ec4\u4efb\u52a1\u89c6\u56fe\uff08\u8fd0\u884c\u4e2d\uff09"); // 分组任务视图（运行中）
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_GROUPED,
                L"\u6253\u5f00\u5206\u7ec4\u4efb\u52a1\u89c6\u56fe (Win+Tab)"); // 打开分组任务视图 (Win+Tab)
    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_NATIVE,
                L"\u6253\u5f00\u539f\u751f\u4efb\u52a1\u89c6\u56fe (Win+Shift+Tab)"); // 打开原生任务视图 (Win+Shift+Tab)
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (Settings::StableOrder() ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_STABLE_ORDER,
                L"\u4fdd\u6301\u7a97\u53e3\u4e0e\u5206\u7ec4\u7a33\u5b9a\u987a\u5e8f"); // 保持窗口与分组稳定顺序
    AppendMenuW(menu, MF_STRING | (Settings::OverrideSystemTaskView() ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_OVERRIDE,
                L"\u63a5\u7ba1\u4efb\u52a1\u680f\u539f\u751f\u5165\u53e3\uff08\u9ed8\u8ba4\u5173\u95ed\uff09"); // 接管任务栏原生入口（默认关闭）
    AppendMenuW(menu,MF_STRING|(Startup()?MF_CHECKED:MF_UNCHECKED),ID_TRAY_STARTUP,L"登录时自动启动");
    AppendMenuW(menu, MF_STRING, ID_TRAY_SETTINGS,
                L"\u8bbe\u7f6e\u2026"); // 设置…
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT,
                L"\u9000\u51fa\uff08\u6062\u590d\u539f Win+Tab\uff09"); // 退出（恢复原 Win+Tab）

    SetForegroundWindow(m_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, m_hwnd, nullptr);
    PostMessageW(m_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}
