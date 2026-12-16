# Experiment 01: Omarchy's shell on a Windows Qt host

Date: 2026-12-14. Omarchy `5b9959c`, Qt 6.12.1 (MSVC 2022 x64), Windows 11 26300.

## Question

Can Omarchy's Quickshell desktop (`shell/shell.qml` and its first-party plugins) run unmodified on Windows if a host provides the Quickshell QML API?

## Setup

- `winakase-shell.exe` (C++/Qt) stages a copy of the Omarchy checkout into `.sandbox/stage/`, synthesizes the `qmldir` files Quickshell generates in memory, links `qs` to the shell root so `import qs.Commons` resolves, and runs with a sandboxed `HOME`.
- C++ implementations: `Quickshell` singleton, `ShellScreen`, `PanelWindow` (frameless tool window + AppBar for exclusive zones), `PopupWindow`, `FloatingWindow`, `Region`, `QsWindow` attached, `WlrLayershell` attached, `Process`, `StdioCollector`, `SplitParser`, `FileView`.
- QML stubs for everything else (`stubs/`): Hyprland, PipeWire, UPower, MPRIS, tray, notifications, PAM, polkit, networking, Bluetooth.
- External commands are recorded, not run (answered as exit 127), except the read-only `scan-plugins` (Perl from Git for Windows).

## Result

- `shell.qml` loads, the plugin registry discovers all first-party plugins, and the bar renders with its widgets: menu, workspaces, clock, Elsewhen, agents, audio, network, display.
- Not one Omarchy file was edited. Warnings fell from "every plugin fails" to 25, all from empty service stubs.
- On the real desktop the bar is transparent and topmost, reserves the top edge (maximized windows move below it), and releases it on exit.
- Windows created: `omarchy-bar`, `omarchy-bar-mist`, `omarchy-background`, `omarchy-dock`, `omarchy-notifications`.

## Platform findings

1. **Paths.** Omarchy assumes absolute paths start with `/` (`"file://" + path`). The host hands QML POSIX-shaped paths (`/C:/...`) and maps them back in C++ (`qs::nativePath`). No Omarchy change needed.
2. **Input masks.** Wayland input regions have no Win32 equivalent; a window is click-through as a whole or not at all. Masked windows toggle click-through as the cursor enters/leaves the mask (50 ms timer now; should become a `WH_MOUSE_LL` hook).
3. **Background layer.** Made always click-through. Proper home: behind the desktop icons (WorkerW) or replace the Windows wallpaper.
4. **Commands.** In ~15 s idle the shell tried 58 distinct commands (93 calls), see `.sandbox/commands.tsv`. Groups:
   - Linux plumbing to replace natively: `inotifywait` (file watching), `setpriv`, `busctl`, `timedatectl`, `fc-match`, `pgrep`, `readlink`, `find`.
   - Hyprland: `hyprctl`, `omarchy-hyprland-*`; comes from our WM daemon.
   - `omarchy-*` scripts (audio sink, network status, monitor state, update check, reminders, agents usage, models): each needs a Windows implementation with the same output contract.
   - Portable as is: `python3` (agent usage collectors), `curl` (weather).

## Next

- A command bridge: run `omarchy-*` names against a Windows implementation table (PowerShell/C++), falling back to Git Bash for portable scripts.
- Real backends in priority order: Hyprland model from winakase-wm (workspaces, focused window), audio (WASAPI), network, tray, notifications.
- IPC (`IpcHandler` over a named pipe) so `omarchy-shell`-style CLIs and hotkeys can summon panels.
