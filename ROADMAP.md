# Roadmap to 1.0

**The goal:** someone who moves from Omarchy to Winakase notices no difference. The same keys, menus, panels,
themes and commands, most plugins, and the same feel, on Windows.

Everything in Omarchy goes through its commands: a key, a menu row, a button and a plugin all run the same
`omarchy-*`. So the commands come first, and the rest is built on them.

## 1. The `winakase` command

Works as `omarchy` does: `winakase theme set`, `winakase update`, the same help and arguments. It answers to
`omarchy` too, so habits, scripts and plugins keep working.

- [x] Omarchy's own command router, in Git's bash.
- [x] A table of what each command is on Windows (`windows/commands.txt`). One that doesn't run says why.
- [ ] Commands that need the running shell, from any terminal (written, not tried live yet).
- [ ] The shell's keys, menu and panels run the same commands.
- [ ] bash and the tools Omarchy's scripts expect (`jq`, `gum`) come with Winakase.
- [ ] Windows versions of the commands Linux provides: notifications, clipboard, services, packages.

**Done when** a command gives the same result from a terminal, a key, the menu and a plugin.

## 2. One theme for everything

`winakase theme set tokyo-night` changes the shell and the apps around it, live.

- [ ] Themes, backgrounds and fonts: set, list, install, remove, update.
- [ ] Windows: wallpaper, accent colour, light or dark mode.
- [ ] Windows Terminal, VS Code, Chrome and Edge.
- [ ] The apps Omarchy has templates for, where they exist on Windows: Neovim, Helix, btop, Obsidian,
      Claude Code and others.
- [ ] Any app can be left out, and what it looked like before comes back.

Windows doesn't let its own Settings and Explorer be recoloured in full. They follow the accent and the mode.

**Done when** changing the theme leaves no popular app in the old colours.

## 3. The default agent and the Quake console

- [ ] Choosing the default agent in the menu, the agents panel and on first use; installing a missing one.
- [ ] How much the agent may do without asking is the user's choice.
- [ ] Super + ` drops the console over the top half of the screen, with the agent in it.
- [ ] The scratchpad, checked with several windows, full screen and floating windows.

**Done when** Super + ` on a fresh install leads to a working agent.

## 4. Every key and menu row

Taken by subject, each with its commands, keys, menu rows, panel and bar widget together:

- [ ] Windows: pop out, minimize to the dock, tiled full screen, width, gaps, transparency.
- [ ] Clipboard: Super + C / X / V everywhere, history, emoji.
- [ ] Capture: screenshot, recording, color picker, text from the screen.
- [ ] Sound and media; brightness and night light; battery and power; Bluetooth; network.
- [ ] Update, all in one: every package manager found, Store apps, Windows itself, Winakase, themes, plugins.
- [ ] Install and Remove through any package manager.
- [ ] Panels of our own for what is used often; Windows Settings only for the rest.
- [ ] Reminders, dictation, zoom, idle and screen saver.
- [ ] The user's own keys; keys under any keyboard layout.

**Done when** no key, row or button does nothing.

## 5. Plugins

- [ ] `winakase plugin add`, `enable`, `disable`, `update`, `remove`, and the same in the menu.
- [ ] Plugins' bash commands run, with the user's consent.
- [ ] A check before enabling: what the plugin needs and what is missing here.
- [ ] One that doesn't fit: the default agent adapts a copy, the user approves the changes.
- [ ] A list of plugins known to work.

**Done when** most of Omarchy's plugins work, as they are or adapted.

## 6. Monitors, windows and feel

- [ ] Several monitors, mixed scaling, unplugging, docking, sleep, RDP.
- [ ] Rules per app; games; administrators' windows.
- [ ] Omarchy's animations and borders.
- [ ] Someone who uses Omarchy daily tries it and lists what feels different.

**Done when** no monitor change loses a window, and that list is empty.

## 7. Install, update, beta

- [ ] First run: what changes in Windows, how to leave, the default agent.
- [ ] Automatic updates, and going back; an uninstall that leaves Windows as it was.
- [ ] A beta on several machines, x64 and ARM64.

**1.0** is two weeks of beta with no crash and no lost window.

## All along

- Windows and the taskbar come back even when the shell is killed.
- Tests run on every push.
- A new Omarchy version reports its new commands, keys and menu rows.

## What stays different

- The lock screen and sign-in are Windows' own, and Super + L locks.
- Administrator prompts are UAC. Windows of programs run as administrator are out of the shell's reach unless it
  runs as administrator too.
- Kernel, boot, snapshots and disk encryption are Windows'.
