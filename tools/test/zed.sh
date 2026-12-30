#!/bin/bash
# Zed follows the theme, in the test copy's own home: a settings file as people write it, a dark
# and a light theme, then its own look again, letter for letter.
#   tools/test/headless.sh 1 tools/test/zed.sh
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
state=$data/home/.local/state/omarchy
zed=$data/home/windows/APPDATA/Zed
mkdir -p "$state/toggles" "$zed"
for app in windows terminal vscode obsidian chrome claude herdr-app pi t3code; do touch "$state/toggles/skip-$app-theme-changes"; done
rm -f "$state/toggles/skip-zed-theme-changes" "$zed/themes/winakase.json"
printf '// Zed settings\n{\n  "ui_font_size": 16,\n  "theme": {\n    "mode": "dark", // mine\n    "light": "One Light",\n    "dark": "Nord Dark",\n  },\n  "vim_mode": true,\n}\n' >"$zed/settings.json"
cp "$zed/settings.json" "$data/zed-before.json"
look() { python -c "
import json,re,sys
t=json.load(open(sys.argv[1]))['themes'][0]; s=t['style']
def colours(x):
    if isinstance(x,dict):
        for k,v in x.items():
            if k not in('font_style','font_weight'): yield from colours(v)
    elif isinstance(x,list):
        for v in x: yield from colours(v)
    else: yield x
bad=[c for c in colours(s) if not re.fullmatch('#[0-9a-f]{8}',str(c).lower())]
print(t['name'],t['appearance'],len(bad),len(s['players']))" "$(cygpath -m "$zed/themes/winakase.json")" | tr -d '\r'; }
until_ok() { for _ in $(seq 40); do "$@" && return; sleep 0.25; done; } # the apps follow a moment after the command
is_look() { grep -q "\"appearance\": \"$1\"" "$zed/themes/winakase.json" 2>/dev/null && grep -q '"theme": "Winakase"' "$zed/settings.json"; }
for theme in nord:dark flexoki-light:light; do
  "$cli" --run omarchy-theme-set "${theme%:*}" >/dev/null 2>&1; check "${theme%:*} is set" $? 0
  until_ok is_look "${theme#*:}"
  check "Zed has it, ${theme#*:}, every colour a colour" "$(look)" "Winakase ${theme#*:} 0 8"
  check "and uses it" "$(grep -c '"theme": "Winakase"' "$zed/settings.json")" 1
done
check "the other settings stay" "$(grep -c 'ui_font_size\|vim_mode\|// Zed settings' "$zed/settings.json")" 3
"$cli" --in-shell winakase-theme-app zed off; check "left out" $? 0
cmp -s "$zed/settings.json" "$data/zed-before.json"; check "its own settings are back, letter for letter" $? 0
[[ ! -e $zed/themes/winakase.json ]]; check "and the theme's file is gone" $? 0
"$cli" --run omarchy-theme-set nord >/dev/null 2>&1; sleep 3
cmp -s "$zed/settings.json" "$data/zed-before.json"; check "a new theme leaves it alone" $? 0
exit $rc
