#include "pch.h"
#include "InputDialog.h"
#include "resource.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>

namespace
{
    const wchar_t kInputDlgClass[] = L"GroupedTaskView_InputDialog";

    enum : int
    {
        ID_INPUT_EDIT = 2001,
        ID_INPUT_OK = 2002,
        ID_INPUT_CANCEL = 2003,
    };

    const COLORREF kBgRef = RGB(247,250,254);
    const COLORREF kEditBgRef = RGB(255,255,255);
    const COLORREF kTextRef = RGB(25,43,64);
    const COLORREF kMutedRef = RGB(71,90,114);

    struct InputDlgState
    {
        std::wstring prompt;
        std::wstring initialValue;
        std::wstring result;
        bool accepted = false;
        bool done = false;
        HWND hwnd = nullptr;
        HWND edit = nullptr;
        HWND btnOk = nullptr;
        HWND btnCancel = nullptr;
        HFONT font = nullptr;
        HBRUSH bgBrush = nullptr;
        HBRUSH editBrush = nullptr;
        UINT dpi = 96;
    };

    int Scale(UINT dpi, int v) { return MulDiv(v, static_cast<int>(dpi), 96); }

    std::wstring TrimText(std::wstring s)
    {
        const auto b = s.find_first_not_of(L" \t\r\n");
        if (b == std::wstring::npos) return L"";
        const auto e = s.find_last_not_of(L" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    std::wstring ReadEdit(HWND edit)
    {
        const int n = GetWindowTextLengthW(edit);
        std::wstring s(n, L'\0');
        if (n > 0) GetWindowTextW(edit, s.data(), n + 1);
        return s;
    }

    void AcceptDialog(InputDlgState* st)
    {
        std::wstring val = TrimText(ReadEdit(st->edit));
        if (val.empty())
        {
            MessageBeep(MB_OK);
            SetFocus(st->edit);
            return;
        }
        st->result = val;
        st->accepted = true;
        st->done = true;
        DestroyWindow(st->hwnd);
    }

    void CancelDialog(InputDlgState* st)
    {
        st->accepted = false;
        st->done = true;
        DestroyWindow(st->hwnd);
    }

    LRESULT CALLBACK InputEditSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref)
    {
        auto* st = reinterpret_cast<InputDlgState*>(ref);
        if (msg == WM_GETDLGCODE) return DLGC_WANTALLKEYS | DefSubclassProc(hwnd, msg, wParam, lParam);
        if (msg == WM_KEYDOWN)
        {
            if (wParam == VK_RETURN) { AcceptDialog(st); return 0; }
            if (wParam == VK_ESCAPE) { CancelDialog(st); return 0; }
        }
        if (msg == WM_CHAR && (wParam == L'\r' || wParam == 27)) return 0;
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    LRESULT CALLBACK InputDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        auto* st = (msg == WM_NCCREATE)
                       ? reinterpret_cast<InputDlgState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams)
                       : reinterpret_cast<InputDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE)
        {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        }
        if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

        switch (msg)
        {
        case WM_CREATE:
        {
            st->hwnd = hwnd;
            st->dpi = GetDpiForWindow(hwnd);
            if (st->dpi == 0) st->dpi = 96;

            const BOOL dark = FALSE;
            DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
            const COLORREF caption = RGB(247,250,254);
            DwmSetWindowAttribute(hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof(caption));

            st->bgBrush = CreateSolidBrush(kBgRef);
            st->editBrush = CreateSolidBrush(kEditBgRef);
            st->font = CreateFontW(-Scale(st->dpi, 15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

            HINSTANCE hi = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));
            const int pad = Scale(st->dpi, 20);
            const int w = Scale(st->dpi, 360);

            st->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st->initialValue.c_str(),
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                       pad, Scale(st->dpi, 48), w - 2 * pad, Scale(st->dpi, 32),
                                       hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_INPUT_EDIT)), hi, nullptr);

            const int btnW = Scale(st->dpi, 88);
            const int btnH = Scale(st->dpi, 32);
            const int btnY = Scale(st->dpi, 98);
            st->btnOk = CreateWindowExW(0, L"BUTTON", L"\u786e\u5b9a", // 确定
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                        w - pad - btnW * 2 - Scale(st->dpi, 10), btnY, btnW, btnH,
                                        hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_INPUT_OK)), hi, nullptr);
            st->btnCancel = CreateWindowExW(0, L"BUTTON", L"\u53d6\u6d88", // 取消
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                            w - pad - btnW, btnY, btnW, btnH,
                                            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_INPUT_CANCEL)), hi, nullptr);

            SendMessageW(st->edit, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            SendMessageW(st->btnOk, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            SendMessageW(st->btnCancel, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            SendMessageW(st->edit, EM_SETLIMITTEXT, 64, 0);
            SetWindowSubclass(st->edit, InputEditSubclass, 1, reinterpret_cast<DWORD_PTR>(st));
            return 0;
        }

        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(dc, &rc, st->bgBrush);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, kTextRef);
            HFONT oldF = static_cast<HFONT>(SelectObject(dc, st->font));
            RECT tr{ Scale(st->dpi, 20), Scale(st->dpi, 16), rc.right - Scale(st->dpi, 20), Scale(st->dpi, 42) };
            DrawTextW(dc, st->prompt.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(dc, oldF);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, kTextRef);
            SetBkColor(dc, kEditBgRef);
            return reinterpret_cast<LRESULT>(st->editBrush);
        }

        case WM_COMMAND:
        {
            const int id = LOWORD(wParam);
            if (id == ID_INPUT_OK) { AcceptDialog(st); return 0; }
            if (id == ID_INPUT_CANCEL) { CancelDialog(st); return 0; }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) { CancelDialog(st); return 0; }
            if (wParam == VK_RETURN) { AcceptDialog(st); return 0; }
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        case WM_CLOSE:
            CancelDialog(st);
            return 0;

        case WM_DESTROY:
            if (st->edit) RemoveWindowSubclass(st->edit, InputEditSubclass, 1);
            if (st->font) { DeleteObject(st->font); st->font = nullptr; }
            if (st->bgBrush) { DeleteObject(st->bgBrush); st->bgBrush = nullptr; }
            if (st->editBrush) { DeleteObject(st->editBrush); st->editBrush = nullptr; }
            st->done = true;
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }
}

bool ShowChineseInputDialog(HINSTANCE hinstance,
                            HWND owner,
                            const std::wstring& title,
                            const std::wstring& prompt,
                            const std::wstring& initialValue,
                            std::wstring& outText)
{
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    static bool registered = false;
    if (!registered)
    {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = InputDlgProc;
        wc.hInstance = hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kInputDlgClass;
        wc.hIcon = LoadIconW(hinstance, MAKEINTRESOURCEW(IDI_APPICON));
        RegisterClassExW(&wc);
        registered = true;
    }

    InputDlgState st{};
    st.prompt = prompt;
    st.initialValue = initialValue;

    const DPI_AWARENESS_CONTEXT prev = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
    HWND dlg = CreateWindowExW(exStyle, kInputDlgClass, title.c_str(), style,
                               CW_USEDEFAULT, CW_USEDEFAULT, 360, 180,
                               owner, nullptr, hinstance, &st);
    if (!dlg)
    {
        if (prev) SetThreadDpiAwarenessContext(prev);
        return false;
    }

    UINT dpi = GetDpiForWindow(dlg);
    if (dpi == 0) dpi = 96;
    RECT cr{ 0, 0, Scale(dpi, 360), Scale(dpi, 148) };
    AdjustWindowRectExForDpi(&cr, style, FALSE, exStyle, dpi);
    const int winW = cr.right - cr.left;
    const int winH = cr.bottom - cr.top;

    HMONITOR mon = MonitorFromWindow(owner ? owner : dlg, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    const int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - winW) / 2;
    const int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - winH) / 2;
    SetWindowPos(dlg, HWND_TOPMOST, x, y, winW, winH, SWP_SHOWWINDOW);

    if (owner) EnableWindow(owner, FALSE);
    SetForegroundWindow(dlg);
    SetFocus(st.edit);
    SendMessageW(st.edit, EM_SETSEL, 0, -1);

    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (owner)
    {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
        SetFocus(owner);
    }

    if (prev) SetThreadDpiAwarenessContext(prev);

    if (st.accepted)
    {
        outText = st.result;
        return true;
    }
    return false;
}
