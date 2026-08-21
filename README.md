# CapsMac

CapsMac is a lightweight Windows user-mode tray tool that makes Caps Lock behave closer to macOS:

- Short press Caps Lock: send `Shift` to toggle Chinese/English mode in common Chinese IMEs.
- Long press Caps Lock: send a real `Caps Lock` key press to toggle uppercase lock.
- Global macOS-like shortcuts: use `Left Alt` as `Cmd` for common editing, window, app-switching, and search actions. `Right Alt` keeps Windows behavior.
- Default long-press threshold: `250 ms`.

It uses `SetWindowsHookExW` with `WH_KEYBOARD_LL`, blocks physical `VK_CAPITAL`, and uses `SendInput` for the configured action. It does not install a driver and does not write to the registry. Start-with-Windows is implemented by creating or deleting a shortcut in the user's Startup folder.

## Build

### Visual Studio / Developer PowerShell

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\build\Release\CapsMac.exe
```

### Direct MSVC compile

Open "x64 Native Tools Command Prompt for VS" in this folder:

```bat
pushd src
rc /nologo /fo ..\CapsMac.res app.rc
popd
cl /std:c++17 /DUNICODE /D_UNICODE /EHsc /W4 /permissive- src\main.cpp CapsMac.res /Fe:CapsMac.exe user32.lib shell32.lib ole32.lib uuid.lib /link /MANIFEST:EMBED /MANIFESTINPUT:src\app.manifest
CapsMac.exe
```

For the tray version without a console window:

```bat
pushd src
rc /nologo /fo ..\CapsMac.res app.rc
popd
cl /std:c++17 /DUNICODE /D_UNICODE /EHsc /W4 /permissive- src\main.cpp CapsMac.res /Fe:CapsMac.exe user32.lib shell32.lib ole32.lib uuid.lib /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:src\app.manifest
```

## Tray Menu

Right-click the tray icon:

- `Enabled`: enable or disable CapsMac.
- `Short press action`: choose `Shift`, `Ctrl + Space`, or `Win + Space`.
- `Long press threshold`: choose `200 ms`, `250 ms`, `300 ms`, or `500 ms`.
- `Explorer Finder keys`: make Windows File Explorer use Finder-like shortcuts.
- `Settings...`: open the detailed global and Explorer Finder shortcut settings window and toggle each mapping independently.
- `Start with Windows`: create or remove the Startup folder shortcut.
- `Exit`: quit and unhook the keyboard hook.

Double-click the tray icon to quickly enable or disable CapsMac.

## Config File

`config.ini` is created next to `CapsMac.exe`:

```ini
[capsmac]
enabled=1
global_shortcuts_enabled=1
global_copy_enabled=1
global_paste_enabled=1
global_cut_enabled=1
global_select_all_enabled=1
global_undo_enabled=1
global_redo_enabled=1
global_close_enabled=1
global_quit_enabled=1
global_minimize_enabled=1
global_switch_next_enabled=1
global_switch_previous_enabled=1
global_space_enabled=1
global_space_action=start_menu_search
explorer_finder_keys_enabled=1
explorer_rename_enabled=1
explorer_open_enabled=1
explorer_parent_enabled=1
explorer_back_enabled=1
explorer_forward_enabled=1
explorer_properties_enabled=1
explorer_delete_enabled=1
explorer_new_folder_enabled=1
explorer_copy_enabled=1
explorer_paste_enabled=1
explorer_cut_enabled=1
explorer_select_all_enabled=1
explorer_undo_enabled=1
explorer_redo_enabled=1
explorer_close_enabled=1
explorer_quit_enabled=1
explorer_minimize_enabled=1
explorer_switch_next_enabled=1
explorer_switch_previous_enabled=1
long_press_threshold_ms=250
short_press_action=shift
```

Supported `short_press_action` values:

- `shift`
- `ctrl_space`
- `win_space`

`long_press_threshold_ms` is clamped to `50` through `2000`.

`global_space_action` supports:

- `start_menu_search`: open Windows Search with `Win + S`.
- `input_method`: use the configured `short_press_action` for input method switching.

## Global Shortcuts

When `Global shortcuts` is enabled, these mappings work in the foreground application, including text editors. `Left Alt` acts as the default `Cmd` key; `Right Alt` keeps Windows behavior.

| Shortcut | Windows action |
| --- | --- |
| `Left Alt + C` | Copy selected text or items |
| `Left Alt + V` | Paste text or items |
| `Left Alt + X` | Cut selected text or items |
| `Left Alt + A` | Select all text or items |
| `Left Alt + Z` | Undo the last edit or operation |
| `Left Alt + Shift + Z` | Redo the last undone edit or operation |
| `Left Alt + W` | Close the current window |
| `Left Alt + Q` | Quit or close the current application window |
| `Left Alt + M` | Minimize the current window |
| `Left Alt + Tab` | Switch to the next application |
| `Left Alt + Shift + Tab` | Switch to the previous application |
| `Left Alt + Space` | Windows Search or input method switching, according to settings |

`Cmd + W` and `Cmd + Q` both use Windows `Alt + F4`, which closes the current window or application window. Elevated applications may require CapsMac to run as administrator.

## Explorer Finder Keys

When `Explorer Finder keys` is enabled, the following shortcuts are active only while File Explorer is the foreground app. `Left Alt` acts as Finder's `Command` key in this mode; `Right Alt` keeps Windows behavior.

| Shortcut | File Explorer action |
| --- | --- |
| `Enter` | Rename selected item |
| `Left Alt + Down` | Open selected item or enter selected folder |
| `Left Alt + Up` | Go to parent folder |
| `Left Alt + Left` | Back |
| `Left Alt + Right` | Forward |
| `Left Alt + I` | Properties |
| `Left Alt + Delete` | Delete to Recycle Bin |
| `Left Alt + Shift + N` | New folder |
| `Left Alt + C` | Copy selected files or folders |
| `Left Alt + V` | Paste files or folders |
| `Left Alt + X` | Cut selected files or folders |
| `Left Alt + A` | Select all items |
| `Left Alt + Z` | Undo the last file operation |
| `Left Alt + Shift + Z` | Redo the last undone file operation |
| `Left Alt + W` | Close the current Explorer window |
| `Left Alt + Q` | Quit the current Explorer window or application |
| `Left Alt + M` | Minimize the current Explorer window |
| `Left Alt + Tab` | Switch to the next application |
| `Left Alt + Shift + Tab` | Switch to the previous application |

The `Settings...` window lists every global and Explorer Finder shortcut with its function description and an independent enable/disable checkbox. Each group has a master switch that preserves individual choices when disabled.

Global editing mappings also work while typing. Explorer-specific mappings are skipped while a text field, address field, or rename editor has focus, so `Enter` can still confirm text input.

## Key Logic

1. Install a global low-level keyboard hook with `SetWindowsHookExW(WH_KEYBOARD_LL, ...)`.
2. For physical `VK_CAPITAL` events:
   - record `GetTickCount64()` on first key down;
   - block repeated key down messages;
   - on key up, calculate the pressed duration;
   - below `250 ms`, send `Shift`;
   - at or above `250 ms`, send `Caps Lock`.
3. Events marked with `LLKHF_INJECTED` are ignored by the hook and passed to Windows, so keys generated by `SendInput` do not recursively trigger the hook.
4. The process creates a hidden window and runs a standard Windows message loop so the hook and tray icon remain active.
5. On exit, the hook is removed with `UnhookWindowsHookEx`.

## Known Limitations

- A normal user process may not affect elevated administrator windows because of Windows integrity-level isolation. Run CapsMac as administrator if it needs to work inside administrator apps.
- The short-press `Shift` behavior depends on the active IME. Most Chinese IMEs support it, but some users may prefer `Ctrl + Space` or `Win + Space`.
- Global `Cmd` mappings are implemented by a low-level keyboard hook and synthetic `Ctrl`/`Alt`/`Win` input. Only `Left Alt` is intercepted; `Right Alt` remains available to Windows and other shortcuts. Some games, remote desktops, virtual machines, or security software may capture input before CapsMac can handle it.
- The tool only works in the current interactive desktop session.
- Some games, remote desktops, virtual machines, or security software may capture keyboard input before this process can handle it.
- Start-with-Windows uses a `.lnk` shortcut in the current user's Startup folder. If the executable is moved, toggle the option off and on again.

## Antivirus Notes

CapsMac uses a global low-level keyboard hook and `SendInput` to transform Caps Lock behavior. Some antivirus products may flag unsigned builds with generic heuristic names because keyboard hooks and synthetic input are also used by suspicious software.

To reduce false positives for distributed builds:

- Build with the included icon, manifest, and version resource.
- Do not pack or obfuscate the executable.
- Prefer installing from a stable folder instead of a temporary or random path.
- Code-sign public releases with a trusted certificate.
- Submit the final signed release file to antivirus vendors as a false-positive sample if it is still detected.

## Extension Points

The source separates:

- `AppConfig`: config file values such as enabled state, long-press threshold, and short-press action.
- `ShortPressAction`: `Shift`, `Ctrl + Space`, and `Win + Space`.
- Tray command handlers: menu actions are kept separate from hook logic.
- Global shortcuts: all-application `Left Alt`-based mappings for editing, windows, switching, and configurable `Cmd + Space` behavior; `Right Alt` remains native.
- Explorer Finder keys: File Explorer-only shortcuts that map `Left Alt`-based commands to common Finder file-management actions, with per-shortcut settings.
- `assets/capsmac-icon.svg` and `assets/capsmac-icon.ico`: editable icon source and Windows icon resource.
- `src/app.manifest` and `src/app.rc`: application identity, execution level, icon, and version resource.

Possible next steps:

- Add a small settings window for custom threshold input.
- Add an explicit "Reload config" tray command.
