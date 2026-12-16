---
name: winakase-make-app
description: >
  Make a small desktop app or tool on Windows and put it in Winakase's launcher and dock: where the project goes, how a Start menu shortcut makes it appear, an icon, the current theme's colours, and removing it again. Use when asked to make, build or write an app, a utility or a tool to launch from the desktop under Winakase. Omarchy's omarchy-make-app (PKGBUILDs, .desktop files) does not apply on Windows. Triggers: make an app, build me a tool, desktop app, utility, add to the launcher, add to the dock.
---

# Making an App for the Winakase Desktop

Winakase's launcher and dock list what the Windows Start menu lists. An app is on the desktop once it has a Start menu shortcut: there are no `.desktop` files, packages or `omarchy-*` install commands here.

## Where the Project Goes

In the folder the agent was started in, normally `~/Work`, unless the user named another: `~/Work/<name>/`. Make it a git repository. Ask before replacing a folder that already exists.

Pick the stack with the user. Something that runs on this machine without installing more is best for a small tool; check what is installed (`Get-Command dotnet, node, python, pwsh -ErrorAction SilentlyContinue`) before choosing. Install a missing toolchain with `winget`, after asking.

## Putting It in the Launcher

Create a shortcut directly in the user's Start menu folder (not in a subfolder: Winakase watches that folder itself and lists new shortcuts within seconds):

```powershell
$programs = [Environment]::GetFolderPath('Programs')
$shell = New-Object -ComObject WScript.Shell
$link = $shell.CreateShortcut((Join-Path $programs '<App Name>.lnk'))
$link.TargetPath = '<full path to the .exe, or pwsh.exe / pythonw.exe for a script>'
$link.Arguments = '<arguments, such as the script path>'
$link.WorkingDirectory = '<project folder>'
$link.IconLocation = '<full path to an .ico>,0'
$link.Description = '<one line about the app>'
$link.Save()
```

A script started through `pwsh.exe` opens a console window; for a GUI script use `-WindowStyle Hidden` in the arguments, or `pythonw.exe` for Python.

The shortcut's name is the app's name in the launcher, and the icon is the `.ico` it points at. Draw the icon as an SVG first (a rounded square in one strong colour with one simple shape on it, readable at 32 pixels), then convert it to a multi-size `.ico` (16, 32, 48, 256) with whatever the stack offers. Look at the result.

The user pins it to the dock from the app grid.

## Matching the Theme

Winakase's current palette is `~/.local/state/winakase/current/theme/colors.toml` (`background`, `foreground`, `accent` and the rest, as hex). An app that wants to look like the desktop reads it at start. Don't write to that folder.

## Checking It

Run the app, take a screenshot and look at it. Then ask the user to open it from the app grid (Super + Alt + Space) to check the shortcut. Fix what is wrong before calling it done.

## Removing It

Delete the shortcut from the Start menu folder; it leaves the launcher and dock. Delete the project folder only if the user asks.
