---
name: winakase-make-theme
description: >
  Make a theme for Winakase, the Omarchy desktop on Windows: a colors.toml palette in Omarchy's theme format and two to four downloaded wallpapers, in ~/.config/winakase/themes/<slug>/, checked by hand and applied with `winakase theme set`. Use when asked to make, create or design a theme or colour scheme for the bar and desktop. Triggers: make a theme, new theme, custom theme, color scheme, palette, theme inspired by.
---

# Making a Winakase Theme

Winakase themes are Omarchy themes. Omarchy's guide to making one ships with Winakase and holds the rules for the palette: which keys `colors.toml` must have, contrast, how to pick wallpapers. Read it first:

```powershell
Get-Content "$env:LOCALAPPDATA\Winakase\stage\omarchy\default\agents\skills\omarchy-make-theme\SKILL.md"
```

Its commands are Linux ones. On Windows:

## Where It Goes

`~/.config/winakase/themes/<slug>/`, holding `colors.toml` and `backgrounds/` with `1-<name>.jpg`, `2-<name>.jpg` and so on. Start from the `colors.toml` of a stock theme with the same `mode`, from `$env:LOCALAPPDATA\Winakase\stage\omarchy\themes\`.

From `colors.toml` Winakase colours its bar, menu, panels and window borders, Windows' light or dark mode and accent, Windows Terminal, VS Code and Obsidian, except the apps the user has left out. Don't write files for terminals or editors.

## Wallpapers

Download them; never draw them. Wallhaven's API needs no key (`categories=100` keeps to general images, `+` joins words):

```powershell
$dir = New-Item -ItemType Directory -Force "$env:TEMP\theme-candidates"
foreach ($q in 'lantern+night', 'misty+temple') {
  $r = Invoke-RestMethod "https://wallhaven.cc/api/v1/search?q=$q&categories=100&purity=100&atleast=1920x1080&ratios=landscape&sorting=relevance"
  $r.data | Select-Object -First 4 | ForEach-Object { Invoke-WebRequest $_.path -OutFile (Join-Path $dir (Split-Path $_.path -Leaf)) }
}
```

Look at each candidate, and copy the two to four that fit into `backgrounds/`. Each must be at least 1920x1080:

```powershell
Add-Type -AssemblyName System.Drawing
Get-ChildItem backgrounds | ForEach-Object { $i = [System.Drawing.Image]::FromFile($_.FullName); "$($_.Name) $($i.Width)x$($i.Height)"; $i.Dispose() }
```

## Checking It

`omarchy agent look theme` doesn't exist here. Check by hand, and fix before applying:

- every key of the stock `colors.toml` is present, and nothing else changed shape;
- `foreground` on `background` reaches 7:1 contrast, `accent` and the colours 3:1 (compute the WCAG ratio from the hex values);
- the backgrounds are the size above and suit the palette.

## Applying It

With the user's agreement, as it changes the shell, the wallpaper, Windows' colours and the apps that follow:

```powershell
winakase theme set <slug>
```

It applies at once, without a restart; `winakase theme set <the old one>` goes back. Look at a screenshot afterwards and fix what clashes, then set the theme again.
