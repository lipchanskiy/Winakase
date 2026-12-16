<p align="center">
  <img src="branding/winakase-wordmark.svg" alt="Winakase" height="72">
</p>

<p align="center">
  <b>A keyboard-driven, tiling desktop for Windows, built on Omarchy's shell.</b><br>
  Workspaces, tiling, a real top bar and a launcher-first workflow on top of Windows itself.
</p>

---

Winakase replaces the Windows taskbar experience with the desktop of [Omarchy](https://github.com/basecamp/omarchy):
its bar, menu, dock, notifications, panels and keybindings. It also brings a tiling window manager that
works with ordinary Windows apps.

The shell isn't a port or a fork. Omarchy's QML interface runs **unmodified**. Winakase is the host
underneath: a C++/Qt program that re-implements the Quickshell API Omarchy is written against, and backs it
with Windows: the window manager, the notification centre, Start-menu apps, the tray, Wi-Fi, audio, winget.

> **Status: early and experimental.** Daily-driven on one work machine, single monitor so far. Expect rough
> edges; the shell always puts every window back the way it found it when it exits or crashes.

## What you get

**The Omarchy desktop, on Windows**
- Omarchy's top bar, with workspaces, clock, tray, audio, network and the layout widget. It reserves the top
  of the screen like a taskbar would, and the Windows taskbar stays hidden while the shell runs.
- The Omarchy menu (Super + Space), rebuilt on Windows' own infrastructure:
  - **Install / Remove** go through winget, then scoop or choco;
  - **Setup** opens the matching Windows Settings page;
  - **Update** runs Windows Update and `winget upgrade`;
  - **System** locks, sleeps, restarts and shuts down through Windows.
- The dock and app grid list every app in the Start menu, Store apps included, with their real icons. The
  first pins come from your taskbar.
- **Windows notifications land in Omarchy's notification deck.** Slack, Teams, Outlook and browsers all
  show up there:
  - dismissing a card clears it from the Action Center too;
  - clicking a card brings the app forward.
- The tray: every notification-area icon, with its menus.

**Tiling window management for normal Windows apps**
- Ten workspaces per monitor, Super + 1…0, Super + Shift to move windows.
- Three layouts per workspace, as in Omarchy:
  - **dwindle** tiling;
  - **floating**;
  - **scrolling**: columns on a strip wider than the screen; the view follows focus.
- **Groups.** Super + G stacks windows as tabs in one tile, with a tab bar.
- **Scratchpad and Quake console.** Super + S and Super + \`.
- Dialogs and settings windows float instead of reshuffling your tiles.
- New windows open straight into their tile with no jumping. The layout measures how small each app can go
  before placing it.
- Focus follows the mouse. The active window gets a themed border. Super + mouse moves and resizes windows.
- Alt + Tab cycles the windows of the workspace.

**Safe by design.** Hidden workspaces use Windows' own cloaking, the mechanism virtual desktops use, so
apps keep running normally. Everything the shell changes is journaled and undone on any exit, a crash
included:
- window positions and hidden windows;
- the taskbar;
- notification banners.

`winakase-shell --restore` puts things back by hand.

## Keybindings

Winakase reads Omarchy's own binding files, so the keys are Omarchy's. The everyday ones:

| Keys | Action |
| --- | --- |
| Super + Space | Omarchy menu |
| Super + 1…0 | Switch workspace |
| Super + Shift + 1…0 | Move window to workspace |
| Super + arrows | Move focus |
| Super + Shift + arrows | Swap windows |
| Super + W / Super + Q | Close window |
| Super + T | Toggle floating |
| Super + F / Super + Alt + F | Full screen / full width |
| Super + J | Toggle split (scrolling: stack into the column on the left) |
| Super + Alt + L | Cycle workspace layout |
| Super + G | Group / ungroup |
| Super + Alt + arrows | Move window into a group |
| Super + Alt + Tab | Next window in group |
| Super + S / Super + Alt + S | Scratchpad / move window to it |
| Super + Tab | Next workspace |
| Alt + Tab | Next window |

The menu's **Learn › Keybindings** lists every active binding, and picking one runs it. Super + L stays with
Windows: it locks the screen before any app can see it.

## How it works

```
┌─────────────────────────────────────────────────────────────┐
│  Omarchy shell (QML, unmodified)  — vendor/omarchy           │
│  bar · menu · dock · notifications · panels · launcher       │
├─────────────────────────────────────────────────────────────┤
│  winakase-shell (C++ / Qt 6)                                 │
│  ├─ Quickshell API: windows, layers, processes, files, IPC   │
│  ├─ Hyprland API  → winakase window manager                  │
│  │    dwindle · scrolling · groups · workspaces · cloaking   │
│  ├─ Notifications → Windows notification listener            │
│  ├─ DesktopEntries → Start menu apps (shell:AppsFolder)      │
│  ├─ SystemTray    → Shell_NotifyIcon                         │
│  ├─ Pipewire / Networking → WASAPI / WLAN API                │
│  └─ Linux commands → in-process builtins and windows/bin/*.ps1│
├─────────────────────────────────────────────────────────────┤
│  Windows 11                                                  │
└─────────────────────────────────────────────────────────────┘
```

- **Unmodified upstream.** Omarchy is a git submodule pinned to a known commit. At start the host stages a
  copy and lays Winakase's branding and Windows menu over it (`branding/overlay`, `windows/overlay`).
  Omarchy's own files are never edited.
- **Commands.** Omarchy's shell runs Linux commands: `hyprctl`, `omarchy-*`, `notify-send` and more. The
  host answers them either in-process or with PowerShell scripts in `windows/bin`. Anything without a
  Windows implementation is recorded instead of run (see `.sandbox/commands.tsv`).
- **Window manager.** `src/wm` is a Hyprland-style tiling manager over Win32:
  - WinEvent hooks;
  - DWM cloaking for hidden workspaces;
  - a low-level keyboard hook for Super chords;
  - layouts behind one `Tiler` interface (`dwindle.cpp`, `scrolling.cpp`).

## Building

Requirements:
- Windows 11, x64.
- Visual Studio 2026 (18) with the C++ workload. `build.cmd` expects the Community edition path.
- Qt 6.12.1 for MSVC 2022 x64 in `C:\Qt\6.12.1\msvc2022_64`.
- CMake and Ninja, which come with Visual Studio.
- Git for Windows: Omarchy's plugin scanner runs on its Perl.
- Recommended: a JetBrainsMono Nerd Font, which Omarchy's icons come from.

```bat
git clone --recurse-submodules https://github.com/lipchanskiy/Winakase.git
cd Winakase
build.cmd
run.cmd
```

`run.cmd` starts the shell against `vendor/omarchy`. Whatever ends the shell, it then runs
`--restore` as a safety net. Useful switches and variables:

| | |
| --- | --- |
| `run.cmd --exit-after 15` | Quit after 15 s, saving screenshots of the shell's windows to `.sandbox/captures` |
| `--no-wm` | Shell only: don't manage windows or take hotkeys |
| `--restore` | Show any window a crashed run left hidden, put the taskbar and banners back |
| `WINAKASE_WM_FILTER=<text>` | Manage only windows whose title, class or program contains it (testing) |
| `WINAKASE_KEEP_TASKBAR=1` | Leave the Windows taskbar alone |
| `WINAKASE_NO_TOASTS=1` | Don't take over Windows notifications |
| `WINAKASE_KEEP_BANNERS=1` | Take them over, but keep Windows' own pop-ups too |

`tools/test` has the test windows and probes the window-manager checks use. `TODO.md` is the working log.

## Roadmap

- A self-contained build and an MSIX package, signed, with start at sign-in.
- Multi-monitor polish: the code is there; it needs testing.
- Inactive and gradient borders.
- More of Omarchy's commands with Windows implementations.

## Credits

Winakase runs the desktop shell of [Omarchy](https://github.com/basecamp/omarchy) by DHH and Basecamp
(MIT License), included as a submodule and used unmodified. Winakase is an independent project, not
affiliated with or endorsed by Omarchy or Basecamp.

## License

Not chosen yet.
