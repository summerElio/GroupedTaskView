#pragma once

#include <Windows.h>
#include <string>

// Shows a sleek, dark, Chinese modal text-input dialog centered over `owner`
// (or the active monitor). Returns true and fills `outText` when the user
// confirms (Enter or 确定), or false on Cancel / Esc.
bool ShowChineseInputDialog(HINSTANCE hinstance,
                            HWND owner,
                            const std::wstring& title,
                            const std::wstring& prompt,
                            const std::wstring& initialValue,
                            std::wstring& outText);
