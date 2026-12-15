#include "pch.h"

#include "AltTabGrouped.h"
#include "Settings.h"
#include "TrayIcon.h"

#include <shellapi.h>
#include <fstream>

// GroupedTaskView - a standalone Win+Tab replacement that shows a clean,
// full-screen grouped thumbnail panel with per-window custom grouping, pinning,
// low-frequency folded shelf, stable ordering, and Chinese UI.

const wchar_t kInstanceMutex[] = L"Local\\GroupedTaskView_SingleInstance";

namespace
{
    void WriteVerifyReport(const std::wstring& path,
                           bool hookOk,
                           bool trayOk,
                           bool stableDefault,
                           bool overrideDefault)
    {
        if (path.empty()) return;
        std::ofstream f(path.c_str(), std::ios::out | std::ios::trunc);
        if (!f) return;
        f << "hook_installed=" << (hookOk ? "1" : "0") << "\n";
        f << "tray_created=" << (trayOk ? "1" : "0") << "\n";
        f << "stable_order_default=" << (stableDefault ? "1" : "0") << "\n";
        f << "override_taskview_default=" << (overrideDefault ? "1" : "0") << "\n";
    }
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int)
{
    bool selftest = false;
    bool verifyInit = false;
    std::wstring configPath;
    std::wstring verifyOutPath;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring a = argv[i];
            if (a == L"--selftest" || a == L"selftest")
            {
                selftest = true;
            }
            else if (a == L"--verify-init")
            {
                verifyInit = true;
            }
            else if (a == L"--config" && i + 1 < argc)
            {
                configPath = argv[++i];
            }
            else if (a == L"--verify-out" && i + 1 < argc)
            {
                verifyOutPath = argv[++i];
            }
        }
        LocalFree(argv);
    }

    if (!configPath.empty())
    {
        Settings::SetCustomPath(configPath);
    }

    // Single instance (skip global mutex conflict during isolated --verify-init).
    HANDLE mutex = nullptr;
    if (!verifyInit)
    {
        mutex = CreateMutexW(nullptr, TRUE, kInstanceMutex);
        if (mutex && GetLastError() == ERROR_ALREADY_EXISTS)
        {
            CloseHandle(mutex);
            return 0;
        }
    }

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    const bool gdiOk = (Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr) == Gdiplus::Ok);

    const DWORD mainThreadId = GetCurrentThreadId();
    int exitCode = 0;

    if (gdiOk)
    {
        AltTabGrouped app(hInstance, mainThreadId);

        TrayIcon tray;
        const bool trayOk = tray.Create(
            hInstance,
            mainThreadId,
            [&app]() { app.ToggleOverlay(); },
            [&app]() { app.OpenNativeTaskView(); });

        if (verifyInit)
        {
            const bool hookOk = app.IsHookInstalled();
            const bool stableDef = Settings::StableOrder();
            const bool overrideDef = Settings::OverrideSystemTaskView();
            WriteVerifyReport(verifyOutPath, hookOk, trayOk, stableDef, overrideDef);
            exitCode = (hookOk && trayOk && stableDef && !overrideDef) ? 0 : 2;
        }
        else
        {
            if (selftest)
            {
                app.ShowForSelfTest();
            }

            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0)
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
    else
    {
        exitCode = 1;
    }

    if (gdiplusToken)
    {
        Gdiplus::GdiplusShutdown(gdiplusToken);
    }
    CoUninitialize();
    if (mutex)
    {
        CloseHandle(mutex);
    }
    return exitCode;
}
