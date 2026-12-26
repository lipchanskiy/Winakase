"""Every row of Winakase's menu must do something: each command its rows run or ask exists,
and every name Omarchy's keys open a menu by leads to a row. Run: python tools/test/menu.py"""
import json, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OMARCHY = os.path.join(ROOT, "vendor", "omarchy")

def text(*path):
    return open(os.path.join(*path), encoding="utf-8").read()

rows = json.loads("\n".join(l for l in text(ROOT, "windows", "overlay", "default", "omarchy", "omarchy-menu.jsonc").split("\n") if not l.startswith("//")))
table = [l.split(None, 2) for l in text(ROOT, "windows", "commands.txt").split("\n") if l.strip() and not l.startswith("#")]
builtin = set(re.findall(r'QLatin1String\("([\w.-]+)"\)', text(ROOT, "src", "qs", "commands.cpp") + text(ROOT, "src", "qs", "capture.cpp") + text(ROOT, "src", "qs", "menustate.cpp")))

own = set(re.findall(r'"((?:omarchy|winakase)-[\w-]+)"', text(ROOT, "src", "own_commands.h")))

def works(name):
    if name in own: return True
    if any(os.path.exists(os.path.join(ROOT, "windows", *p)) for p in (("tools-bin", name), ("bin", name + ".ps1"))): return True
    for glob, status, *_ in table:
        if re.fullmatch(re.escape(glob).replace(r"\*", ".*"), name): return status in ("as-is", "shell", "no", "nothing")
    return name in builtin

bad = []
for id, row in rows.items():
    for field in ("action", "when", "checked", "disabled"):
        for name in re.findall(r"(?<![\w/-])((?:omarchy|winakase)-[\w-]+)", row.get(field, "")):
            if not works(name): bad.append("%s: %s runs %s, which doesn't work" % (id, field, name))
    parent = id.rpartition(".")[0]
    if parent and parent not in rows: bad.append("%s: no menu %s" % (id, parent))
    if not row.get("action") and not row.get("provider") and not any(i.startswith(id + ".") for i in rows): bad.append("%s: an empty menu" % id)

names = {"root"} | set(rows) | {a for r in rows.values() for a in r.get("aliases", [])}
bindings = os.path.join(OMARCHY, "default", "hypr", "bindings")
for file in (f for f in os.listdir(bindings) if f.endswith(".lua")):
    for route in re.findall(r'\{ menu = "([^"]+)"', text(bindings, file)):
        if route not in names: bad.append("%s: a key opens the menu %s, which isn't there" % (file, route))

print("\n".join(bad) or "%d rows, all lead somewhere" % len(rows))
sys.exit(bool(bad))
