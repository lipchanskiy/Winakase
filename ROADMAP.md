# Roadmap

**Winakase 1.0 is Omarchy on Windows.** Someone who moves over from Omarchy finds the same keys, menus,
panels, themes and commands, most of the plugins, and the same feel.

| Version | Theme | What it brings |
| --- | --- | --- |
| 0.1 | The shell | Omarchy's desktop runs on Windows, with tiling and notifications. **Out now.** |
| **0.2** | The command | `winakase` works as `omarchy` does |
| **0.3** | Keys and menu | Every key and every menu row does its job |
| **0.4** | The agent | A default agent, one key away in the Quake console |
| **0.5** | Themes | One theme for the shell, Windows and your apps |
| **0.6** | The system | Omarchy's panels run your hardware, and one Update covers everything |
| **0.7** | Plugins | Omarchy's plugins, as they are or adapted by the agent |
| **0.8** | Monitors and feel | Any set of monitors, and Omarchy's look in motion |
| **0.9** | Beta | Easy to install, update and leave |
| **1.0** | Omarchy on Windows | No visible difference, no notable bugs |

**Where it is now:** most of 0.2 to 0.9 is written and on `main`, not released yet. What is left is a few
loose ends and testing on real machines; a version counts as done when its "Ready when" holds.

## 0.2: The command

In Omarchy a key, a menu row, a button and a plugin all run the same commands, so this version is the base for
all the others. `winakase` takes the same commands and arguments as `omarchy` and answers to that name too. The
shell runs the same commands as the terminal. bash and the tools Omarchy's scripts need come with Winakase.

**Ready when** a command gives the same result from a terminal, a key and the menu.

## 0.3: Keys and menu

All of Omarchy's keys work: popping windows out, minimizing to the dock, copy and paste with Super, screenshots,
recording, the color picker, text from the screen, reminders, dictation, zoom. The keys can be changed. Every menu
row works or is gone. Clipboard history and emoji open in Omarchy's own panels.

**Ready when** no key and no menu row does nothing.

## 0.4: The agent

You choose a default agent once, and a missing one gets installed. Super + ` drops the console down with the agent
in it, on any workspace. You decide how much it may do without asking. The scratchpad becomes as dependable as in
Omarchy.

**Ready when** Super + ` on a fresh install leads to a working agent.

## 0.5: Themes

Pick Tokyo Night and everything follows, live: the shell, the wallpaper, Windows' accent and dark mode, Windows
Terminal, VS Code, Chrome, Edge, and the other apps Omarchy themes. Themes, backgrounds and fonts install from the
menu. Any app can be left out, and gets its old look back.

**Ready when** changing the theme leaves no popular app in the old colours.

## 0.6: The system

Omarchy's panels and bar widgets run the real thing: media, sound, network, Bluetooth, brightness, night light,
battery and power. Windows Settings opens only for what is rarely needed. One Update takes care of every package
manager on the machine, Store apps, Windows itself, Winakase and its themes.

**Ready when** a normal day needs neither Windows Settings nor the taskbar.

## 0.7: Plugins

Omarchy's plugins install with `winakase plugin add` or from the menu. Before one is enabled, Winakase checks what
it needs. If something is missing here, the default agent offers to adapt a copy, and you approve the changes.

**Ready when** most of Omarchy's plugins work, as they are or adapted.

## 0.8: Monitors and feel

Several monitors with different scaling, docking, unplugging, sleep and remote sessions, with every window where it
should be. Rules per app, and games left alone. Omarchy's animations and borders.

**Ready when** no monitor change loses a window, and people who use Omarchy daily have nothing left to point at.

## 0.9: Beta

A first run that explains what changes and how to leave. Automatic updates and a way back to the previous version.
An uninstall that leaves Windows as it was. From here on, only fixes.

**Ready when** the beta has run two weeks on several machines, x64 and ARM64, with no crash and no lost window.

## 1.0: Omarchy on Windows

The beta, with nothing left to fix.

## What stays different

Some things belong to Windows, and 1.0 won't change them:

- the lock screen, sign-in, and Super + L, which locks;
- administrator prompts, and the windows of programs run as administrator;
- the full look of Explorer and Windows Settings, which follow only the accent and dark mode;
- the kernel, boot, snapshots and disk encryption.
