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
constexpr UINT IDM_EXIT = 1501;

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
};

AppConfig g_config;
HINSTANCE g_instance = nullptr;
HWND g_hwnd = nullptr;
HHOOK g_keyboardHook = nullptr;
HANDLE g_singleInstanceMutex = nullptr;
UINT g_taskbarCreatedMessage = 0;

bool g_capsIsDown = false;
ULONGLONG g_capsDownTick = 0;
bool g_explorerCommandDown = false;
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

    g_config.enabled = GetPrivateProfileIntW(L"capsmac", L"enabled", 1, path.c_str()) != 0;
    g_config.explorerFinderKeysEnabled =
        GetPrivateProfileIntW(L"capsmac", L"explorer_finder_keys_enabled", 1, path.c_str()) != 0;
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

    WritePrivateProfileStringW(L"capsmac", L"enabled", g_config.enabled ? L"1" : L"0", path.c_str());
    WritePrivateProfileStringW(
        L"capsmac",
        L"explorer_finder_keys_enabled",
        g_config.explorerFinderKeysEnabled ? L"1" : L"0",
        path.c_str());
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
    g_suppressedKeyUps.fill(false);
}

bool RunExplorerFinderShortcut(DWORD vkCode) {
    if (IsControlOrWinDown()) {
        return false;
    }

    if (!g_explorerCommandDown && vkCode == VK_RETURN && !IsShiftDown()) {
        TapKey(VK_F2);
        return true;
    }

    if (!g_explorerCommandDown) {
        return false;
    }

    switch (vkCode) {
    case VK_DOWN:
        TapKey(VK_RETURN);
        return true;
    case VK_UP:
        TapChord({ VK_MENU, VK_UP });
        return true;
    case VK_LEFT:
        TapChord({ VK_MENU, VK_LEFT });
        return true;
    case VK_RIGHT:
        TapChord({ VK_MENU, VK_RIGHT });
        return true;
    case 'I':
        if (!IsShiftDown()) {
            TapChord({ VK_MENU, VK_RETURN });
            return true;
        }
        break;
    case VK_DELETE:
        if (!IsShiftDown()) {
            TapKey(VK_DELETE);
            return true;
        }
        break;
    case 'N':
        if (IsShiftDown()) {
            TapChord({ VK_CONTROL, VK_SHIFT, 'N' });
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
            return 1;
        }

        if (IsKeyUpMessage(wParam) && g_explorerCommandDown) {
            g_explorerCommandDown = false;
            return 1;
        }
    }

    if (IsKeyDownMessage(wParam) && IsExplorerFinderShortcutContext()) {
        if (RunExplorerFinderShortcut(event->vkCode)) {
            SuppressKeyUp(event->vkCode);
            return 1;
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
    case IDM_EXIT:
        DestroyWindow(g_hwnd);
        break;
    }
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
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
