---
name: winakase-diagnose
description: >
  Find out why Winakase crashed, froze, left windows hidden or does nothing when a button is pressed: its log, the crash line it writes, Windows' application event log, the record of commands it didn't run, and putting the desktop back. Use when Winakase or its bar crashed or vanished, windows or the taskbar are missing, notifications stopped, or a menu entry or widget does nothing. Omarchy's omarchy-diagnose-crash (systemd-coredump) does not apply on Windows. Triggers: Winakase crashed, bar disappeared, windows missing, taskbar gone, nothing happens, shell froze, debug Winakase.
---

# Diagnosing Winakase

## First, Put the Desktop Back

If Winakase ended abruptly and windows, the taskbar or notification pop-ups are missing:

```powershell
winakase --restore
```

It shows every window Winakase had hidden, brings the taskbar back and restores notification banners, then exits. It is safe to run at any time. It does not start the shell.

## The Log

`%LOCALAPPDATA%\Winakase\winakase.log`. Its first line names the version. **It is rewritten every time Winakase starts**, so save it before starting Winakase again after a crash:

```powershell
Copy-Item "$env:LOCALAPPDATA\Winakase\winakase.log" "$env:TEMP\winakase-crash.log"
```

Read the end of it. What to look for:

- `crash: exception 0x... at <module>+0x... (thread ...)`: Winakase caught a crash. The module and offset say where. With the release's debug symbols (`winakase-shell-<version>-<x64|arm64>-pdb.zip` on the GitHub release) a developer can turn the offset into a source line; the user can attach the line to a bug report as it is.
- QML errors and warnings (a `.qml` path with a line number): a problem in Omarchy's shell or in a plugin, named by its path. A user plugin's path is under `.config/winakase/plugins`.
- `cannot stage Omarchy`: Winakase couldn't prepare its files in `%LOCALAPPDATA%\Winakase\stage`. Check free disk space and that the folder is writable.

If the log ends without a crash line, Windows ended the process. Its Application event log has the record:

```powershell
Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000, 1002 } -MaxEvents 20 |
  Where-Object Message -match 'winakase' | Format-List TimeCreated, Id, Message
```

Event 1000 is a crash (the faulting module and offset are in the message); 1002 is a hang that Windows ended.

## "Nothing Happens"

When a menu entry, a key or a widget does nothing, it most likely asked for a Linux command Winakase doesn't implement. Those are recorded instead of run, in `%LOCALAPPDATA%\Winakase\commands.tsv` (written when Winakase quits): a tab-separated table of how each command was handled (`builtin`, `detached`, `dry-run`), how often, and an example. A `dry-run` line is a command with no Windows implementation yet; that is a missing feature to report, not something to fix on the machine.

## Is It Running?

```powershell
Get-Process winakase-shell -ErrorAction SilentlyContinue
```

Only one runs at a time. To restart it, ask the user first, then `winakase --quit` and `Start-Process winakase`. Never kill the process to restart it: `--quit` puts every window back on the way out; a killed shell leaves that to `--restore`.

## Reporting It

Help the user report it at https://github.com/lipchanskiy/Winakase/issues: what they were doing, what happened, the version, the crash line or event, and the log lines just before it. Ask before filing anything, and leave personal data (window titles, file names, user names) out of a public issue.
