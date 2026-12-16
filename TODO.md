# TODO

## Dock and apps

- `DesktopEntries` is backed by Windows (`src/qs/apps.cpp`): the Start menu's "All apps" (shell:AppsFolder), desktop programs and Store apps, minus uninstallers, readmes and web links (199 here). Ids are slugs of the names (`google-chrome`); icons come from the shell (`image://appicon/<id>`); launching goes through Explorer (`shell:AppsFolder\<app>`), so apps get the session's environment, not the sandbox's. Refreshed when the Start menu folders change.
- Windows find their entry by AppUserModelID, else by program name (the toplevels' `wayland.appId`).
- First pins come from the taskbar's pinned shortcuts (`User Pinned\TaskBar\*.lnk`), once, when the dock has none of ours. Store apps pinned without a shortcut aren't found that way.
- `omarchy-dock` (pin, unpin, pinned, position, visibility, background, defaults) edits the same shell.json; `omarchy-remove-launcher-entry` opens Settings > Installed apps.
- Verified: the list, the pins and the dock's rendering (Chrome, Total Commander with their icons). Not yet tried live: a click launching an app, the app grid, running windows' dots.

## Menu

- Winakase's own menu (`windows/menu/build-menu.py` -> `windows/overlay/default/omarchy/omarchy-menu.jsonc`, staged over Omarchy's): Omarchy's structure, Windows' content (winget / scoop / choco, Windows Settings, Windows Update, Snipping Tool, Windows' power calls). Conditions are answered in-process from the registry (`winakase-installed`, `winakase-has`, `winakase-can`). Not yet tried live.

## Agents

- Limits probes that send a subscription token are refused in `windows/python/sitecustomize.py` (Claude OAuth usage, Copilot `copilot_internal`); the panel shows local usage only. Live limits would need an official source (e.g. Claude Code reporting them itself).
- `omarchy-agent-make` (the "Make something" tiles), `omarchy-agent-account-add` ("+"), `omarchy-agent-account-use` (more than one account per agent), local models.
- When no default agent is set, `omarchy-agent --pick` should open the agents panel, as Omarchy does.

## Window management

Done: dwindle tiling with Omarchy's gaps; per-workspace layout (dwindle / floating) through `omarchy-hyprland-workspace-layout-toggle` and the bar's layout widget; the hl.dsp bindings of `tiling.lua` our dispatcher supports (close, float, fullscreen, full width, togglesplit, focus / swap by direction, resize). Self-test: `WINAKASE_SELFTEST=tile` with three windows titled `winakase-tile-test-*` and `WINAKASE_WM_FILTER=winakase-tile-test`.

- Windows already open when the shell starts are spread over the workspaces, 3 per workspace (`WINAKASE_TILES_PER_WORKSPACE`), most recently used on workspace 1, and tile there: 12 apps in one layout gave tiles below their minimum sizes; where they were (and whether maximized) is journaled, and any exit, console Ctrl+C / close and crashes included, puts them back. `run.cmd` runs `--restore` after the shell exits as a safety net.
- Super + left mouse drags a window (a tile dropped on another tile swaps with it; dropped on another monitor it joins that monitor's workspace); Super + right mouse resizes from the edges nearest the cursor (for a tile, the splits move). Super + wheel goes to the next / previous workspace.
- The active window gets a 2 px frame (Omarchy's border_size) in the theme's `hyprland_active_border` (first colour), else `accent`: four click-through strips of ours right above it (DWM's border colour did not show on other apps' windows). Tiles get square corners (rounding = 0), reset on exit and from the journal.
- When two sides of a split can't fit next to each other but fit stacked (or the reverse), the layout turns that split and re-picks the splits under it by tile shape (Docker's ~944 px minimum: Chrome on top, Docker and the terminal below). When nothing fits, the least recently focused tile moves to a free workspace without switching to it.
- Tiling model (reworked 2026-12-14): the layout owns tile geometry, as Hyprland does. A tile that moves, resizes or maximizes itself is put back once its moves stop (Omarchy suppresses maximize too; Super+Alt+F is full width); after 3 tries a window that keeps fighting is left alone. A tile in place but bigger than asked teaches its minimum size (only judged 200 ms after it was placed), and Dwindle splits respect minimum sizes in one pass. The old iterative fit pass took a maximized Telegram for a 1446x914 overflow and squeezed everything. Verified with test windows (min width, self-maximize, self-move) and a passive run on the real desktop (Docker ~944 and Chrome ~502 logical px minimum learned, no overlap).
- Wallpaper: background/bottom layers were pinned to HWND_BOTTOM by Qt, under Explorer's desktop, so empty workspaces showed the Windows desktop. They now sit right above the desktop (`AppBar::sinkToDesktop`), restacked when the desktop comes up.
- Verified live (2026-12-14, on the real desktop): spreading at start, the border, the wallpaper on an empty workspace, full screen covering the bar, Super + left drag swapping tiles, Super + right drag moving a split, a new window tiling, a hard kill on workspace 2 restoring every window, its placement and the taskbar.
- The Windows taskbar is hidden while the shell runs (auto-hide, then SW_HIDE; hidden again when Explorer shows it); the journal's `T <state>` line brings it back on any exit. `WINAKASE_KEEP_TASKBAR=1` leaves it alone.
- Minimize is undone for managed windows (Hyprland has none; no taskbar to restore from; `WINAKASE_ALLOW_MINIMIZE=1` allows it). Windows minimized before the shell are restored and tiled at start, and minimized again on exit (journal state 2 / 3, rect from GetWindowPlacement). Verified with test windows.
- A new window that would get a tile under 500 x 350 logical px opens on the next free workspace instead (verified with test windows).
- Focus follows the mouse (input.lua follow_mouse = 1; not for JetBrains `SunAwtFrame` and DaVinci Resolve, as Omarchy's app rules). Not verified: the agent's own terminal stays above test windows. Check on the real desktop.
- Wallpaper: the current Windows wallpaper (SPI_GETDESKWALLPAPER, else TranscodedWallpaper) is copied into `.config/omarchy/backgrounds/<theme>/windows-wallpaper.*` and linked as `current/background` unless the user picked another one. Omarchy's own stills (omacom/omarchy-themes-backgrounds, MIT) are mostly WebP: our Qt has no qwebp plugin (qtimageformats) yet.
- Theme: the sandbox runs nord now (the user's Windows theme is nord-based). Wallpaper fallback: a theme without backgrounds gets `backgrounds/winakase.png` drawn at staging (our mark in its accent on its background), linked as `current/background` (symlink in developer mode, else a hard link). `readlink -f` and the background / lock plugins' readlink-stat-magick scripts are builtins.
- Ctrl+C in run.cmd's console: the console handler restores, but cmd then asks "Terminate batch job (Y/N)?"; answering Y skips the `--restore` safety net (not needed then).
- Windows of hidden workspaces are cloaked (shell IApplicationView::SetCloak, checked through DWMWA_CLOAKED), as Windows does for other virtual desktops; the app isn't told, so Docker Desktop no longer closes to the tray. SW_HIDE stays as the fallback for windows without a view. Journal marks cloaked windows with C; a crashed shell's cloaked windows are uncloaked on the next start. A window uncloaked by someone else joins the shown workspace.
- Tray: the shell receives the notification icons (`src/qs/tray.cpp`): a Shell_TrayWnd window of ours ahead of Explorer's reads Shell_NotifyIcon's WM_COPYDATA and forwards everything to Explorer's (its tray and appbar list stay right for after the shell), then broadcasts TaskbarCreated. Serves Quickshell.Services.SystemTray (icons through image://wintray). Clicks are sent as Explorer does (version 4: down, up, NIN_SELECT / WM_CONTEXTMENU, pointer coords in wParam). On the bar it's `winakase.tray` (`plugins/winakase.tray`, our own widget; Omarchy's tray stays unmodified): one button, a menu of the apps; click opens, right click shows the app's menu. Staging swaps omarchy.tray for it in shell.json once. Explorer's own icons (volume, network) are left out: the bar has widgets for them. TODO: balloon notifications (NIF_INFO) to Omarchy's notifications; icons that change often (animated) re-encode each time.
- Follow mouse: Omarchy's JetBrains no_follow_mouse rule dropped on Windows (their popups are owned windows, kept by the popup check). Resolve keeps it.
- Super+L (cycle layout) can't work: Windows locks the screen on Win+L before any hook sees it. Needs another chord.
- New windows still tile on the workspace they open on, however full: maybe open them on a free workspace past a limit, or learn each app's minimum size and float what cannot fit.
- Still to do: the scrolling layout, groups, scratchpad and Quake console (special workspaces), move window / workspace to another monitor by key, focus another monitor, Alt+Tab cycling (hidden workspaces' windows are not in it), the inactive border colour, a gradient border.

## Next

- Audio: a Pipewire-shaped API over WASAPI.
- Network: a Quickshell.Networking backend.
- Timezones: Elsewhen uses `timedatectl`.
- Later: embedded Lua for bindings, IPC, tray, notifications.

## Placing without jumps (2026-12-15)
- A window's minimum size is measured before it is laid out, unseen: cloaked, asked for 1x1, it shrinks only as far as its WM_GETMINMAXINFO allows (that message can't be read from another process; checked). New windows stay cloaked from EVENT_OBJECT_SHOW until the layout has placed them (shown 120 ms after, at the latest 1 s), and the "no room here" check counts the new window's minimum too. At start every window to be tiled is measured the same way. Learning from a refused tile stays as the fallback.
- Verified with test windows: minimums measured (884x492 for a 900x500 WinForms minimum), no learning passes, a new window too big for the half opened straight in its tile on the next workspace, nothing left cloaked after exit.

## Monitors, Alt+Tab, scratchpad (done)
- Alt+Tab / Alt+Shift+Tab: Hyprland's cycle_next over the shown workspace (tiles in layout order, then floating). A chord bound twice in Omarchy runs both bindings; Alt released after one of our chords taps 0xE8 so menus don't open.
- Special workspaces (Super+S scratchpad, Super+` qconsole, Super+Alt+S / Super+Shift+` to move): negative ids, never in the bar's list, laid out a margin inside the monitor over the current workspace, hidden on any workspace switch (hide_special_on_workspace_change), cloaked like any hidden workspace (journal restores them).
- Super+Shift+Ctrl+arrows moves the window to the monitor that way; Super+Shift+Alt+arrows moves the shown workspace's windows to a free workspace there; Ctrl+Alt+Tab focuses the next monitor and warps the pointer. Not tested: only one monitor here.
- If Start/Search holds the foreground, Windows refuses SetForegroundWindow: logged as "wm: activate: ... did not come to the foreground".

## Bar reserve, menu bridge, Store windows (2026-12-15)
- [x] Tiles never go under the bar: the WM clamps each monitor's work area by our registered bars itself (Explorer applied it ~10 s late); relayout on bar reserve and on SPI_SETWORKAREA.
- [x] Bar opaque (sandbox shell.json bar.background = opaque).
- [x] `omarchy-shell <target> <method>` runs in-process through IpcRegistry.call (menu Apps row, panels).
- [x] Learn > Keybindings lists our real hotkeys; selecting one runs it.
- [x] Store-app frames (Settings: ApplicationFrameWindow) are managed when they uncloak or come forward, then tiled.
- [ ] Clicking through the menu by hand on the user's side: confirm each section.

## Notifications, dialogs, scrolling, groups (2026-12-16)
- [x] Windows' notifications (toasts) go to Omarchy's deck: `src/qs/wintoasts.cpp`, UserNotificationListener (works unpackaged), polled every 0.7 s (no change event without package identity). Dismissing a card removes the toast from the Action Center; clearing it there closes the card; a click brings the app's window forward (its workspace too), else starts the app. Icon: the app's logo, else its Start menu icon. Windows' own banners are off while the shell runs (each app's ShowBanner), journaled in `.sandbox/run/notification-banners`, put back on exit, crash, console close and `--restore`. `WINAKASE_KEEP_BANNERS=1` / `WINAKASE_NO_TOASTS=1`. Verified with a PowerShell toast and live with Slack (2026-12-16: cards arrive, a click opens Slack). Not verified: Teams / Outlook, inline images (the listener API gives text only), action buttons (not exposed to listeners).
- [x] Unowned dialogs float (owned ones were never managed): class #32770, WS_EX_DLGMODALFRAME, a modal one (its app's other window disabled), or a second window of an app without a minimize button. Floating windows stay above the tiles (Hyprland). Verified: a settings-style window opened without moving the tiles.
- [x] Scrolling layout (Omarchy's third layout, column_width 0.49): `src/wm/scrolling.cpp` behind `Tiler` (dwindle too). Columns out of view are cloaked, never off screen; focus left/right scrolls; Super+J stacks a window into the column on its left / back out. Layout cycle dwindle -> floating -> scrolling. Verified with test windows.
- [x] Groups (Super+G, Super+Alt+arrows into a group, Super+Alt+G out, Super+Alt+Tab / Super+Ctrl+arrows / Super+Alt+1..5 switch): one tile, a 22 px tab bar of ours (`src/wm/groupbar.cpp`, theme colours, click a tab to switch), the other windows cloaked; a window opened while a group has focus joins it. Verified with test windows via `hyprctl dispatch`.
- Testing aids: `hyprctl dispatch focuswindow title:<re>|class:<re>`; `WINAKASE_MENU_SELFTEST="a | b | c"` runs actions 2 s apart (needs `WINAKASE_IPC_SELFTEST=1`); the crash handler logs module+offset (`llvm-symbolizer --obj=build/winakase-shell.exe 0x140000000+offset`).
- [ ] Super+L can't be had (Windows locks first): cycle layout is Super+Alt+L (back) or the bar's layout widget.
- [x] App icons (dock, app grid, notifications): the shell's bitmaps converted with GetDIBits top-down (QImage::fromHBITMAP flipped some, dropped alpha). Check without disturbing a running shell: build-test tree (.sandbox/tmp/buildtest.cmd) + `winakase-shell --icon-test <dir>`.
