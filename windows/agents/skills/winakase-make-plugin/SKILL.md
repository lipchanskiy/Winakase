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

A plugin's commands (`root.bar.run(...)`, `Process`) do not reach a Linux shell or a Windows one. Winakase runs only:

- `curl`, the one Windows ships;
- `winakase-open <target>`, which opens it the way Windows does: an `https:` URL, an `ms-settings:` page or any other URI, a file, folder or program, a `.msc` or `.cpl` applet, `app <AppUserModelID>` for a Store app. Its output isn't returned;
- the Omarchy commands Winakase implements, such as `omarchy-dock`, `omarchy-network-status`, `omarchy-agent`.

Any other command is written to `%LOCALAPPDATA%\Winakase\commands.tsv` and not run: the `Process` ends with exit code 127. For data, prefer what QML and Quickshell give directly (`FileView` to read a file, `XMLHttpRequest` for HTTPS, `Timer`), and `curl` where a request needs it. `omarchy-notification-send` and `notify-send` don't exist.

## Checking It

`omarchy plugin validate`, `omarchy agent look plugin` and `omarchy bar put` don't exist, and Winakase doesn't reload a plugin when its files change. Instead:

1. Check the manifest parses: `Get-Content manifest.json | ConvertFrom-Json`.
2. Put it on the bar: add `{ "id": "<username>.<name>" }` to a section of `bar.layout` in `~/.config/winakase/shell.json` (read the file and keep everything else).
3. Restart Winakase, which loads plugins at start:

   ```powershell
   winakase --quit
   Start-Process winakase
   ```

4. Read the log for the plugin's QML errors, then look at the bar in a screenshot:

   ```powershell
   Select-String -Path "$env:LOCALAPPDATA\Winakase\winakase.log" -Pattern "<username>.<name>|qml" | Select-Object -Last 30
   ```

   The log is rewritten each start, so what is in it is from this run. Fix every error and restart again until it is clean.

Ask the user before each restart: it takes a few seconds, and their windows come back from hidden workspaces while it runs.

## Everything Else

Plugin UI safety, motion, translations, Nerd Font icons and the `PopupCard` and `KeyboardPanel` patterns are exactly as in Omarchy's guide. Where it runs `curl` with `jq`, use `Invoke-RestMethod` in PowerShell instead.
