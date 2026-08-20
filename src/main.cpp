#ifndef UNICODE
#define UNICODE
#endif

#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "resource.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwctype>
#include <initializer_list>
#include <iterator>
#include <string>
#include <vector>

namespace {

constexpr DWORD DEFAULT_LONG_PRESS_THRESHOLD_MS = 250;
constexpr DWORD MIN_LONG_PRESS_THRESHOLD_MS = 50;
constexpr DWORD MAX_LONG_PRESS_THRESHOLD_MS = 2000;

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT TRAY_UID = 1;

constexpr UINT IDM_TOGGLE_ENABLED = 1001;
constexpr UINT IDM_ACTION_SHIFT = 1101;
constexpr UINT IDM_ACTION_CTRL_SPACE = 1102;
constexpr UINT IDM_ACTION_WIN_SPACE = 1103;
constexpr UINT IDM_THRESHOLD_200 = 1201;
constexpr UINT IDM_THRESHOLD_250 = 1202;
constexpr UINT IDM_THRESHOLD_300 = 1203;
constexpr UINT IDM_THRESHOLD_500 = 1204;
constexpr UINT IDM_TOGGLE_AUTOSTART = 1301;
constexpr UINT IDM_TOGGLE_EXPLORER_FINDER_KEYS = 1401;
constexpr UINT IDM_SETTINGS = 1501;
constexpr UINT IDM_EXIT = 1502;

constexpr UINT IDC_SETTINGS_MASTER = 2001;
constexpr UINT IDC_FINDER_RENAME = 2010;
constexpr UINT IDC_FINDER_OPEN = 2011;
constexpr UINT IDC_FINDER_PARENT = 2012;
constexpr UINT IDC_FINDER_BACK = 2013;
constexpr UINT IDC_FINDER_FORWARD = 2014;
constexpr UINT IDC_FINDER_PROPERTIES = 2015;
constexpr UINT IDC_FINDER_DELETE = 2016;
constexpr UINT IDC_FINDER_NEW_FOLDER = 2017;
constexpr UINT IDC_FINDER_COPY = 2018;
constexpr UINT IDC_FINDER_PASTE = 2019;
constexpr UINT IDC_FINDER_CUT = 2020;
constexpr UINT IDC_FINDER_SELECT_ALL = 2021;
constexpr UINT IDC_FINDER_UNDO = 2022;
constexpr UINT IDC_FINDER_REDO = 2023;
constexpr UINT IDC_FINDER_CLOSE = 2024;
constexpr UINT IDC_FINDER_QUIT = 2025;
constexpr UINT IDC_FINDER_MINIMIZE = 2026;
constexpr UINT IDC_FINDER_SWITCH_NEXT = 2027;
constexpr UINT IDC_FINDER_SWITCH_PREVIOUS = 2028;
constexpr UINT IDC_SETTINGS_CLOSE = 2099;

enum class ShortPressAction {
    Shift,
    CtrlSpace,
    WinSpace,
};

struct AppConfig {
    bool enabled = true;
    DWORD longPressThresholdMs = DEFAULT_LONG_PRESS_THRESHOLD_MS;
    ShortPressAction shortPressAction = ShortPressAction::Shift;
    bool explorerFinderKeysEnabled = true;
    bool explorerRenameEnabled = true;
    bool explorerOpenEnabled = true;
    bool explorerParentEnabled = true;
    bool explorerBackEnabled = true;
    bool explorerForwardEnabled = true;
    bool explorerPropertiesEnabled = true;
    bool explorerDeleteEnabled = true;
    bool explorerNewFolderEnabled = true;
    bool explorerCopyEnabled = true;
    bool explorerPasteEnabled = true;
    bool explorerCutEnabled = true;
    bool explorerSelectAllEnabled = true;
    bool explorerUndoEnabled = true;
    bool explorerRedoEnabled = true;
    bool explorerCloseEnabled = true;
    bool explorerQuitEnabled = true;
    bool explorerMinimizeEnabled = true;
    bool explorerSwitchNextEnabled = true;
    bool explorerSwitchPreviousEnabled = true;
};

AppConfig g_config;
HINSTANCE g_instance = nullptr;
HWND g_hwnd = nullptr;
HWND g_settingsHwnd = nullptr;
HHOOK g_keyboardHook = nullptr;
HANDLE g_singleInstanceMutex = nullptr;
UINT g_taskbarCreatedMessage = 0;

bool g_capsIsDown = false;
ULONGLONG g_capsDownTick = 0;
bool g_explorerCommandDown = false;
bool g_explorerAltPassthrough = false;
std::array<bool, 256> g_suppressedKeyUps{};
bool g_comInitialized = false;

std::wstring GetModulePath() {
    std::vector<wchar_t> buffer(MAX_PATH);

    while (true) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return L"";
        }

        if (length < buffer.size() - 1) {
            return std::wstring(buffer.data(), length);
        }

        buffer.resize(buffer.size() * 2);
    }
}

std::wstring GetDirectoryName(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return L".";
    }

    return path.substr(0, pos);
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) {
        return name;
    }

    const wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') {
        return dir + name;
    }

    return dir + L"\\" + name;
}

std::wstring GetConfigPath() {
    return JoinPath(GetDirectoryName(GetModulePath()), L"config.ini");
}

std::wstring ActionToString(ShortPressAction action) {
    switch (action) {
    case ShortPressAction::Shift:
        return L"shift";
    case ShortPressAction::CtrlSpace:
        return L"ctrl_space";
    case ShortPressAction::WinSpace:
        return L"win_space";
    }

    return L"shift";
}

ShortPressAction StringToAction(const std::wstring& value) {
    std::wstring normalized = value;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), towlower);

    if (normalized == L"ctrl_space" || normalized == L"ctrl+space" || normalized == L"ctrl space") {
        return ShortPressAction::CtrlSpace;
    }

    if (normalized == L"win_space" || normalized == L"win+space" || normalized == L"win space") {
        return ShortPressAction::WinSpace;
    }

    return ShortPressAction::Shift;
}

DWORD ClampThreshold(DWORD value) {
    return std::clamp(value, MIN_LONG_PRESS_THRESHOLD_MS, MAX_LONG_PRESS_THRESHOLD_MS);
}

void LoadConfig() {
    const std::wstring path = GetConfigPath();
    const auto readBool = [&](const wchar_t* key, bool defaultValue) {
        return GetPrivateProfileIntW(L"capsmac", key, defaultValue ? 1 : 0, path.c_str()) != 0;
    };

    g_config.enabled = GetPrivateProfileIntW(L"capsmac", L"enabled", 1, path.c_str()) != 0;
    g_config.explorerFinderKeysEnabled = readBool(L"explorer_finder_keys_enabled", true);
    g_config.explorerRenameEnabled = readBool(L"explorer_rename_enabled", true);
    g_config.explorerOpenEnabled = readBool(L"explorer_open_enabled", true);
    g_config.explorerParentEnabled = readBool(L"explorer_parent_enabled", true);
    g_config.explorerBackEnabled = readBool(L"explorer_back_enabled", true);
    g_config.explorerForwardEnabled = readBool(L"explorer_forward_enabled", true);
    g_config.explorerPropertiesEnabled = readBool(L"explorer_properties_enabled", true);
    g_config.explorerDeleteEnabled = readBool(L"explorer_delete_enabled", true);
    g_config.explorerNewFolderEnabled = readBool(L"explorer_new_folder_enabled", true);
    g_config.explorerCopyEnabled = readBool(L"explorer_copy_enabled", true);
    g_config.explorerPasteEnabled = readBool(L"explorer_paste_enabled", true);
    g_config.explorerCutEnabled = readBool(L"explorer_cut_enabled", true);
    g_config.explorerSelectAllEnabled = readBool(L"explorer_select_all_enabled", true);
    g_config.explorerUndoEnabled = readBool(L"explorer_undo_enabled", true);
    g_config.explorerRedoEnabled = readBool(L"explorer_redo_enabled", true);
    g_config.explorerCloseEnabled = readBool(L"explorer_close_enabled", true);
    g_config.explorerQuitEnabled = readBool(L"explorer_quit_enabled", true);
    g_config.explorerMinimizeEnabled = readBool(L"explorer_minimize_enabled", true);
    g_config.explorerSwitchNextEnabled = readBool(L"explorer_switch_next_enabled", true);
    g_config.explorerSwitchPreviousEnabled = readBool(L"explorer_switch_previous_enabled", true);
    g_config.longPressThresholdMs = ClampThreshold(
        GetPrivateProfileIntW(
            L"capsmac",
            L"long_press_threshold_ms",
            DEFAULT_LONG_PRESS_THRESHOLD_MS,
            path.c_str()));

    wchar_t action[64]{};
    GetPrivateProfileStringW(
        L"capsmac",
        L"short_press_action",
        L"shift",
        action,
        static_cast<DWORD>(std::size(action)),
        path.c_str());
    g_config.shortPressAction = StringToAction(action);
}

void SaveConfig() {
    const std::wstring path = GetConfigPath();
    const auto writeBool = [&](const wchar_t* key, bool value) {
        WritePrivateProfileStringW(L"capsmac", key, value ? L"1" : L"0", path.c_str());
    };

    writeBool(L"enabled", g_config.enabled);
    writeBool(L"explorer_finder_keys_enabled", g_config.explorerFinderKeysEnabled);
    writeBool(L"explorer_rename_enabled", g_config.explorerRenameEnabled);
    writeBool(L"explorer_open_enabled", g_config.explorerOpenEnabled);
    writeBool(L"explorer_parent_enabled", g_config.explorerParentEnabled);
    writeBool(L"explorer_back_enabled", g_config.explorerBackEnabled);
    writeBool(L"explorer_forward_enabled", g_config.explorerForwardEnabled);
    writeBool(L"explorer_properties_enabled", g_config.explorerPropertiesEnabled);
    writeBool(L"explorer_delete_enabled", g_config.explorerDeleteEnabled);
    writeBool(L"explorer_new_folder_enabled", g_config.explorerNewFolderEnabled);
    writeBool(L"explorer_copy_enabled", g_config.explorerCopyEnabled);
    writeBool(L"explorer_paste_enabled", g_config.explorerPasteEnabled);
    writeBool(L"explorer_cut_enabled", g_config.explorerCutEnabled);
    writeBool(L"explorer_select_all_enabled", g_config.explorerSelectAllEnabled);
    writeBool(L"explorer_undo_enabled", g_config.explorerUndoEnabled);
    writeBool(L"explorer_redo_enabled", g_config.explorerRedoEnabled);
    writeBool(L"explorer_close_enabled", g_config.explorerCloseEnabled);
    writeBool(L"explorer_quit_enabled", g_config.explorerQuitEnabled);
    writeBool(L"explorer_minimize_enabled", g_config.explorerMinimizeEnabled);
    writeBool(L"explorer_switch_next_enabled", g_config.explorerSwitchNextEnabled);
    writeBool(L"explorer_switch_previous_enabled", g_config.explorerSwitchPreviousEnabled);
    WritePrivateProfileStringW(
        L"capsmac",
        L"long_press_threshold_ms",
        std::to_wstring(g_config.longPressThresholdMs).c_str(),
        path.c_str());
    WritePrivateProfileStringW(
        L"capsmac",
        L"short_press_action",
        ActionToString(g_config.shortPressAction).c_str(),
        path.c_str());
}

bool SendKey(WORD vk, bool keyDown) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.dwFlags = keyDown ? 0 : KEYEVENTF_KEYUP;

    return SendInput(1, &input, sizeof(INPUT)) == 1;
}

bool TapKey(WORD vk) {
    const bool downOk = SendKey(vk, true);
    const bool upOk = SendKey(vk, false);
    return downOk && upOk;
}

bool TapChord(std::initializer_list<WORD> keys) {
    for (WORD key : keys) {
        if (!SendKey(key, true)) {
            return false;
        }
    }

    for (auto it = std::rbegin(keys); it != std::rend(keys); ++it) {
        if (!SendKey(*it, false)) {
            return false;
        }
    }

    return true;
}

std::wstring ToLower(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return value;
}

bool EndsWith(const std::wstring& value, const std::wstring& suffix) {
    return value.size() >= suffix.size()
        && value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::wstring GetForegroundProcessPath() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) {
        return L"";
    }

    DWORD processId = 0;
    GetWindowThreadProcessId(foreground, &processId);
    if (processId == 0) {
        return L"";
    }

    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, processId);
    if (!process) {
        return L"";
    }

    std::vector<wchar_t> buffer(MAX_PATH);
    DWORD size = static_cast<DWORD>(buffer.size());
    while (!QueryFullProcessImageNameW(process, 0, buffer.data(), &size)) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
            CloseHandle(process);
            return L"";
        }

        buffer.resize(buffer.size() * 2);
        size = static_cast<DWORD>(buffer.size());
    }

    CloseHandle(process);
    return std::wstring(buffer.data(), size);
}

bool IsExplorerForeground() {
    const std::wstring path = ToLower(GetForegroundProcessPath());
    return path == L"explorer.exe" || EndsWith(path, L"\\explorer.exe") || EndsWith(path, L"/explorer.exe");
}

std::wstring GetFocusedWindowClassName() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) {
        return L"";
    }

    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    const DWORD threadId = GetWindowThreadProcessId(foreground, nullptr);
    if (threadId == 0 || !GetGUIThreadInfo(threadId, &info) || !info.hwndFocus) {
        return L"";
    }

    wchar_t className[128]{};
    if (GetClassNameW(info.hwndFocus, className, static_cast<int>(std::size(className))) == 0) {
        return L"";
    }

    return ToLower(className);
}

bool IsTextInputFocused() {
    const std::wstring className = GetFocusedWindowClassName();
    return className == L"edit"
        || className == L"richedit"
        || className == L"richedit20w"
        || className == L"richedit50w"
        || className == L"combobox"
        || className == L"comboboxex32";
}

bool IsExplorerFinderShortcutContext() {
    return g_config.enabled
        && g_config.explorerFinderKeysEnabled
        && IsExplorerForeground()
        && !IsTextInputFocused();
}

bool IsAltKey(DWORD vkCode) {
    return vkCode == VK_MENU || vkCode == VK_LMENU || vkCode == VK_RMENU;
}

bool IsModifierDown(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

bool IsShiftDown() {
    return IsModifierDown(VK_SHIFT) || IsModifierDown(VK_LSHIFT) || IsModifierDown(VK_RSHIFT);
}

bool IsControlOrWinDown() {
    return IsModifierDown(VK_CONTROL)
        || IsModifierDown(VK_LCONTROL)
        || IsModifierDown(VK_RCONTROL)
        || IsModifierDown(VK_LWIN)
        || IsModifierDown(VK_RWIN);
}

void SuppressKeyUp(DWORD vkCode) {
    if (vkCode < g_suppressedKeyUps.size()) {
        g_suppressedKeyUps[vkCode] = true;
    }
}

bool ConsumeSuppressedKeyUp(DWORD vkCode) {
    if (vkCode >= g_suppressedKeyUps.size() || !g_suppressedKeyUps[vkCode]) {
        return false;
    }

    g_suppressedKeyUps[vkCode] = false;
    return true;
}

void ResetExplorerFinderShortcutState() {
    g_explorerCommandDown = false;
    g_explorerAltPassthrough = false;
    g_suppressedKeyUps.fill(false);
}

bool RunExplorerFinderShortcut(DWORD vkCode) {
    if (IsControlOrWinDown()) {
        return false;
    }

    if (!g_explorerCommandDown
        && g_config.explorerRenameEnabled
        && vkCode == VK_RETURN
        && !IsShiftDown()) {
        TapKey(VK_F2);
        return true;
    }

    if (!g_explorerCommandDown) {
        return false;
    }

    switch (vkCode) {
    case VK_DOWN:
        if (g_config.explorerOpenEnabled) {
            TapKey(VK_RETURN);
            return true;
        }
        break;
    case VK_UP:
        if (g_config.explorerParentEnabled) {
            TapChord({ VK_MENU, VK_UP });
            return true;
        }
        break;
    case VK_LEFT:
        if (g_config.explorerBackEnabled) {
            TapChord({ VK_MENU, VK_LEFT });
            return true;
        }
        break;
    case VK_RIGHT:
        if (g_config.explorerForwardEnabled) {
            TapChord({ VK_MENU, VK_RIGHT });
            return true;
        }
        break;
    case 'I':
        if (g_config.explorerPropertiesEnabled && !IsShiftDown()) {
            TapChord({ VK_MENU, VK_RETURN });
            return true;
        }
        break;
    case VK_DELETE:
        if (g_config.explorerDeleteEnabled && !IsShiftDown()) {
            TapKey(VK_DELETE);
            return true;
        }
        break;
    case 'N':
        if (g_config.explorerNewFolderEnabled && IsShiftDown()) {
            TapChord({ VK_CONTROL, VK_SHIFT, 'N' });
            return true;
        }
        break;
    case 'C':
        if (g_config.explorerCopyEnabled && !IsShiftDown()) {
            TapChord({ VK_CONTROL, 'C' });
            return true;
        }
        break;
    case 'V':
        if (g_config.explorerPasteEnabled && !IsShiftDown()) {
            TapChord({ VK_CONTROL, 'V' });
            return true;
        }
        break;
    case 'X':
        if (g_config.explorerCutEnabled && !IsShiftDown()) {
            TapChord({ VK_CONTROL, 'X' });
            return true;
        }
        break;
    case 'A':
        if (g_config.explorerSelectAllEnabled && !IsShiftDown()) {
            TapChord({ VK_CONTROL, 'A' });
            return true;
        }
        break;
    case 'Z':
        if (IsShiftDown()) {
            if (g_config.explorerRedoEnabled) {
                TapChord({ VK_CONTROL, 'Y' });
                return true;
            }
        } else if (g_config.explorerUndoEnabled) {
            TapChord({ VK_CONTROL, 'Z' });
            return true;
        }
        break;
    case 'W':
        if (g_config.explorerCloseEnabled && !IsShiftDown()) {
            TapChord({ VK_MENU, VK_F4 });
            return true;
        }
        break;
    case 'Q':
        if (g_config.explorerQuitEnabled && !IsShiftDown()) {
            TapChord({ VK_MENU, VK_F4 });
            return true;
        }
        break;
    case 'M':
        if (g_config.explorerMinimizeEnabled && !IsShiftDown()) {
            ShowWindow(GetForegroundWindow(), SW_MINIMIZE);
            return true;
        }
        break;
    case VK_TAB:
        if (IsShiftDown()) {
            if (g_config.explorerSwitchPreviousEnabled) {
                TapChord({ VK_MENU, VK_SHIFT, VK_TAB });
                return true;
            }
        } else if (g_config.explorerSwitchNextEnabled) {
            TapChord({ VK_MENU, VK_TAB });
            return true;
        }
        break;
    }

    return false;
}

void RunShortPressAction() {
    switch (g_config.shortPressAction) {
    case ShortPressAction::Shift:
        TapKey(VK_SHIFT);
        break;
    case ShortPressAction::CtrlSpace:
        TapChord({ VK_CONTROL, VK_SPACE });
        break;
    case ShortPressAction::WinSpace:
        TapChord({ VK_LWIN, VK_SPACE });
        break;
    }
}

void RunLongPressAction() {
    TapKey(VK_CAPITAL);
}

bool IsInjectedKeyboardEvent(const KBDLLHOOKSTRUCT* event) {
    return (event->flags & LLKHF_INJECTED) != 0;
}

bool IsKeyDownMessage(WPARAM wParam) {
    return wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
}

bool IsKeyUpMessage(WPARAM wParam) {
    return wParam == WM_KEYUP || wParam == WM_SYSKEYUP;
}

LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(g_keyboardHook, nCode, wParam, lParam);
    }

    const auto* event = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
    if (!event) {
        return CallNextHookEx(g_keyboardHook, nCode, wParam, lParam);
    }

    // Let injected SendInput keys pass through. This prevents recursion and
    // allows the long-press synthetic Caps Lock tap to reach Windows.
    if (IsInjectedKeyboardEvent(event)) {
        return CallNextHookEx(g_keyboardHook, nCode, wParam, lParam);
    }

    if (IsKeyUpMessage(wParam) && ConsumeSuppressedKeyUp(event->vkCode)) {
        return 1;
    }

    if (IsAltKey(event->vkCode)) {
        if (IsKeyDownMessage(wParam) && IsExplorerFinderShortcutContext()) {
            g_explorerCommandDown = true;
            g_explorerAltPassthrough = false;
            return 1;
        }

        if (IsKeyUpMessage(wParam) && g_explorerCommandDown) {
            if (g_explorerAltPassthrough) {
                SendKey(VK_MENU, false);
            }
            g_explorerCommandDown = false;
            g_explorerAltPassthrough = false;
            return 1;
        }
    }

    if (IsKeyDownMessage(wParam) && IsExplorerFinderShortcutContext()) {
        if (RunExplorerFinderShortcut(event->vkCode)) {
            SuppressKeyUp(event->vkCode);
            return 1;
        }

        if (g_explorerCommandDown && !g_explorerAltPassthrough) {
            SendKey(VK_MENU, true);
            g_explorerAltPassthrough = true;
        }
    }

    if (!g_config.enabled || event->vkCode != VK_CAPITAL) {
        return CallNextHookEx(g_keyboardHook, nCode, wParam, lParam);
    }

    if (IsKeyDownMessage(wParam)) {
        if (!g_capsIsDown) {
            g_capsIsDown = true;
            g_capsDownTick = GetTickCount64();
        }

        // Always block the physical Caps Lock default behavior, including
        // repeated key-down messages generated while the key is held.
        return 1;
    }

    if (IsKeyUpMessage(wParam)) {
        if (g_capsIsDown) {
            const ULONGLONG elapsed = GetTickCount64() - g_capsDownTick;
            g_capsIsDown = false;
            g_capsDownTick = 0;

            if (elapsed < g_config.longPressThresholdMs) {
                RunShortPressAction();
            } else {
                RunLongPressAction();
            }
        }

        // Even if the matching key down was missed, block this physical key up
        // so Windows does not perform its default Caps Lock action.
        return 1;
    }

    return CallNextHookEx(g_keyboardHook, nCode, wParam, lParam);
}

bool InstallKeyboardHook() {
    g_keyboardHook = SetWindowsHookExW(
        WH_KEYBOARD_LL,
        LowLevelKeyboardProc,
        GetModuleHandleW(nullptr),
        0);

    return g_keyboardHook != nullptr;
}

void UninstallKeyboardHook() {
    if (g_keyboardHook) {
        UnhookWindowsHookEx(g_keyboardHook);
        g_keyboardHook = nullptr;
    }
}

std::wstring GetStartupShortcutPath() {
    PWSTR startupPath = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &startupPath))) {
        return L"";
    }

    std::wstring shortcutPath = JoinPath(startupPath, L"CapsMac.lnk");
    CoTaskMemFree(startupPath);
    return shortcutPath;
}

bool IsAutostartEnabled() {
    const std::wstring shortcutPath = GetStartupShortcutPath();
    return !shortcutPath.empty() && GetFileAttributesW(shortcutPath.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool EnableAutostart() {
    const std::wstring shortcutPath = GetStartupShortcutPath();
    const std::wstring exePath = GetModulePath();
    const std::wstring workDir = GetDirectoryName(exePath);
    if (shortcutPath.empty() || exePath.empty()) {
        return false;
    }

    IShellLinkW* shellLink = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shellLink));
    if (FAILED(hr)) {
        return false;
    }

    shellLink->SetPath(exePath.c_str());
    shellLink->SetWorkingDirectory(workDir.c_str());
    shellLink->SetDescription(L"CapsMac - macOS-like Caps Lock behavior");

    IPersistFile* persistFile = nullptr;
    hr = shellLink->QueryInterface(IID_PPV_ARGS(&persistFile));
    if (SUCCEEDED(hr)) {
        hr = persistFile->Save(shortcutPath.c_str(), TRUE);
        persistFile->Release();
    }

    shellLink->Release();
    return SUCCEEDED(hr);
}

bool DisableAutostart() {
    const std::wstring shortcutPath = GetStartupShortcutPath();
    if (shortcutPath.empty()) {
        return false;
    }

    if (GetFileAttributesW(shortcutPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return true;
    }

    return DeleteFileW(shortcutPath.c_str()) != FALSE;
}

void ShowError(const wchar_t* text) {
    MessageBoxW(g_hwnd, text, L"CapsMac", MB_OK | MB_ICONERROR);
}

HICON LoadAppIcon() {
    HICON icon = LoadIconW(g_instance, MAKEINTRESOURCEW(IDI_CAPSMAC));
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

void UpdateTrayIcon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = TRAY_UID;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = g_config.enabled ? LoadAppIcon() : LoadIconW(nullptr, IDI_WARNING);

    const std::wstring tip = L"CapsMac - " + std::wstring(g_config.enabled ? L"Enabled" : L"Disabled");
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);

    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

bool AddTrayIcon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = TRAY_UID;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = g_config.enabled ? LoadAppIcon() : LoadIconW(nullptr, IDI_WARNING);

    const std::wstring tip = L"CapsMac - " + std::wstring(g_config.enabled ? L"Enabled" : L"Disabled");
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);

    return Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void RemoveTrayIcon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = TRAY_UID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

bool IsExplorerShortcutControlId(UINT id) {
    switch (id) {
    case IDC_FINDER_RENAME:
    case IDC_FINDER_OPEN:
    case IDC_FINDER_PARENT:
    case IDC_FINDER_BACK:
    case IDC_FINDER_FORWARD:
    case IDC_FINDER_PROPERTIES:
    case IDC_FINDER_DELETE:
    case IDC_FINDER_NEW_FOLDER:
    case IDC_FINDER_COPY:
    case IDC_FINDER_PASTE:
    case IDC_FINDER_CUT:
    case IDC_FINDER_SELECT_ALL:
    case IDC_FINDER_UNDO:
    case IDC_FINDER_REDO:
    case IDC_FINDER_CLOSE:
    case IDC_FINDER_QUIT:
    case IDC_FINDER_MINIMIZE:
    case IDC_FINDER_SWITCH_NEXT:
    case IDC_FINDER_SWITCH_PREVIOUS:
        return true;
    default:
        return false;
    }
}

bool GetExplorerShortcutEnabled(UINT id) {
    switch (id) {
    case IDC_FINDER_RENAME: return g_config.explorerRenameEnabled;
    case IDC_FINDER_OPEN: return g_config.explorerOpenEnabled;
    case IDC_FINDER_PARENT: return g_config.explorerParentEnabled;
    case IDC_FINDER_BACK: return g_config.explorerBackEnabled;
    case IDC_FINDER_FORWARD: return g_config.explorerForwardEnabled;
    case IDC_FINDER_PROPERTIES: return g_config.explorerPropertiesEnabled;
    case IDC_FINDER_DELETE: return g_config.explorerDeleteEnabled;
    case IDC_FINDER_NEW_FOLDER: return g_config.explorerNewFolderEnabled;
    case IDC_FINDER_COPY: return g_config.explorerCopyEnabled;
    case IDC_FINDER_PASTE: return g_config.explorerPasteEnabled;
    case IDC_FINDER_CUT: return g_config.explorerCutEnabled;
    case IDC_FINDER_SELECT_ALL: return g_config.explorerSelectAllEnabled;
    case IDC_FINDER_UNDO: return g_config.explorerUndoEnabled;
    case IDC_FINDER_REDO: return g_config.explorerRedoEnabled;
    case IDC_FINDER_CLOSE: return g_config.explorerCloseEnabled;
    case IDC_FINDER_QUIT: return g_config.explorerQuitEnabled;
    case IDC_FINDER_MINIMIZE: return g_config.explorerMinimizeEnabled;
    case IDC_FINDER_SWITCH_NEXT: return g_config.explorerSwitchNextEnabled;
    case IDC_FINDER_SWITCH_PREVIOUS: return g_config.explorerSwitchPreviousEnabled;
    default: return false;
    }
}

void SetExplorerShortcutEnabled(UINT id, bool enabled) {
    switch (id) {
    case IDC_FINDER_RENAME: g_config.explorerRenameEnabled = enabled; break;
    case IDC_FINDER_OPEN: g_config.explorerOpenEnabled = enabled; break;
    case IDC_FINDER_PARENT: g_config.explorerParentEnabled = enabled; break;
    case IDC_FINDER_BACK: g_config.explorerBackEnabled = enabled; break;
    case IDC_FINDER_FORWARD: g_config.explorerForwardEnabled = enabled; break;
    case IDC_FINDER_PROPERTIES: g_config.explorerPropertiesEnabled = enabled; break;
    case IDC_FINDER_DELETE: g_config.explorerDeleteEnabled = enabled; break;
    case IDC_FINDER_NEW_FOLDER: g_config.explorerNewFolderEnabled = enabled; break;
    case IDC_FINDER_COPY: g_config.explorerCopyEnabled = enabled; break;
    case IDC_FINDER_PASTE: g_config.explorerPasteEnabled = enabled; break;
    case IDC_FINDER_CUT: g_config.explorerCutEnabled = enabled; break;
    case IDC_FINDER_SELECT_ALL: g_config.explorerSelectAllEnabled = enabled; break;
    case IDC_FINDER_UNDO: g_config.explorerUndoEnabled = enabled; break;
    case IDC_FINDER_REDO: g_config.explorerRedoEnabled = enabled; break;
    case IDC_FINDER_CLOSE: g_config.explorerCloseEnabled = enabled; break;
    case IDC_FINDER_QUIT: g_config.explorerQuitEnabled = enabled; break;
    case IDC_FINDER_MINIMIZE: g_config.explorerMinimizeEnabled = enabled; break;
    case IDC_FINDER_SWITCH_NEXT: g_config.explorerSwitchNextEnabled = enabled; break;
    case IDC_FINDER_SWITCH_PREVIOUS: g_config.explorerSwitchPreviousEnabled = enabled; break;
    default: return;
    }

    ResetExplorerFinderShortcutState();
    SaveConfig();
}

void AppendCheckedMenuItem(HMENU menu, UINT id, const wchar_t* text, bool checked) {
    MENUITEMINFOW item{};
    item.cbSize = sizeof(item);
    item.fMask = MIIM_ID | MIIM_STRING | MIIM_STATE;
    item.wID = id;
    item.dwTypeData = const_cast<wchar_t*>(text);
    item.fState = checked ? MFS_CHECKED : MFS_UNCHECKED;
    InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &item);
}

void AppendSubMenu(HMENU menu, HMENU subMenu, const wchar_t* text) {
    MENUITEMINFOW item{};
    item.cbSize = sizeof(item);
    item.fMask = MIIM_SUBMENU | MIIM_STRING;
    item.hSubMenu = subMenu;
    item.dwTypeData = const_cast<wchar_t*>(text);
    InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &item);
}

void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    HMENU actionMenu = CreatePopupMenu();
    HMENU thresholdMenu = CreatePopupMenu();
    if (!menu || !actionMenu || !thresholdMenu) {
        return;
    }

    AppendCheckedMenuItem(menu, IDM_TOGGLE_ENABLED, L"Enabled", g_config.enabled);

    AppendCheckedMenuItem(actionMenu, IDM_ACTION_SHIFT, L"Shift", g_config.shortPressAction == ShortPressAction::Shift);
    AppendCheckedMenuItem(actionMenu, IDM_ACTION_CTRL_SPACE, L"Ctrl + Space", g_config.shortPressAction == ShortPressAction::CtrlSpace);
    AppendCheckedMenuItem(actionMenu, IDM_ACTION_WIN_SPACE, L"Win + Space", g_config.shortPressAction == ShortPressAction::WinSpace);
    AppendSubMenu(menu, actionMenu, L"Short press action");

    AppendCheckedMenuItem(thresholdMenu, IDM_THRESHOLD_200, L"200 ms", g_config.longPressThresholdMs == 200);
    AppendCheckedMenuItem(thresholdMenu, IDM_THRESHOLD_250, L"250 ms", g_config.longPressThresholdMs == 250);
    AppendCheckedMenuItem(thresholdMenu, IDM_THRESHOLD_300, L"300 ms", g_config.longPressThresholdMs == 300);
    AppendCheckedMenuItem(thresholdMenu, IDM_THRESHOLD_500, L"500 ms", g_config.longPressThresholdMs == 500);
    AppendSubMenu(menu, thresholdMenu, L"Long press threshold");

    AppendCheckedMenuItem(menu, IDM_TOGGLE_EXPLORER_FINDER_KEYS, L"Explorer Finder keys", g_config.explorerFinderKeysEnabled);
    AppendMenuW(menu, MF_STRING, IDM_SETTINGS, L"Settings...");
    AppendCheckedMenuItem(menu, IDM_TOGGLE_AUTOSTART, L"Start with Windows", IsAutostartEnabled());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);

    DestroyMenu(menu);
}

void SetEnabled(bool enabled) {
    g_config.enabled = enabled;
    g_capsIsDown = false;
    g_capsDownTick = 0;
    ResetExplorerFinderShortcutState();
    SaveConfig();
    UpdateTrayIcon();
}

void SetExplorerFinderKeysEnabled(bool enabled) {
    g_config.explorerFinderKeysEnabled = enabled;
    ResetExplorerFinderShortcutState();
    SaveConfig();
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

void CreateSettingsStatic(HWND parent, const wchar_t* text, int x, int y, int width, int height) {
    HWND control = CreateWindowExW(
        0,
        L"STATIC",
        text,
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        x,
        y,
        width,
        height,
        parent,
        nullptr,
        g_instance,
        nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
}

void CreateSettingsCheckBox(HWND parent, UINT id, const wchar_t* text, int y) {
    HWND control = CreateWindowExW(
        0,
        L"BUTTON",
        text,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        22,
        y,
        710,
        22,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        g_instance,
        nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
}

void UpdateSettingsControls() {
    if (!g_settingsHwnd) {
        return;
    }

    const auto setCheck = [&](UINT id, bool checked) {
        SendMessageW(GetDlgItem(g_settingsHwnd, static_cast<int>(id)), BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(GetDlgItem(g_settingsHwnd, static_cast<int>(id)), g_config.explorerFinderKeysEnabled);
    };

    SendMessageW(
        GetDlgItem(g_settingsHwnd, static_cast<int>(IDC_SETTINGS_MASTER)),
        BM_SETCHECK,
        g_config.explorerFinderKeysEnabled ? BST_CHECKED : BST_UNCHECKED,
        0);

    const std::array<UINT, 19> shortcutIds{
        IDC_FINDER_RENAME,
        IDC_FINDER_OPEN,
        IDC_FINDER_PARENT,
        IDC_FINDER_BACK,
        IDC_FINDER_FORWARD,
        IDC_FINDER_PROPERTIES,
        IDC_FINDER_DELETE,
        IDC_FINDER_NEW_FOLDER,
        IDC_FINDER_COPY,
        IDC_FINDER_PASTE,
        IDC_FINDER_CUT,
        IDC_FINDER_SELECT_ALL,
        IDC_FINDER_UNDO,
        IDC_FINDER_REDO,
        IDC_FINDER_CLOSE,
        IDC_FINDER_QUIT,
        IDC_FINDER_MINIMIZE,
        IDC_FINDER_SWITCH_NEXT,
        IDC_FINDER_SWITCH_PREVIOUS,
    };

    for (const UINT id : shortcutIds) {
        setCheck(id, GetExplorerShortcutEnabled(id));
    }
}

void CreateSettingsControls(HWND hwnd) {
    const HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

    CreateSettingsStatic(hwnd, L"Explorer Finder shortcuts", 22, 14, 710, 24);
    CreateSettingsStatic(
        hwnd,
        L"These shortcuts work only in File Explorer. Alt is the default Command key and text fields are excluded.",
        22,
        38,
        710,
        22);

    HWND master = CreateWindowExW(
        0,
        L"BUTTON",
        L"Enable Explorer Finder shortcuts (Alt acts as Cmd)",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        22,
        64,
        710,
        24,
        hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_MASTER)),
        g_instance,
        nullptr);
    SendMessageW(master, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);

    CreateSettingsStatic(hwnd, L"File navigation", 22, 96, 710, 22);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_RENAME, L"Enter    Rename the selected item", 120);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_OPEN, L"Alt + Down / Cmd + Down    Open the selected item or enter its folder", 144);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_PARENT, L"Alt + Up / Cmd + Up    Go to the parent folder", 168);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_BACK, L"Alt + Left / Cmd + Left    Go back", 192);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_FORWARD, L"Alt + Right / Cmd + Right    Go forward", 216);

    CreateSettingsStatic(hwnd, L"File actions", 22, 248, 710, 22);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_PROPERTIES, L"Alt + I / Cmd + I    Show properties", 272);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_DELETE, L"Alt + Delete / Cmd + Delete    Move selected items to the Recycle Bin", 296);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_NEW_FOLDER, L"Alt + Shift + N / Cmd + Shift + N    Create a new folder", 320);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_COPY, L"Alt + C / Cmd + C    Copy selected files or folders", 344);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_PASTE, L"Alt + V / Cmd + V    Paste files or folders", 368);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_CUT, L"Alt + X / Cmd + X    Cut selected files or folders", 392);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_SELECT_ALL, L"Alt + A / Cmd + A    Select all items", 416);

    CreateSettingsStatic(hwnd, L"Edit history", 22, 448, 710, 22);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_UNDO, L"Alt + Z / Cmd + Z    Undo the last file operation", 472);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_REDO, L"Alt + Shift + Z / Cmd + Shift + Z    Redo the last undone file operation", 496);

    CreateSettingsStatic(hwnd, L"Window controls", 22, 528, 710, 22);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_CLOSE, L"Alt + W / Cmd + W    Close the current Explorer window", 552);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_QUIT, L"Alt + Q / Cmd + Q    Quit the current Explorer window or application", 576);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_MINIMIZE, L"Alt + M / Cmd + M    Minimize the current Explorer window", 600);

    CreateSettingsStatic(hwnd, L"Application switching", 22, 632, 710, 22);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_SWITCH_NEXT, L"Alt + Tab / Cmd + Tab    Switch to the next application", 656);
    CreateSettingsCheckBox(hwnd, IDC_FINDER_SWITCH_PREVIOUS, L"Alt + Shift + Tab / Cmd + Shift + Tab    Switch to the previous application", 680);

    HWND closeButton = CreateWindowExW(
        0,
        L"BUTTON",
        L"Close",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        650,
        714,
        82,
        28,
        hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS_CLOSE)),
        g_instance,
        nullptr);
    SendMessageW(closeButton, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

void OpenSettings() {
    if (g_settingsHwnd) {
        ShowWindow(g_settingsHwnd, SW_SHOWNORMAL);
        SetForegroundWindow(g_settingsHwnd);
        return;
    }

    const wchar_t* className = L"CapsMacSettingsWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = g_instance;
    wc.lpszClassName = className;
    wc.hIcon = LoadAppIcon();
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        ShowError(L"Failed to create the settings window.");
        return;
    }

    g_settingsHwnd = CreateWindowExW(
        WS_EX_APPWINDOW | WS_EX_DLGMODALFRAME,
        className,
        L"CapsMac Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        760,
        790,
        g_hwnd,
        nullptr,
        g_instance,
        nullptr);

    if (!g_settingsHwnd) {
        ShowError(L"Failed to create the settings window.");
        return;
    }

    CreateSettingsControls(g_settingsHwnd);
    UpdateSettingsControls();
    SendMessageW(g_settingsHwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(LoadAppIcon()));
    SendMessageW(g_settingsHwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(LoadAppIcon()));
    ShowWindow(g_settingsHwnd, SW_SHOWNORMAL);
    UpdateWindow(g_settingsHwnd);
    SetForegroundWindow(g_settingsHwnd);
}

void SetShortPressAction(ShortPressAction action) {
    g_config.shortPressAction = action;
    SaveConfig();
}

void SetThreshold(DWORD thresholdMs) {
    g_config.longPressThresholdMs = ClampThreshold(thresholdMs);
    SaveConfig();
}

void ToggleAutostart() {
    const bool ok = IsAutostartEnabled() ? DisableAutostart() : EnableAutostart();
    if (!ok) {
        ShowError(L"Failed to update the startup shortcut.");
    }
}

void HandleCommand(UINT id) {
    switch (id) {
    case IDM_TOGGLE_ENABLED:
        SetEnabled(!g_config.enabled);
        break;
    case IDM_ACTION_SHIFT:
        SetShortPressAction(ShortPressAction::Shift);
        break;
    case IDM_ACTION_CTRL_SPACE:
        SetShortPressAction(ShortPressAction::CtrlSpace);
        break;
    case IDM_ACTION_WIN_SPACE:
        SetShortPressAction(ShortPressAction::WinSpace);
        break;
    case IDM_THRESHOLD_200:
        SetThreshold(200);
        break;
    case IDM_THRESHOLD_250:
        SetThreshold(250);
        break;
    case IDM_THRESHOLD_300:
        SetThreshold(300);
        break;
    case IDM_THRESHOLD_500:
        SetThreshold(500);
        break;
    case IDM_TOGGLE_AUTOSTART:
        ToggleAutostart();
        break;
    case IDM_TOGGLE_EXPLORER_FINDER_KEYS:
        SetExplorerFinderKeysEnabled(!g_config.explorerFinderKeysEnabled);
        break;
    case IDM_SETTINGS:
        OpenSettings();
        break;
    case IDM_EXIT:
        DestroyWindow(g_hwnd);
        break;
    }
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (hwnd == g_settingsHwnd) {
        switch (message) {
        case WM_COMMAND: {
            const UINT id = LOWORD(wParam);
            if (id == IDC_SETTINGS_CLOSE) {
                DestroyWindow(hwnd);
            } else if (HIWORD(wParam) == BN_CLICKED && id == IDC_SETTINGS_MASTER) {
                SetExplorerFinderKeysEnabled(
                    SendMessageW(
                        GetDlgItem(hwnd, static_cast<int>(IDC_SETTINGS_MASTER)),
                        BM_GETCHECK,
                        0,
                        0) == BST_CHECKED);
                UpdateSettingsControls();
            } else if (HIWORD(wParam) == BN_CLICKED && IsExplorerShortcutControlId(id)) {
                SetExplorerShortcutEnabled(
                    id,
                    SendMessageW(GetDlgItem(hwnd, static_cast<int>(id)), BM_GETCHECK, 0, 0) == BST_CHECKED);
                UpdateSettingsControls();
            }
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_settingsHwnd = nullptr;
            return 0;
        default:
            return DefWindowProcW(hwnd, message, wParam, lParam);
        }
    }

    if (message == g_taskbarCreatedMessage) {
        AddTrayIcon();
        return 0;
    }

    switch (message) {
    case WM_COMMAND:
        HandleCommand(LOWORD(wParam));
        return 0;
    case WM_TRAYICON:
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            ShowTrayMenu();
        } else if (lParam == WM_LBUTTONDBLCLK) {
            SetEnabled(!g_config.enabled);
        }
        return 0;
    case WM_DESTROY:
        if (g_settingsHwnd) {
            DestroyWindow(g_settingsHwnd);
        }
        RemoveTrayIcon();
        UninstallKeyboardHook();
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

bool CreateHiddenWindow() {
    const wchar_t* className = L"CapsMacHiddenWindow";

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = g_instance;
    wc.lpszClassName = className;
    wc.hIcon = LoadAppIcon();
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);

    if (!RegisterClassExW(&wc)) {
        return false;
    }

    g_hwnd = CreateWindowExW(
        0,
        className,
        L"CapsMac",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        nullptr,
        nullptr,
        g_instance,
        nullptr);

    return g_hwnd != nullptr;
}

int RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return static_cast<int>(msg.wParam);
}

} // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    g_instance = hInstance;

    g_singleInstanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\CapsMacSingleInstance");
    if (!g_singleInstanceMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"CapsMac is already running.", L"CapsMac", MB_OK | MB_ICONINFORMATION);
        if (g_singleInstanceMutex) {
            CloseHandle(g_singleInstanceMutex);
        }
        return 0;
    }

    const HRESULT coInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_comInitialized = SUCCEEDED(coInit);

    LoadConfig();
    SaveConfig();
    g_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");

    if (!CreateHiddenWindow()) {
        MessageBoxW(nullptr, L"Failed to create CapsMac hidden window.", L"CapsMac", MB_OK | MB_ICONERROR);
        if (g_comInitialized) {
            CoUninitialize();
        }
        CloseHandle(g_singleInstanceMutex);
        return 1;
    }

    if (!InstallKeyboardHook()) {
        ShowError(L"Failed to install low level keyboard hook.");
        DestroyWindow(g_hwnd);
        if (g_comInitialized) {
            CoUninitialize();
        }
        CloseHandle(g_singleInstanceMutex);
        return 1;
    }

    if (!AddTrayIcon()) {
        ShowError(L"Failed to add tray icon.");
    }

    const int exitCode = RunMessageLoop();

    if (g_comInitialized) {
        CoUninitialize();
    }

    CloseHandle(g_singleInstanceMutex);
    return exitCode;
}
