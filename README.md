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

> **Status: early and experimental.** Daily-driven on one work machine, with one monitor and two. Expect rough
> edges; the shell always puts every window back the way it found it when it exits or crashes.

## What you get

**The Omarchy desktop, on Windows**
- Omarchy's top bar, with workspaces, clock, tray, audio, network and the layout widget. It reserves the top
  of the screen like a taskbar would, and the Windows taskbar stays hidden while the shell runs.
- The Omarchy menu (Super + Space), rebuilt on Windows' own infrastructure:
  - **Install / Remove** go through winget, then scoop or choco, and for the few programs none of them has,
    through npm, the Microsoft Store or the maker's own installer (`windows/packages.txt` says which);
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
- Ten workspaces per monitor, Super + 1…0, Super + Shift to move windows. Unplug a monitor, or connect from
  elsewhere, and its workspaces join the one that is left; when it is back, so are they, under their old numbers.
- Three layouts per workspace, as in Omarchy:
  - **dwindle** tiling;
  - **floating**;
  - **scrolling**: columns on a strip wider than the screen; the view follows focus.
- **Groups.** Super + G stacks windows as tabs in one tile, with a tab bar.
- **Scratchpad.** Super + S brings up a workspace of its own over the one you are on.
- **The agent in the Quake console.** Super + \` drops down the coding agent you chose, over any workspace.
  The first time it asks which one, and installs it if it isn't there. **Setup › Defaults** in the menu
  changes the agent, and whether it works on its own or asks first.
- Dialogs and settings windows float instead of reshuffling your tiles.
- New windows open straight into their tile with no jumping. The layout measures how small each app can go
  before placing it.
- **Appearance** in the menu has Omarchy's rows: where the bar and the dock are and what is behind them, the clock's
  format, gaps, corners, how see-through windows are, animations, and the layout new workspaces get. Windows has one
  radius for round corners.
- Focus follows the mouse. Windows have the theme's borders, and tiles slide to their places (not over a remote
  session, nor with Windows' animation effects off). Super + mouse moves and resizes windows.
- **Rules per app**, in Omarchy's format. Games from Steam, Epic, GOG, Xbox and Riot are left alone: no tile, no
  border, nothing over them, and the screen stays on.
- Alt + Tab cycles the windows of the workspace.
- **Pop out and minimize.** Super + O floats a window and keeps it on every workspace. Super + M puts it in
  the dock.

**Themes that reach your apps**
- **Terminal.** **Setup › Defaults › Terminal** makes Super + Enter open Rex, where it is installed, instead of Windows
  Terminal. Programs with a window of their own stay in Windows Terminal.
- **SSH key.** **Setup › Security › SSH** makes this computer a key if it has none and takes you to GitHub to add it.
- **Icons.** Well-known programs wear Omarchy's icon set, drawn in the theme's colours, in the menu, the app grid and the
  dock. **Appearance › Icons** picks another set, or Original for the programs' own.
- **Screensaver.** Your logo as text, in one of twelve effects and the theme's colours. It is one of Windows' own
  screensavers and off until you choose it: **Appearance › Screensaver** opens Windows' settings with it chosen, where you
  set the minutes and whether the computer locks. **System › Screensaver** shows it now, **Trigger › Toggle** switches it off and on,
  **Appearance › Branding** changes the text, also from a picture.
- Super + Shift + Ctrl + Space, or **Appearance › Theme** in the menu, picks one of Omarchy's themes. The shell, the
  wallpaper, Windows' light or dark mode and accent colour, Windows Terminal, VS Code, Zed and Obsidian change with it, open
  windows included. Chrome and Edge follow Windows' light or dark mode.
- Chrome and Brave can take the theme's own colour too. They accept it only as a policy, so turning it on in
  **Apps That Follow** asks for an administrator once, and the browser then says it is managed. Turning it off
  removes both.
- `winakase uninstall`, or **Remove › Winakase** in the menu, asks whether to put back how Windows and your apps looked
  before, then removes Winakase. Removed in Windows Settings, it can't ask: Chrome's colour goes at the next sign-in,
  the other apps keep the last theme.
- Claude Code, Herdr and Pi get a theme named after Omarchy, to choose in their own settings.
- **Appearance › Apps That Follow** leaves an app out. It gets the look back that it had before its first theme.
- Every theme can have Omarchy's own wallpapers. The first start offers to download them, about 80 MB from
  [Omarchy's repository](https://github.com/omacom/omarchy-themes-backgrounds) (MIT licence), and checks them against
  the sum in Omarchy's package. Without them themes have a plain one drawn in their colours. Later:
  **Install › Style › Omarchy's Wallpapers**, and **Remove** to drop them.
- **Install › Style** adds themes from their Git repositories, wallpapers and fonts. The font is the shell's and
  Windows Terminal's.

**Omarchy's plugins**
- `winakase plugin add <git address>`, or **Setup › Plugins** in the menu, adds a plugin; **Browse Plugins** opens
  [the list its users keep](https://plugins.omarchy.org). `winakase plugin update` and `remove` do the rest.
- Before one is enabled Winakase says which programs it runs and what of it Windows doesn't have
  (`winakase plugin check <id>`). If something is missing, your default agent can adapt it
  (`winakase plugin adapt <id>`): it works on a copy and asks before each step, and nothing is changed until you have
  seen the differences and agreed. The original is kept.
- A plugin runs programs only after you allow it, once for each plugin (`winakase plugin allow <id>`, `--revoke` to take
  it back). That is a question, not a sandbox: a plugin is code inside the shell, so add those you trust.
- `python3`, `notify-send`, `pactl`, `wpctl`, `pgrep`, `secret-tool` and other Linux programs that plugins call have
  answers here. systemd, NetworkManager, D-Bus and pacman don't; neither does QtMultimedia.

**Omarchy's tools, on Windows' own engines**
- Screenshots of a part of the screen, a window or a monitor. Text from the screen through Windows' text
  recognition. A color picker.
- Screen recording to MP4 in Videos, silent or with the desktop's and the microphone's sound, or with your camera in the
  corner: Super + Alt + [ and ] change its size, and it can be dragged.
- Panels that run the real thing: what plays, sound, Wi-Fi, Bluetooth, the battery and Windows' power mode, the
  screen's brightness and a night light. A remote session has no brightness to set.
- The display panel sets each screen's scale, resolution, refresh rate, rotation and place, and mirrors the
  notebook's screen; Super + / changes the scale. Scales are Windows' own: Omarchy's 1.6 is 150% here. A remote
  session's screen is set where you connect from.
- The network panel joins and forgets Wi-Fi networks, shows ping and traffic, sets the DNS servers (Windows asks for
  an administrator) and shows a QR code for a phone to join. Networks that sign in with a user name open Windows
  Settings. Speed tests for the network, against Omarchy's own server, and for the disk.
- One update for winget and the Store, scoop, Chocolatey, mise, extra themes, Omarchy's wallpapers and Windows:
  `winakase update`, or **Update › Everything**. `winakase update --check` only lists what there is.
- Clipboard history and emoji in Omarchy's panels. The history is a file in your profile; copies that
  password managers mark as secret stay out of it.
- Reminders and screen zoom.

**Dictation and talking to the agent**
- Alt + Space starts and ends dictation in the app you have for it. Super + D does the same in the agent's console:
  what you say goes to your default agent. It answers in writing.
- Winakase finds these apps by itself, in this order. **Setup › Defaults › Dictation**, or
  `winakase default dictation <name>`, chooses another, and installs one that isn't there.

  | App | Name | How Winakase starts and ends it | Installed from |
  | --- | --- | --- | --- |
  | [Wispr Flow](https://wisprflow.ai) | `wispr-flow` | its `wispr-flow://` links, which its makers don't document | its page |
  | [Superwhisper](https://superwhisper.com) | `superwhisper` | its `superwhisper://record` links | winget |
  | [Handy](https://github.com/cjpais/Handy) | `handy` | `handy --toggle-transcription` | winget |
  | [OpenWhispr](https://openwhispr.com) | `openwhispr` | its shortcut, Ctrl + Win unless you say otherwise | winget |
  | [Aqua Voice](https://aquavoice.com) | `aqua-voice` | the shortcut you write down | its page |
  | [Typeless](https://www.typeless.com) | `typeless` | the shortcut you write down | winget |
  | [Willow Voice](https://willowvoice.com) | `willow` | the shortcut you write down | its page |
  | [Voquill](https://voquill.com/dictation) | `voquill` | the shortcut you write down | its page |
  | Windows voice typing | `windows` | Win + H | part of Windows |

- An app that starts only by its own shortcut needs it in `~/.config/winakase/defaults/dictation-keys`, one line such as
  `CTRL + ALT + D`: the one that starts on one press and ends on the next. That file goes before the way in the table.
- With none of them installed, the first press offers to install one. `winakase dictation apps` shows what was found.

**Coming and going**
- The first start says what changes and how to leave, before anything changes. It asks there about Git, the wallpapers,
  starting at sign-in and updates.
- Winakase looks for its own new version on GitHub once a day, installs it in the background when it is signed by the
  same maker, and runs it from its next start (`winakase restart winakase`). `winakase autoupdate ask` only tells you, `off`
  doesn't look; **Update › New Versions of Winakase** is the same.
- `winakase rollback` goes back to the version you updated from. The one you left doesn't install by itself again.
- `winakase uninstall` also removes what Winakase keeps outside its package: its data, its agents' skills and its links.
  It asks before deleting your settings and clipboard history (`--purge`).

**Safe by design.** Hidden workspaces use Windows' own cloaking, the mechanism virtual desktops use, so
apps keep running normally. Everything the shell changes is journaled and undone on any exit, a crash
included:
- window positions and hidden windows;
- the taskbar;
- notification banners.

`winakase-shell --restore` puts things back by hand. Only one shell runs at a time; `winakase-shell --quit`
ends it the way the menu's Quit does.

**Skills for coding agents.** Omarchy's agent skills describe Arch and Hyprland, so Winakase ships its
own, in `windows/agents/skills`: the desktop and its settings, making a bar plugin, a theme or an app,
and diagnosing a crash. At each start Winakase copies them into the skill folders of the agents the user
has (`~/.claude/skills`, `~/.codex/skills`, `~/.agents/skills` and the like), replacing only the ones it put
there.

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
| Super + \` / Super + Shift + \` | Quake console with the agent / move window to it |
| Super + Tab | Next workspace |
| Alt + Tab | Next window |
| Super + O / Super + M | Pop a window out / minimize it to the dock |
| Super + C / X / V | Copy / cut / paste, in terminals too |
| Super + Ctrl + V / Super + Ctrl + E | Clipboard history / emoji |
| Print / Alt + Print | Screenshot / screen recording |
| Super + Print / Super + Ctrl + Print | Color picker / text from the screen |
| Super + Ctrl + R | Set a reminder |
| Super + Ctrl + Z / Super + Ctrl + Alt + Z | Zoom in / reset |
| Alt + Space | Dictation |

**Your own window rules** go in `~/.config/hypr/hyprland.lua` (**Setup › Window Rules** in the menu), as in Omarchy:

```lua
o.window("qemu.*", { workspace = "5" })
o.window("notepad", { float = true, center = true, size = { 900, 600 } })
hl.config({ general = { gaps_in = 5, gaps_out = 10, border_size = 2 } })
```

The first part is the program's name or its window's class. The statements are read, not run as Lua; a rule that
can't be taken is told in a notification. They apply to windows opened after the file is saved.

**Your own keys** go in `~/.config/hypr/bindings.lua`, in Omarchy's format: `o.bind`, `o.rebind`,
`hl.unbind`. Saving the file applies them. The menu's **Setup › Keybindings** opens it.

The menu's **Learn › Keybindings** lists every active binding, and picking one runs it. Super + L stays with
Windows: it locks the screen before any app can see it.

## The command line

`winakase` is Omarchy's `omarchy` command on Windows, with the same routes and help:

```
winakase                  what there is
winakase theme set nord
winakase start            start the desktop; `winakase quit` ends it
```

Omarchy's scripts run in the bash of [Git for Windows](https://git-scm.com/download/win). If Git isn't installed,
Winakase offers to install it with winget. jq and gum come with Winakase. Most commands aren't ready
yet, and say so. `windows/commands.txt` lists what each one is on Windows.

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
- Windows 11, x64 or ARM64.
- Visual Studio 2026 (18) with the C++ workload. `build.cmd` expects the Community edition path.
- Qt 6.12.1 for MSVC 2022 x64 in `C:\Qt\6.12.1\msvc2022_64`.
- CMake and Ninja, which come with Visual Studio.
- Recommended: a JetBrainsMono Nerd Font, which Omarchy's icons come from.

```bat
git clone --recurse-submodules https://github.com/lipchanskiy/Winakase.git
cd Winakase
build.cmd
run.cmd
```

Run from the source tree, the shell finds its files in the checkout and keeps everything it
writes, HOME included, in `.sandbox`. `run.cmd` starts it against `vendor/omarchy`. Whatever ends the shell, it then runs
`--restore` as a safety net. Useful switches and variables:

| | |
| --- | --- |
| `run.cmd --exit-after 15` | Quit after 15 s, saving screenshots of the shell's windows to `.sandbox/captures` |
| `--no-wm` | Shell only: don't manage windows or take hotkeys |
| `--restore` | Show any window a crashed run left hidden, put the taskbar and banners back |
| `--quit` | Quit the running shell and wait until it has |
| `WINAKASE_WM_FILTER=<text>` | Manage only windows whose title, class or program contains it (testing) |
| `WINAKASE_KEEP_TASKBAR=1` | Leave the Windows taskbar alone |
| `WINAKASE_NO_TOASTS=1` | Don't take over Windows notifications |
| `WINAKASE_KEEP_BANNERS=1` | Take them over, but keep Windows' own pop-ups too |
| `WINAKASE_DATA=<dir>`, `WINAKASE_HOME=<dir>` | Where the shell keeps its state, and its HOME |

`tools/test` has the test windows and probes the window-manager checks use.

### Packaging

```powershell
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DWINAKASE_GUI=ON -DWINAKASE_VERSION=0.1.0 ...
cmake --build build-release
tools\package.ps1 -BuildDir build-release   # dist\Winakase: exe, Qt, MSVC runtime, share\winakase
tools\msix.ps1 -Version 0.1.0 -Publisher "CN=..."   # dist\Winakase-0.1.0.0-<arch>.msix, unsigned
```

`WINAKASE_GUI=ON` builds without a console window. `dist\Winakase` runs as it is: with
`share\winakase` beside the exe, the shell keeps its state in `%LOCALAPPDATA%\Winakase` and
uses the real profile as HOME, so its settings are in `~/.config/winakase`.

The MSIX starts Winakase at sign-in, and its file and registry writes are not
virtualized: it behaves as the unpackaged build does.

### Releases

`.github/workflows/release.yml` builds and packs an MSIX for x64 and one for ARM64 (natively,
on a Windows on Arm runner), then signs both with Azure Artifact Signing. A `v*` tag publishes a GitHub release with the package and the debug symbols.
The workflow header lists the secrets and variables it reads.

A tag such as `v0.9.0-dev1` publishes a test version, a pre-release that is offered only to those who run a test version
already. Windows knows a package by numbers alone, so test versions count just under their release (0.9.0-dev1 is
0.8.9001.0, see `windows/bin/winakase-version.ps1`), and each installs over the one before. When the release itself is
tagged, the workflow removes the test versions and their tags.

## Roadmap

[ROADMAP.md](ROADMAP.md) has the plan to 1.0: a desktop someone coming from Omarchy can't tell from their own.

## Credits

Winakase runs the desktop shell of [Omarchy](https://github.com/basecamp/omarchy) by DHH and Basecamp
(MIT License), included as a submodule and used unmodified. Winakase is an independent project, not
affiliated with or endorsed by Omarchy or Basecamp.

## License

[MIT](LICENSE). Omarchy, in `vendor/omarchy`, is under its own MIT license.
