---
name: winakase-make-plugin
description: >
  Make a plugin for Winakase's bar: a bar widget, a popup card or a keyboard-driven panel, written in QML in ~/.config/winakase/plugins/<username>.<name>/, the same plugin format as Omarchy's shell, checked by restarting Winakase and reading its log, and put on the bar through shell.json. Use when asked to make, build or write a plugin, widget, bar indicator or panel on Windows. Moving or removing existing widgets belongs to the winakase skill. Triggers: make a plugin, new widget, bar widget, show X in the bar, QML plugin, popup, panel.
---

# Making a Winakase Bar Plugin

Winakase runs Omarchy's shell unmodified, so a plugin is an Omarchy shell plugin: the same manifest, the same QML components (`BarWidget`, `WidgetButton`, `PopupCard`, `KeyboardPanel`), the same theme, translations and motion rules. Omarchy's own guide to writing one ships with Winakase; read it first, for everything about the QML:

```powershell
Get-Content "$env:LOCALAPPDATA\Winakase\stage\omarchy\default\agents\skills\omarchy-make-plugin\SKILL.md"
```

The built-in plugins beside it, in `...\stage\omarchy\shell\plugins\`, are the reference for anything bigger. Winakase's own tray menu, `~/.config/winakase/plugins/winakase.tray/`, is a small plugin written for Windows.

What is different on Windows replaces the matching parts of that guide:

## Where It Goes

`~/.config/winakase/plugins/<username>.<name>/`, with `manifest.json` and the QML. (`~/.config/omarchy/plugins` is the same folder.)

## Running Commands

A plugin runs programs (`root.bar.run(...)`, `Process`, `Quickshell.execDetached`) once the user has allowed it: `winakase plugin allow <id>`, or the notification Winakase shows at the first try. Until then it can only read the desktop's state (`hyprctl`, `omarchy-*-status` and the like), show notifications, open a web page and make plain `curl` requests; anything else ends with exit code 127. Ask the user before you allow a plugin for them.

An allowed plugin's commands run in Git's bash:

- `bash -c "..."`, its own scripts by path, `python3` when Python is installed, and any Windows program on `PATH`;
- the Omarchy commands that work here (`winakase --help` lists them);
- of Linux's own programs: `curl`, `jq`, `awk`, `sed`, `grep`, `notify-send`, `xdg-open`, `wl-copy`, `wl-paste`, `pgrep`, `pkill`, `ping`, `free`, `uptime`, `pactl` and `wpctl` for volume and default devices, `powerprofilesctl`, `secret-tool` (Windows' Credential Manager), `pw-play`, `flock`, `setsid`;
- `winakase-open <target>`, which opens it the way Windows does: an `https:` URL, an `ms-settings:` page or any other URI, a file, folder or program, a `.msc` or `.cpl` applet, `app <AppUserModelID>` for a Store app;
- `pwsh -NoProfile -Command ...` for what only Windows knows. It takes about half a second to start, so not in a fast timer.

There is no D-Bus, systemd, NetworkManager or pacman. Prefer what QML and Quickshell give directly: `Quickshell.Services.Pipewire`, `Mpris`, `UPower`, `Bluetooth` and `Networking` are Windows' own here, `Hyprland` is Winakase's window manager, `FileView` reads files (also `/proc/stat`, `/proc/meminfo`, `/proc/net/dev`, `/proc/uptime`, `/proc/cpuinfo` and `/sys/class/power_supply/BAT0`), and `XMLHttpRequest` makes HTTPS requests. `QtMultimedia` isn't here.

## Checking It

1. `winakase plugin validate <folder>` checks the manifest.
2. `winakase plugin check <id>` lists the programs it runs and what of it Windows doesn't have.
3. `winakase plugin enable <id> --section right` puts it on the bar. After a change to its files, `winakase-shell`'s plugins load again with `omarchy-shell shell reloadPlugins`, run as `winakase --run omarchy-shell shell reloadPlugins`.
4. Read the log for the plugin's QML errors, then look at the bar in a screenshot:

   ```powershell
   Select-String -Path "$env:LOCALAPPDATA\Winakase\winakase.log" -Pattern "<username>.<name>|qml" | Select-Object -Last 30
   ```

   Fix every error and reload until it is clean. `omarchy agent look plugin` doesn't exist here.

## Adapting an Omarchy Plugin

Change as little as possible and keep the id, looks and behaviour. Replace what `winakase plugin check` lists: `playerctl` with `Mpris`, `wpctl` or `pactl` queries in a timer with `Pipewire`, `nmcli` with `omarchy-network-status` or `Networking`, `brightnessctl` with `omarchy-brightness-display`, D-Bus watchers with the service's own signals. Keep the Linux branch only if it costs nothing. A part that can't work on Windows hides itself rather than showing an error.

## Everything Else

Plugin UI safety, motion, translations, Nerd Font icons and the `PopupCard` and `KeyboardPanel` patterns are exactly as in Omarchy's guide. Where it runs `curl` with `jq`, use `Invoke-RestMethod` in PowerShell instead.
