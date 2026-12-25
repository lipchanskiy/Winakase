-- Rules for windows, as Omarchy's default/hypr/apps has them, for the same apps on Windows.
-- Read by Winakase, not by Lua: only o.window(...) statements count.
--
-- class: the program ("steam" for steam.exe) or the window's class. title: its title.
-- path: any part of the program's path, for what many programs share (Winakase's own).
-- All are regular expressions; class and title match as a whole.

-- system.lua
o.window({ tag = "floating-window" }, { float = true, center = true, size = { 875, 600 } })
o.window({ class = "ApplicationFrameHost|ApplicationFrameWindow", title = "Calculator|Калькулятор|Kalkulator|Rechner|Calculatrice|Calculadora|Calcolatrice" }, { float = true })

-- 1password.lua, bitwarden.lua, localsend.lua
o.window("1Password", { tag = "+floating-window" })
o.window("Bitwarden", { tag = "+floating-window" })
o.window("localsend(_app)?", { float = true, center = true, size = { 1100, 700 } })

-- browser.lua, pip.lua
o.window("chrome|msedge|brave|vivaldi|opera|chromium", { tag = "+chromium-based-browser" })
o.window("firefox|zen|librewolf", { tag = "+firefox-based-browser" })
o.window({ title = "Picture.?in.?Picture|Картинка в картинке|Obraz w obrazie|Bild.im.Bild.*|Image dans l.image" }, { tag = "+pip" })
o.window({ tag = "pip" }, { float = true, pin = true, size = { 600, 338 }, border_size = 0, move = { "(monitor_w-window_w-40)", "(monitor_h*0.04)" } })

-- terminals.lua, windows.lua: a little see-through. Appearance > Windows > Window Opacity
-- makes them solid, or everything glassy.
o.window("WindowsTerminal|CASCADIA_HOSTING_WINDOW_CLASS|alacritty|wezterm-gui|ghostty|kitty|foot", { tag = "+terminal" })
o.window({ tag = "terminal" }, { opacity = "0.985 0.96", tag = "+transparent-window" })
o.window("1Password|localsend(_app)?|CabinetWClass|omawrite|folio", { opacity = "0.985 0.96", tag = "+transparent-window" })

-- games.lua, steam.lua: a game's window is its own business.
o.window({ path = "[\\/]steamapps[\\/]common[\\/]" }, { tag = "+game" })
o.window({ path = "[\\/]Epic Games[\\/](?!Launcher)" }, { tag = "+game" })
o.window({ path = "[\\/](GOG Games|GOG Galaxy[\\/]Games|XboxGames|EA Games|Ubisoft Game Launcher[\\/]games)[\\/]" }, { tag = "+game" })
o.window({ path = "[\\/]Riot Games[\\/](?!Riot Client)" }, { tag = "+game" })
o.window({ class = "javaw?|GLFW30", title = "Minecraft.*" }, { tag = "+game" })
o.window("Minecraft\\.Windows", { tag = "+game" })
o.window("retroarch", { tag = "+game", fullscreen = true })
o.window({ tag = "game" }, { float = true, border_size = 0, idle_inhibit = "fullscreen" })
o.window("steam|steamwebhelper", { float = true, idle_inhibit = "fullscreen" })
o.window({ class = "steam|steamwebhelper", title = "Steam" }, { tile = true })
o.window({ class = "steam|steamwebhelper", title = "Friends List" }, { size = { 460, 800 } })
o.window({ class = "Battle\\.net", title = "Battle\\.net" }, { float = true })

-- geforce.lua, moonlight.lua
o.window("GeForceNOW", { idle_inhibit = "fullscreen" })
o.window("Moonlight", { fullscreen = true, idle_inhibit = "fullscreen" })

-- davinci-resolve.lua. JetBrains' popups are windows owned by the IDE's, which keep it in focus.
o.window("Resolve", { no_follow_mouse = true })
