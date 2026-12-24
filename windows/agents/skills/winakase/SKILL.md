---
name: winakase
description: >
  Winakase, the Omarchy desktop on Windows: what runs where, where its settings and logs live, how to change the bar, menu and hotkeys, how to restart it, and which Omarchy and Linux commands do not exist here. Use for any question or change about this desktop: the top bar and its widgets, the Omarchy menu, workspaces and tiling, notifications, wallpaper, installing apps, or something in the shell not working. Making a plugin, a theme or an app has its own winakase-make-* skill; a crash or a broken shell has winakase-diagnose. Triggers: Winakase, Omarchy on Windows, top bar, bar widget, Omarchy menu, Super key, workspace, tiling, shell.json, restart the shell.
---

# Winakase

Winakase is a Windows program that runs Omarchy's desktop shell (the bar, menu, dock, notifications and panels, written in QML) on Windows, together with a tiling window manager for ordinary Windows apps. It is not Linux and not Hyprland: Omarchy's QML runs unchanged on a C++/Qt host that answers what the shell asks of Linux with Windows.

This machine runs Windows. Use PowerShell, Windows paths and Windows tools. Omarchy's own documentation and skills describe Arch Linux and Hyprland; most of their commands do not exist here.

## Where Things Are

| What | Where |
| --- | --- |
| Bar layout, dock, idle settings | `~/.config/winakase/shell.json` |
| Your own bar plugins | `~/.config/winakase/plugins/<id>/` |
| Your own themes | `~/.config/winakase/themes/<slug>/` |
| The current theme (a copy) | `~/.local/state/winakase/current/theme/` |
| Extra Omarchy menu entries | `~/.config/winakase/extensions/omarchy-menu.jsonc` |
| Log | `%LOCALAPPDATA%\Winakase\winakase.log` |
| Commands the shell asked for that Winakase does not run | `%LOCALAPPDATA%\Winakase\commands.tsv` |
| Omarchy's files, as the shell sees them (read-only, rebuilt on updates) | `%LOCALAPPDATA%\Winakase\stage\omarchy\` |

`~` is the Windows profile folder (`$env:USERPROFILE`). `~/.config/omarchy` and `~/.local/state/omarchy` are junctions to the `winakase` folders, so Omarchy's paths reach the same files. Never edit the files in `stage`: Winakase rebuilds them from its package.

## What Reloads by Itself, and Restarting

- `shell.json` and `omarchy-menu.jsonc` apply when saved.
- Apps added to or removed from the Start menu appear in the launcher and dock within seconds.
- `winakase theme set <name>`, `winakase theme bg set <picture>` and `winakase font set <name>` apply at once.
- Plugins load again with `winakase --run omarchy-shell shell reloadPlugins`; adding, enabling and removing one with `winakase plugin ...` applies at once.
- Everything else needs a restart of Winakase:

```powershell
winakase --quit          # waits until it has quit and put every window back
winakase start
```

Only one Winakase runs at a time; starting a second one prints that it is already running. Quitting is safe: Winakase shows every window it hid and brings back the Windows taskbar and notification pop-ups. The user can quit from the Omarchy menu too (System › Quit Winakase).

## The Bar

`bar.layout` in `shell.json` has five sections, in order along the bar: `left`, `centerBegin`, `center`, `centerEnd`, `right`. Each is a list of widgets, `{ "id": "<plugin id>" }` plus the widget's own options:

```json
"right": [{ "id": "winakase.tray" }, { "id": "omarchy.audio" }, { "id": "omarchy.network" }]
```

To add, move or remove a widget, edit that list. Read the file first, keep the user's other settings, and keep it valid JSON. The `omarchy bar ...` commands do not exist on Windows. `bar.position` (`top`, `bottom`, `left`, `right`) and `bar.background` (`opaque`, `glassy`, `none`) are in the same file.

## Themes and Apps

`winakase theme set <name>` changes the shell, the wallpaper, Windows' light or dark mode and accent, Windows Terminal, VS Code and Obsidian. To leave one out, or in again: Appearance › Apps That Follow in the menu. It then gets the look back that it had before. Don't edit the `Winakase` colour scheme or the `winakase.theme` extension: the next theme writes them anew.

## Hotkeys and Windows

The hotkeys are Omarchy's, read from its binding files. Super + Space opens the menu; Learn › Keybindings in it lists every active binding. Super + L stays with Windows (it locks the screen). The user's own bindings go in `~/.config/hypr/bindings.lua` (`o.bind`, `o.rebind`, `hl.unbind`, as on Omarchy). It is read again on every save; a line that can't be read is named in a notification. The file is read, not run: variables, functions and loops don't work in it.

Rules for an app's windows go in `~/.config/hypr/hyprland.lua` in the same way: `o.window("notepad", { float = true, size = { 900, 600 } })`, with `class` (the program without .exe, or the window class), `title`, `path` or `tag` to match, and float, tile, fullscreen, maximize, center, pin, size, move, workspace, tag, border_size = 0, no_follow_mouse and idle_inhibit to set; gaps, border and animations through `hl.config`. `hyprctl clients -j` lists the open windows. They count for windows opened after saving. `hyprctl monitors -j` lists the screens; `omarchy-hyprland-monitor-scaling`, `-resolution`, `-rotate` and `-layout` set them, except in a remote session.

Windows are tiled per workspace (ten per monitor). Hidden workspaces are cloaked, the way Windows virtual desktops hide windows, so their apps keep running.

## Installing Software

Install with `winget` (then `scoop` or `choco` if the user has them), as the menu's Install does: `winget install --id <Id> -e`. Find the id with `winget search <name>`. `winakase pkg add <name>` takes Omarchy's names for the packages it knows. Never run `pacman`, `yay` or other Linux package tools.

## What Does Not Exist Here

- Linux commands: `systemctl`, `journalctl`, `pacman`, `ln -s`, `/usr/share/...` paths.
- Many of Omarchy's commands, still. `winakase <command>` takes Omarchy's names and arguments (`winakase theme list`, `winakase toggle bar`); `winakase --help` lists what works, and one that doesn't says so and what does the job on Windows. Plain `omarchy-*` and `hyprctl` are not on the PATH of a terminal.
- `omarchy agent look ...`: to see the desktop, take a screenshot and look at it.

When a request needs one of these, say what Winakase does instead, or that it can't yet.

## Safety

- The user works on this desktop. Never close their windows, kill their apps or log them out to test something.
- Back up a config file before rewriting it (`Copy-Item shell.json shell.json.bak`).
- Don't edit Winakase's installed files or the `stage` folder; changes belong in `~/.config/omarchy`.

## Reporting a Winakase Bug

Winakase's code and issues are at https://github.com/lipchanskiy/Winakase. A bug report says what was done, what happened instead, the Winakase version (the first line of `winakase.log` each start), and the log lines around the problem. Ask the user before filing anything, and don't paste personal data from the log (window titles, file names) into a public issue. Omarchy's bugs that also happen on Linux belong to https://github.com/basecamp/omarchy.
