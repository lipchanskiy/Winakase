"""Builds Winakase's menu, windows/overlay/default/omarchy/omarchy-menu.jsonc.

Omarchy's menu plugin runs unmodified and reads its rows from that file (staged over
Omarchy's own). The structure is Omarchy's; the content is Windows': packages through
winget / scoop / choco, Setup through Windows Settings, power through Windows' own calls.
Run: python windows/menu/build-menu.py
"""
import json, os, re, shlex

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OMARCHY_MENU = os.path.join(ROOT, "vendor", "omarchy", "default", "omarchy", "omarchy-menu.jsonc")
OUT = os.path.join(ROOT, "windows", "overlay", "default", "omarchy", "omarchy-menu.jsonc")

def read_jsonc(path):
    text = "\n".join(l for l in open(path, encoding="utf-8").read().split("\n") if not l.strip().startswith("//"))
    data = json.loads(re.sub(r",(\s*[}\]])", r"\1", text))
    return data.get("items", data)

omarchy = read_jsonc(OMARCHY_MENU)
items = {}

def row(id, label, icon=None, **fields):
    entry = {}
    # Omarchy's glyph where the row is the same thing (root sections, system rows).
    source = omarchy.get(id, {})
    glyph = icon or source.get("icon")
    if glyph: entry["icon"] = glyph
    if not icon and source.get("iconFont"): entry["iconFont"] = source["iconFont"]
    entry["label"] = label
    entry.update(fields)
    items[id] = entry

def settings(id, label, uri, icon, description=None):
    row(id, label, icon, action="winakase-open " + uri, **({"description": description} if description else {}))

G = dict(gear="", wifi="", net="\U000f0200", bt="", sound="", display="", power="",
         keyboard="", mouse="\U000f037d", printer="", apps="", clock="", bell="", user="",
         lock="", shield="", disk="", tools="", folder="", package="", trash="",
         refresh="", windows="", store="", book="", globe="", camera="", video="",
         smile="", clipboard="", tasks="", brush="", image="", moon="", layout="",
         browser="", code="", terminal="", ai="\U000f06a9", game="", cloud="", chat="",
         dev="", info="", key="", list="", search="", float="")

# ---------------------------------------------------------------- root
for id, label in [("apps", "Apps"), ("appearance", "Appearance"), ("trigger", "Trigger"), ("setup", "Setup"),
                  ("install", "Install"), ("remove", "Remove"), ("update", "Update"), ("learn", "Learn"), ("system", "System")]:
    row(id, label)
# The Start menu's apps (DesktopEntries over shell:AppsFolder), with their icons, as on Omarchy.
items["apps"]["provider"] = omarchy["apps"]["provider"]
items["apps"]["action"] = omarchy["apps"]["action"]
items["setup"]["aliases"] = ["settings"]
items["system"]["aliases"] = ["power-menu"]

# ---------------------------------------------------------------- appearance
for id in ("theme", "theme.choose", "theme.install", "theme.update", "theme.remove", "background", "background.choose", "background.install",
           "icons", "icons.choose", "icons.install", "icons.update", "icons.remove"): items["appearance." + id] = dict(omarchy["appearance." + id])
items["appearance.font"] = {k: v for k, v in omarchy["appearance.font"].items() if k != "when"}
for id in [i for i in omarchy if i.startswith("appearance.font.install")]:
    entry = {k: v for k, v in omarchy[id].items() if k != "disabled"} # that asks pacman; an installed font is only chosen again
    if entry.get("action", "").startswith("omarchy-install-font"): entry["action"] = "omarchy-launch-floating-terminal-with-presentation " + shlex.quote(entry["action"])
    items[id] = entry
wallpapers = "omarchy-launch-floating-terminal-with-presentation 'winakase-wallpapers %s'"
row("appearance.background.wallpapers", "Omarchy's Wallpapers", omarchy["appearance.background.install"].get("icon"), action=wallpapers % "install",
    when="! winakase-has-wallpapers", description="About 80 MB, from Omarchy's repository on GitHub")
row("appearance.background.wallpapers-remove", "Remove Omarchy's Wallpapers", omarchy["appearance.background.install"].get("icon"), action=wallpapers % "remove", when="winakase-has-wallpapers")
row("appearance.follows", "Apps That Follow", G["brush"], description="What the theme reaches; one left out gets its own look back")
for app, label, icon, there in [("windows", "Windows", G["windows"], None), ("terminal", "Windows Terminal", G["terminal"], "winakase-has wt"),
                                ("vscode", "VS Code", G["code"], "winakase-has code || winakase-has codium || winakase-has cursor"),
                                ("zed", "Zed", G["code"], "winakase-installed '^Zed'"),
                                ("chrome", "Chrome", G["browser"], "winakase-has chrome || winakase-has brave"), ("obsidian", "Obsidian", G["book"], "winakase-installed '^Obsidian'"), ("claude", "Claude Code", G["ai"], "winakase-has claude"),
                                ("herdr-app", "Herdr", G["ai"], "winakase-has herdr-app"), ("pi", "Pi", G["ai"], "winakase-has pi")]:
    row("appearance.follows." + app, label, icon, checked="winakase-themed " + app, action="winakase-theme-app %s toggle" % app, **({"when": there} if there else {}))
settings("appearance.personalization", "Windows Personalization", "ms-settings:personalization", G["brush"])
row("appearance.screensaver", "Screensaver", omarchy["system.screensaver"]["icon"], action="winakase-screensaver settings", description="When it comes up, in Windows' settings")
settings("appearance.colors", "Colors & Dark Mode", "ms-settings:colors", G["brush"])
settings("appearance.nightlight", "Night Light", "ms-settings:nightlight", G["moon"])
# Omarchy's own rows, as they are: their conditions are answered by src/qs/menustate.cpp.
for id in omarchy:
    if id.startswith(("appearance.top-bar", "appearance.dock", "appearance.windows", "appearance.workspace-layout", "appearance.animations-")):
        items[id] = dict(omarchy[id])

# ---------------------------------------------------------------- trigger
row("trigger.capture", "Capture", G["camera"])
for id in ["screenshot", "text", "qr", "color"]:
    row("trigger.capture." + id, omarchy["trigger.capture." + id]["label"], action=omarchy["trigger.capture." + id]["action"])
for id in ["", ".stop", ".no-audio", ".desktop-audio", ".microphone", ".webcam"]:
    items["trigger.capture.screenrecord" + id] = dict(omarchy["trigger.capture.screenrecord" + id])
for id in ["", ".set", ".show", ".clear"]:
    items["trigger.reminder" + id] = dict(omarchy["trigger.reminder" + id])
for id in ["", ".idle-lock-on", ".idle-lock-off", ".screensaver-on", ".screensaver-off", ".notifications-on", ".notifications-off", ".nightlight-on", ".nightlight-off"]:
    items["trigger.toggle" + id] = dict(omarchy["trigger.toggle" + id])
# Windows has the switch: off until its settings choose Winakase's screensaver.
items["trigger.toggle.screensaver-on"]["when"] = "! winakase-screensaver on"
items["trigger.toggle.screensaver-off"]["when"] = "winakase-screensaver on"
row("trigger.emoji", "Emoji", G["smile"], action=omarchy["trigger.emoji"]["action"])
row("trigger.clipboard-history", "Clipboard History", G["clipboard"], action=omarchy["trigger.clipboard-history"]["action"])
row("trigger.share", "Share")
for id in ("clipboard", "file", "folder"): items["trigger.share." + id] = dict(omarchy["trigger.share." + id])
items["trigger.share.receive"] = dict(omarchy["trigger.share.receive"], action="winakase-open localsend_app.exe", when="winakase-has localsend_app")
items["trigger.transcode"] = dict(omarchy["trigger.transcode"])
settings("trigger.share.nearby", "Nearby Sharing", "ms-settings:crossdevice", G["bt"], description="Windows' own, between PCs")
row("trigger.hardware", "Hardware")
row("trigger.hardware.project", "Project", G["display"], action="winakase-open DisplaySwitch.exe", description="This screen, the other one, both")
for id in ("laptop-display-on", "laptop-display-off", "mirror-display-on", "mirror-display-off"): items["trigger.hardware." + id] = dict(omarchy["trigger.hardware." + id])
for kind in ("touchpad", "touchscreen"):
    for state, there in (("on", "off"), ("off", "on")): items["trigger.hardware.%s-%s" % (kind, state)] = dict(omarchy["trigger.hardware.%s-%s" % (kind, state)], when="winakase-input %s %s" % (kind, there))
items["trigger.hardware.touchpad-haptics"] = dict(omarchy["trigger.hardware.touchpad-haptics"], when="winakase-haptics")
for level in ("low", "mid", "high"):
    items["trigger.hardware.touchpad-haptics." + level] = {**{k: v for k, v in omarchy["trigger.hardware.touchpad-haptics." + level].items() if k in ("icon", "iconFont", "label")}, "checked": "winakase-haptics " + level, "action": "winakase-touchpad-haptics " + level}
settings("trigger.hardware.display", "Displays", "ms-settings:display", G["display"])
settings("trigger.hardware.touchpad", "Touchpad", "ms-settings:devices-touchpad", G["mouse"])
settings("trigger.hardware.devices", "Device Manager", "devmgmt.msc", G["tools"])
row("trigger.task-manager", "Task Manager", G["tasks"], action="winakase-open taskmgr.exe")
row("trigger.terminal", "Terminal", G["terminal"], action="winakase-open wt.exe", when="winakase-has wt")

# ---------------------------------------------------------------- setup
for id, label, uri, icon in [
    ("all", "All Settings", "ms-settings:", "gear"), ("wifi", "Wi-Fi", "ms-settings:network-wifi", "wifi"),
    ("bluetooth", "Bluetooth", "ms-settings:bluetooth", "bt"),
    ("audio", "Sound", "ms-settings:sound", "sound"), ("display", "Displays", "ms-settings:display", "display"),
    ("power", "Power & Battery", "ms-settings:powersleep", "power"), ("mouse", "Mouse & Touchpad", "ms-settings:mousetouchpad", "mouse"), ("printers", "Printers", "ms-settings:printers", "printer"),
    ("defaults", "Windows Default Apps", "ms-settings:defaultapps", "apps"), ("startup", "Startup Apps", "ms-settings:startupapps", "apps"),
    ("notifications", "Notifications", "ms-settings:notifications", "bell"),
    ("accounts", "Accounts", "ms-settings:yourinfo", "user"), ("security", "Sign-in Options", "ms-settings:signinoptions", "key"),
    ("privacy", "Privacy", "ms-settings:privacy", "lock"), ("defender", "Windows Security", "windowsdefender:", "shield"),
    ("storage", "Storage", "ms-settings:storagesense", "disk"), ("devices", "Device Manager", "devmgmt.msc", "tools"),
    ("control-panel", "Control Panel", "control.exe", "tools")]:
    settings("setup." + id, label, uri, G[icon])
row("setup.network", omarchy["setup.network"]["label"])
row("setup.network.dns", "DNS", aliases=["dns"], title="DNS Servers")
for key, name in [("dhcp", "DHCP"), ("cloudflare", "Cloudflare"), ("google", "Google"), ("alidns", "AliDNS"), ("custom", "Custom")]:
    source = omarchy["setup.network.dns." + key]
    row("setup.network.dns." + key, name, source.get("icon"), checked="winakase-dns " + name, action=source["action"])
items["setup.network.dns.dhcp"]["description"] = "The network's own"
row("setup.network.hostname", omarchy["setup.network.hostname"]["label"], action="omarchy-setup-hostname", description="Rename this PC, in Windows Settings")
row("setup.network.qr", omarchy["setup.network.qr"]["label"], aliases=["wifi-qr"], action=omarchy["setup.network.qr"]["action"], description="For a phone to join the Wi-Fi network")
settings("setup.network.windows", "Windows' Network Settings", "ms-settings:network-status", G["net"])
row("setup.keyboard", omarchy["setup.keyboard"]["label"], omarchy["setup.keyboard"].get("icon"))
row("setup.keyboard.keybindings", omarchy["setup.keyboard.keybindings"]["label"], action=omarchy["setup.keyboard.keybindings"]["action"], description="Your own hotkeys")
for id in ("inputs", "input-methods"): items["setup.keyboard." + id] = dict(omarchy["setup.keyboard." + id])
for id in ("", ".agent", ".terminal"): items["setup.keyboard.qconsole" + id] = dict(omarchy["setup.keyboard.qconsole" + id])
for id in ("hardware", "hardware.bluetooth", "hardware.audio", "hardware.display", "hardware.power", "network.wifi"): items["setup." + id] = dict(omarchy["setup." + id])
settings("setup.hardware.input", omarchy["setup.hardware.input"]["label"], "ms-settings:mousetouchpad", omarchy["setup.hardware.input"]["icon"])
row("setup.region", omarchy["setup.region"]["label"])
settings("setup.region.language", omarchy["setup.region.language"]["label"], "ms-settings:regionlanguage", omarchy["setup.region.language"].get("icon", G["globe"]))
for id in ("formats", "timezone"): items["setup.region." + id] = dict(omarchy["setup.region." + id])
items["setup.git"] = dict(omarchy["setup.git"])
row("trigger.tests", omarchy["trigger.tests"]["label"], omarchy["trigger.tests"].get("icon"))
for test in ("network", "disk"):
    items["trigger.tests.%s-speedtest" % test] = dict(omarchy["trigger.tests.%s-speedtest" % test])
# Omarchy's Setup > Defaults, for what Winakase launches: the browser of Super+Shift+B and
# the editor of Super+Shift+N. Windows lets no program change its own default browser.
row("setup.default", "Defaults", description="Agent, browser and editor for Winakase's hotkeys")
# Super + ` opens the agent in the Quake console. One that isn't there is installed first.
row("setup.default.agent", "Agent", G["ai"], title="Default Agent")
for key, label in [("claude", "Claude Code"), ("codex", "Codex"), ("copilot", "GitHub Copilot"), ("opencode", "OpenCode"),
                   ("grok", "Grok"), ("devin", "Devin"), ("kimi", "Kimi")]:
    row("setup.default.agent." + key, label, G["ai"], checked="winakase-agent " + key, action="omarchy-default-agent --select " + key)
row("setup.default.agent-permissions", "Agent Permissions", G["shield"], title="Agent Permissions")
row("setup.default.agent-permissions.auto", "Works on its own", G["ai"], checked="winakase-agent works-alone", action="winakase-agent-permissions auto",
    description="As Omarchy starts it: it rarely stops to ask")
row("setup.default.agent-permissions.ask", "Asks first", G["shield"], checked="winakase-agent asks", action="winakase-agent-permissions ask",
    description="It asks before it changes files or runs commands")
row("setup.default.browser", "Browser", title="Default Browser")
for key, label, exe in [("chrome", "Chrome", "chrome"), ("edge", "Edge", "msedge"), ("firefox", "Firefox", "firefox"),
                        ("brave", "Brave", "brave"), ("zen", "Zen", "zen"), ("chromium", "Chromium", "chromium")]:
    row("setup.default.browser." + key, label, checked="winakase-default browser " + key,
        action="omarchy-default-browser " + key, when="winakase-has " + exe)
row("setup.default.terminal", "Terminal", omarchy["setup.default.terminal"]["icon"], title="Default Terminal", when="winakase-file '%LOCALAPPDATA%/Superlogical/Rex/bin/rex.exe'")
for key, label in (("wt", "Windows Terminal"), ("rex", "Rex")):
    row("setup.default.terminal." + key, label, omarchy["setup.default.terminal"]["icon"], checked="winakase-default terminal " + key, action="omarchy-default-terminal " + key)
row("setup.default.editor", "Editor", title="Default Editor")
for key, label, value, exe in [("plain", "Notepad", "plain", "notepad"), ("vscode", "VSCode", "code", "code"),
                               ("cursor", "Cursor", "cursor", "cursor"), ("zed", "Zed", "zeditor", "zed"),
                               ("sublime", "Sublime Text", "subl", "subl"), ("helix", "Helix", "helix", "hx"),
                               ("vim", "Vim", "vim", "vim"), ("emacs", "Emacs", "emacs", "emacs"), ("neovim", "Neovim", "nvim", "nvim")]:
    choice = {"zeditor": "zed", "subl": "sublime_text"}.get(value, value)
    row("setup.default.editor." + key, label, checked="winakase-default editor " + value,
        action="omarchy-default-editor " + choice, when="winakase-has " + exe)
# Dictation (Alt + Space) and the talk with the agent (Super + D) run the app that is here.
row("setup.default.dictation", "Dictation", title="Default Dictation")
for key, label, note in [("wispr-flow", "Wispr Flow", None), ("superwhisper", "Superwhisper", None), ("handy", "Handy", "Free, on this computer only"), ("openwhispr", "OpenWhispr", "Free on this computer"),
                         ("aqua-voice", "Aqua Voice", None), ("typeless", "Typeless", None), ("willow", "Willow Voice", None), ("voquill", "Voquill", None),
                         ("windows", "Windows Voice Typing", "Windows' own, Win + H")]:
    row("setup.default.dictation." + key, label, omarchy["setup.default.dictation"]["icon"], checked='[[ "$(omarchy-default-dictation)" == "%s" ]]' % key,
        action="omarchy-default-dictation " + key, **({"description": note} if note else {}))
row("setup.config", omarchy["setup.config"]["label"], description="Winakase's own files")
row("setup.config.hyprland", omarchy["setup.config.hyprland"]["label"], action=omarchy["setup.config.hyprland"]["action"], description="Window rules: float, tile, their workspace")
row("setup.config.folder", "Folder", G["folder"], action="winakase-open config", description="Shell settings, themes and plugins")
plugins = {k: v for k, v in omarchy.items() if k.startswith("setup.plugin")}
row("setup.plugin", "Plugins", plugins["setup.plugin"]["icon"], aliases=["plugin", "plugins"])
row("setup.plugin.browse", "Browse Plugins", G["globe"], action="omarchy-launch-browser https://plugins.omarchy.org", description="Omarchy's plugins, made by its users")
for name in ("add", "enable", "disable", "clone", "remove"):
    p = plugins["setup.plugin." + name]
    row("setup.plugin." + name, p["label"], p["icon"], action=p["action"], **({"when": p["when"]} if "when" in p else {}))
row("setup.plugin.update", "Update Plugins", plugins["setup.plugin.add"]["icon"], action="omarchy-launch-floating-terminal-with-presentation 'omarchy-plugin-update'", when=plugins["setup.plugin.remove"]["when"])

# ---------------------------------------------------------------- install / remove
# (label, winget id, Apps & features name pattern, scoop, choco)
CATALOG = {
    ("browser", "Browser", "browser"): [
        ("Chrome", "Google.Chrome", "^Google Chrome$", None, "googlechrome"),
        ("Firefox", "Mozilla.Firefox", "^Mozilla Firefox", "firefox", "firefox"),
        ("Brave", "Brave.Brave", "^Brave$", None, "brave"),
        ("Zen", "Zen-Team.Zen-Browser", "^Zen Browser", None, None),
        ("Edge", "Microsoft.Edge", "^Microsoft Edge$", None, None),
        ("Chromium", "Hibbiki.Chromium", "^Chromium$", None, None),
        ("Brave Origin", "Brave.BraveOrigin", "^Brave Origin$", None, None)],
    ("editor", "Editor", "code"): [
        ("VS Code", "Microsoft.VisualStudioCode", "^Microsoft Visual Studio Code", "vscode", "vscode", "vscode"),
        ("Cursor", "Anysphere.Cursor", "^Cursor", None, None),
        ("Zed", "ZedIndustries.Zed", "^Zed", None, None),
        ("Neovim", "Neovim.Neovim", "^Neovim", "neovim", "neovim"),
        ("Sublime Text", "SublimeHQ.SublimeText.4", "^Sublime Text", None, "sublimetext4", "sublime"),
        ("Helix", "Helix.Helix", "has:hx", None, None),
        ("Vim", "vim.vim", "^Vim", None, None),
        ("Emacs", "GNU.Emacs", "^(GNU )?Emacs", None, None),
        ("JetBrains Toolbox", "JetBrains.Toolbox", "^JetBrains Toolbox", None, "jetbrainstoolbox")],
    ("terminal", "Terminal", "terminal"): [
        ("Windows Terminal", "Microsoft.WindowsTerminal", "^Windows Terminal", None, "microsoft-windows-terminal"),
        ("WezTerm", "wez.wezterm", "^WezTerm", "wezterm", "wezterm"),
        ("Alacritty", "Alacritty.Alacritty", "^Alacritty", "alacritty", "alacritty")],
    ("development", "Development", "dev"): [
        ("Git", "Git.Git", "^Git( version|$)", "git", "git"),
        ("Python", "Python.Python.3.13", "^Python 3\\.", "python", "python"),
        ("Rust", "Rustlang.Rustup", "^Rustup", "rustup", "rustup.install"),
        ("Go", "GoLang.Go", "^Go Programming Language", "go", "golang"),
        ("Docker Desktop", "Docker.DockerDesktop", "^Docker Desktop$", None, "docker-desktop")],
    ("media", "Media", "sound"): [
        ("Audacity", "Audacity.Audacity", "^Audacity", None, None),
        ("Blender", "BlenderFoundation.Blender", "^blender", None, None),
        ("Kdenlive", "KDE.Kdenlive", "^kdenlive", None, None),
        ("OBS Studio", "OBSProject.OBSStudio", "^OBS Studio", None, None, "obs"),
        ("Pinta", "Pinta.Pinta", "^Pinta", None, None)],
    ("ai", "AI", "ai"): [],
    ("ai.desktop", "Desktop", "ai"): [
        ("Claude", "Anthropic.Claude", "^Claude$|appx:Claude_pzs8sxrjxfjjc", None, None),
        ("ChatGPT", "OpenAI.ChatGPT", "^ChatGPT", None, None),
        ("Antigravity", "Google.Antigravity", "^Antigravity", None, None),
        ("Grok Bot", "xAI.GrokBot", "^Grok Bot", None, None),
        ("LM Studio", "ElementLabs.LMStudio", "^LM Studio", None, None),
        ("OpenCode", "Anomaly.OpenCode.Desktop", "^OpenCode", None, None),
        ("T3 Code", "T3Tools.T3Code", "^T3 Code", None, None)],
    ("ai.cli", "CLI", "ai"): [
        ("Ollama", "Ollama.Ollama", "^Ollama", None, "ollama")],
    ("cli", "CLI", "terminal"): [
        ("GitHub", "GitHub.cli", "^GitHub CLI", "gh", "gh")],
    ("apps", "Apps", "chat"): [
        ("Obsidian", "Obsidian.Obsidian", "^Obsidian", None, "obsidian"),
        ("Telegram", "Telegram.TelegramDesktop", "^Telegram Desktop", None, "telegram"),
        ("Spotify", "Spotify.Spotify", "^Spotify", None, "spotify")],
    ("tools", "Tools", "tools"): [
        ("PowerToys", "Microsoft.PowerToys", "^PowerToys", None, "powertoys"),
        ("Everything", "voidtools.Everything", "^Everything", "everything", "everything"),
        ("7-Zip", "7zip.7zip", "^7-Zip", "7zip", "7zip"),
        ("ShareX", "ShareX.ShareX", "^ShareX", None, "sharex")],
    ("service", "Services", "cloud"): [
        ("1Password", "AgileBits.1Password", "^1Password", None, "1password"),
        ("Bitwarden", "Bitwarden.Bitwarden", "^Bitwarden", None, "bitwarden"),
        ("Dropbox", "Dropbox.Dropbox", "^Dropbox", None, "dropbox"),
        ("Tailscale", "tailscale.tailscale", "^Tailscale", None, "tailscale"),
        ("NordVPN", "NordSecurity.NordVPN", "^NordVPN", None, None),
        ("Notion", "Notion.Notion", "^Notion", None, None),
        ("Slack", "SlackTechnologies.Slack", "^Slack|appx:com.tinyspeck.slackdesktop_8yrtsj140pw4g|appx:91750D7E.Slack_8she8kybcn", None, "slack"),
        ("Signal", "OpenWhisperSystems.Signal", "^Signal", None, None),
        ("WeChat", "Tencent.WeChat.Universal", "^(WeChat|微信)", None, None),
        ("DingTalk", "Alibaba.DingTalk.Mainland", "^(DingTalk|钉钉)", None, None)],
    ("gaming", "Gaming", "game"): [
        ("Steam", "Valve.Steam", "^Steam$", None, "steam"),
        ("Epic Games", "EpicGames.EpicGamesLauncher", "^Epic Games Launcher", None, "epicgameslauncher", "epic"),
        ("GOG Galaxy", "GOG.Galaxy", "^GOG GALAXY", None, "goggalaxy"),
        ("Battle.net", "Blizzard.BattleNet", "^Battle\\.net", None, None, "battlenet"),
        ("Minecraft", "Mojang.MinecraftLauncher", "^Minecraft Launcher", None, None),
        ("GeForce NOW", "Nvidia.GeForceNow", "^NVIDIA GeForce NOW", None, None),
        ("Moonlight", "MoonlightGameStreamingProject.Moonlight", "^Moonlight", None, None),
        ("Heroic", "HeroicGamesLauncher.HeroicGamesLauncher", "^Heroic", None, None),
        ("RetroArch", "Libretro.RetroArch", "^RetroArch", None, None)],
}

def slug(text):
    return re.sub(r"[^a-z0-9]+", "-", text.lower()).strip("-")

def pkg_args(winget, scoop, choco):
    return " ".join([winget] + (["scoop:" + scoop] if scoop else []) + (["choco:" + choco] if choco else []))

row("install.package", "Package", G["search"], action="winakase-pkg install",
    description="Search winget (or scoop, Chocolatey) and install")
row("install.store", "Microsoft Store", G["store"], action="winakase-open ms-windows-store:")
row("remove.package", "Package", G["search"], action="winakase-pkg remove", description="Pick an installed package and remove it")
row("remove.winakase", "Winakase", G["trash"], action="omarchy-launch-floating-terminal-with-presentation '\"$WINAKASE_CLI\" uninstall'",
    description="Can put back how Windows and your apps looked before")
row("remove.apps", "Installed Apps", G["apps"], action="winakase-open ms-settings:appsfeatures")
TERM = "omarchy-launch-floating-terminal-with-presentation "
def package(cid, key, label, icon, install, remove, installed):
    # Installed software reads as installed in Install (dimmed, ✓) and is what Remove lists.
    # Omarchy's glyph and name where the row is one of its own.
    source = omarchy.get("install.%s.%s" % (cid, key), {})
    look = dict(iconFont=source["iconFont"]) if source.get("iconFont") else {}
    row("install.%s.%s" % (cid, key), source.get("label", label), source.get("icon", icon), action=install, disabled=installed, **look)
    row("remove.%s.%s" % (cid, key), source.get("label", label), source.get("icon", icon), action=remove, when=installed, **look)

for (cid, clabel, cicon), entries in CATALOG.items():
    row("install." + cid, clabel, G[cicon])
    row("remove." + cid, clabel, G[cicon])
    for label, winget, pattern, scoop, choco, *key in entries:
        pattern, *families = pattern.split("|appx:")
        installed = "winakase-has " + pattern[4:] if pattern.startswith("has:") else 'winakase-installed "%s"' % pattern
        installed = " || ".join([installed] + ["winakase-appx " + f for f in families])
        args = pkg_args(winget, scoop, choco)
        package(cid, key[0] if key else slug(label), label, G[cicon], "winakase-pkg install " + args, "winakase-pkg remove " + args, installed)
# The agents' command lines (windows/bin/winakase-agents.ps1).
for key, agent, label in [("claude", "claude", "Claude Code"), ("codex", "codex", "Codex"), ("opencode", "opencode", "OpenCode"), ("copilot", "copilot", "GitHub Copilot"),
                          ("grok", "grok", "Grok"), ("devin", "devin", "Devin"), ("kimi", "kimi", "Kimi"), ("amp", "amp", "Amp"), ("antigravity", "agy", "Antigravity"),
                          ("crush", "crush", "Crush"), ("kilo", "kilo", "Kilo Code"), ("oh-my-pi", "omp", "Oh My Pi"),
                          ("cursor", "cursor-agent", "Cursor CLI"), ("deepseek", "dsh", "DeepSeek Harness"), ("freebuff", "freebuff", "Freebuff"), ("minimax", "mcode", "MiniMax Code"),
                          ("muse", "muse", "Muse Code"), ("ori", "ori", "Ori"), ("pi", "pi", "Pi"), ("qwen", "qwen", "Qwen Code")]:
    package("ai.cli", key, label, G["ai"], TERM + "'omarchy-install-ai-cli %s'" % agent, TERM + "'omarchy-remove-ai-cli %s'" % agent, "winakase-has " + agent)
# What winget lacks: from the Store, npm or the maker (windows/packages.txt).
for cid, key, name, label, installed in [
        ("ai.desktop", "amp", "amp-desktop-bin", "Amp Desktop", "winakase-appx com.ampcode.amp.windows_esf86pvatrydm"),
        ("ai.desktop", "herdr", "herdr-desktop", "Herdr Desktop", "winakase-file '%LOCALAPPDATA%/Programs/herdr-app/herdr-app.exe'"),
        ("ai.desktop", "hermes", "hermes-desktop", "Hermes Desktop", "winakase-file '%LOCALAPPDATA%/hermes/hermes-agent'"),
        ("ai.desktop", "openclaw", "openclaw", "OpenClaw", "winakase-installed '^OpenClaw'"),
        ("ai.desktop", "perplexity", "perplexity", "Perplexity", "winakase-appx PerplexityAI.PerplexityApp_3jh4kjrg4dzr2"),
        ("cli", "basecamp", "basecamp-cli", "Basecamp", "winakase-has basecamp"), ("cli", "cloudflare", "cloudflare-cli", "Cloudflare", "winakase-has cf"),
        ("cli", "hey", "hey-cli", "HEY", "winakase-has hey"), ("cli", "hunk", "hunk", "Hunk", "winakase-has hunk")]:
    package(cid, key, label, G["ai"], TERM + "'omarchy-pkg-add %s'" % name, TERM + "'omarchy-pkg-drop %s'" % name, installed)
# Dictation: those winget knows go through it, the others through Windows' own list.
items["remove.dictation"] = dict(omarchy["remove.dictation"], when=" || ".join("winakase-installed '%s'" % p for p in ("^Wispr Flow", "^superwhisper", "^Handy$", "^OpenWhispr", "^Aqua Voice", "^Typeless", "^Willow", "^Voquill")))
for key, label, pattern, name in [("wispr-flow", "Wispr Flow", "^Wispr Flow", None), ("superwhisper", "Superwhisper", "^superwhisper", "superwhisper-bin"), ("handy", "Handy", "^Handy$", "handy-bin"),
                                  ("openwhispr", "OpenWhispr", "^OpenWhispr", "openwhispr-bin"), ("aqua-voice", "Aqua Voice", "^Aqua Voice", None), ("typeless", "Typeless", "^Typeless", "typeless-bin"),
                                  ("willow", "Willow Voice", "^Willow", None), ("voquill", "Voquill", "^Voquill", None)]:
    row("remove.dictation." + key, label, omarchy["remove.dictation"]["icon"], when="winakase-installed '%s'" % pattern,
        action=TERM + "'omarchy-pkg-drop %s'" % name if name else "winakase-open ms-settings:appsfeatures", **({} if name else {"description": "In Windows' list of apps"}))
# Development environments (windows/bin/winakase-dev-envs.ps1), in Omarchy's places.
for group in ("javascript", "php", "elixir"):
    for verb in ("install", "remove"): items["%s.development.%s" % (verb, group)] = {k: v for k, v in omarchy["install.development." + group].items() if k in ("icon", "iconFont", "label")}
for key, env, exe in [("rails", "ruby", "rails"), ("javascript.bun", "bun", "bun"), ("javascript.deno", "deno", "deno"), ("php.php", "php", "php"), ("php.symfony", "symfony", "symfony"), ("php.laravel", "laravel", "laravel"), ("clojure", "clojure", "clj"),
                      ("elixir.elixir", "elixir", "elixir"), ("elixir.phoenix", "phoenix", None), ("zig", "zig", "zig"), ("java", "java", "javac"), ("dotnet", "dotnet", "dotnet"),
                      ("ocaml", "ocaml", "opam"), ("scala", "scala", "scala-cli"), ("javascript.node", "node", "node")]:
    package("development", key, env, G["dev"], TERM + "'omarchy-install-dev-env %s'" % env, TERM + "'omarchy-remove-dev-env %s'" % env, "winakase-has " + (exe or "elixir"))
del items["install.development.elixir.phoenix"]["disabled"] # Elixir alone doesn't mean Phoenix is here
row("install.development.docker-dbs", omarchy["install.development.docker-dbs"]["label"], omarchy["install.development.docker-dbs"].get("icon"), action=TERM + "omarchy-install-docker-dbs", when="winakase-has docker")

package("service", "microsoft", "Microsoft", G["cloud"], TERM + "omarchy-install-service-microsoft", TERM + "omarchy-remove-service-microsoft", "winakase-shortcut web 'Microsoft Outlook'")
package("service", "google", "Google", G["cloud"], TERM + "omarchy-install-service-google", TERM + "omarchy-remove-service-google", "winakase-shortcut web 'Google Drive'")
package("gaming", "xbox-cloud", "Xbox Cloud Gaming", G["game"], TERM + "omarchy-install-gaming-xbox-cloud", TERM + "omarchy-remove-gaming-xbox-cloud", "winakase-shortcut web 'Xbox Cloud Gaming'")
for kind, short in (("webapp", "web"), ("tui", "tui")):
    items["install." + kind] = dict(omarchy["install." + kind])
    items["remove." + kind] = dict(omarchy["remove." + kind], when="winakase-shortcut " + short)

# ---------------------------------------------------------------- update
row("update.everything", "Everything", G["package"], action="omarchy-launch-floating-terminal-with-presentation omarchy-update", description="Apps, the Store, themes, Windows and Winakase")
row("update.winakase", "Winakase", G["package"], action="omarchy-launch-floating-terminal-with-presentation 'winakase-release install'", description="Its newest version")
row("update.automatic", "New Versions of Winakase", G["gear"])
row("update.automatic.on", "Install by Themselves", checked="winakase-updates on", action="omarchy-autoupdate on")
row("update.automatic.ask", "Tell Me", checked="winakase-updates ask", action="omarchy-autoupdate ask")
row("update.automatic.off", "Don't Look", checked="winakase-updates off", action="omarchy-autoupdate off")
row("update.rollback", "Go Back a Version", G["package"], action="omarchy-launch-floating-terminal-with-presentation omarchy-rollback", description="The Winakase before this one")
for id in ("config", "config.hyprland", "config.shell", "config.dock", "process", "hardware", "hardware.audio", "hardware.wifi", "hardware.bluetooth", "hardware.trackpad", "time"):
    items["update." + id] = dict(omarchy["update." + id])
items["update.process.shell"] = dict(omarchy["update.process.shell"], action="omarchy-restart-winakase")
for id in ("firmware", "password"): items["update." + id] = dict(omarchy["update." + id], action=omarchy["update." + id]["action"].split()[-1])
settings("update.windows", "Windows Update", "ms-settings:windowsupdate", G["windows"])
row("update.packages", "Packages", G["package"], action="winakase-pkg upgrade", description="winget, scoop and Chocolatey upgrades")
settings("update.store", "Store Apps", "ms-windows-store://downloadsandupdates", G["store"])

# ---------------------------------------------------------------- learn
row("learn.keybindings", "Keybindings", action=omarchy["learn.keybindings"]["action"])
settings("learn.omarchy", "Omarchy Manual", "https://learn.omacom.io/2/the-omarchy-manual", G["book"])
items["learn.hyprland"] = dict(omarchy["learn.hyprland"])
items["learn.herdr-keybindings"] = dict(omarchy["learn.herdr-keybindings"], when="winakase-has herdr")
items["learn.community"] = {k: v for k, v in omarchy["learn.community"].items() if k != "when"}
settings("learn.windows", "Windows Shortcuts",
         "https://support.microsoft.com/windows/keyboard-shortcuts-in-windows-dcc61a57-8ff0-cffe-9796-cb9706c75eec", G["windows"])
settings("learn.winget", "winget", "https://learn.microsoft.com/windows/package-manager/winget/", G["package"])

# ---------------------------------------------------------------- system
items["setup.security.ssh"] = dict(omarchy["setup.security.ssh"])
for id in ("publish", "revoke"): items["setup.security.ssh." + id] = {k: v for k, v in omarchy["setup.security.ssh." + id].items() if k != "when"}
items["system.about"] = dict(omarchy["system.about"])
items["system.screensaver"] = dict(omarchy["system.screensaver"])
for id in omarchy:
    if id.startswith("appearance.branding"): items[id] = dict(omarchy[id])
row("system.lock", "Lock", action="winakase-system lock")
row("system.suspend", "Sleep", action="winakase-system sleep", when="winakase-can sleep")
row("system.hibernate", "Hibernate", action="winakase-system hibernate", when="winakase-can hibernate")
row("system.logout", "Sign Out", action="winakase-system logout")
row("system.reboot", "Restart", action="winakase-system reboot", alt="system.firmware")
row("system.firmware", "Restart to BIOS", description="Restart into the UEFI firmware setup", action="winakase-system firmware")
row("system.shutdown", "Shut Down", action="winakase-system shutdown")
row("system.quit", "Quit Winakase", "󰗼", description="Back to the Windows desktop", action="winakase-quit")

# Omarchy's keys and scripts open menus by these names.
for id, entry in items.items():
    if omarchy.get(id, {}).get("aliases"): entry.setdefault("aliases", omarchy[id]["aliases"])

header = ("// Winakase's menu, generated by windows/menu/build-menu.py: edit that, not this.\n"
          "// Omarchy's structure, Windows' content. Your own rows go in\n"
          "// ~/.config/omarchy/extensions/omarchy-menu.jsonc, as on Omarchy.\n")
# The way out of the shell has been lost here before.
assert items["system.quit"]["action"] == "winakase-quit"
os.makedirs(os.path.dirname(OUT), exist_ok=True)
with open(OUT, "w", encoding="utf-8", newline="\n") as f:
    f.write(header + "{\n")
    ids = list(items)
    for i, id in enumerate(ids):
        f.write("  %s: %s%s\n" % (json.dumps(id), json.dumps(items[id], ensure_ascii=False, separators=(",", ":")), "," if i < len(ids) - 1 else ""))
    f.write("}\n")
print("%d rows -> %s" % (len(items), OUT))
