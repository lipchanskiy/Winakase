#!/bin/bash
# Obsidian follows the theme and gets its own look back, in the test copy's own home, with a
# vault whose folders are marked read-only, as OneDrive does it.
#   tools/test/headless.sh 1 tools/test/obsidian.sh
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
state=$data/home/.local/state/omarchy
vault=$data/home/vault; app=$data/home/windows/APPDATA/obsidian
mkdir -p "$state/toggles" "$vault/.obsidian/themes" "$app"
for a in windows terminal vscode zed chrome claude herdr-app pi t3code; do touch "$state/toggles/skip-$a-theme-changes"; done
rm -f "$state/toggles/skip-obsidian-theme-changes"
printf '{"vaults":{"a":{"path":"%s"}}}' "$(cygpath -m "$vault")" >"$app/obsidian.json"
printf '{\n  "showRibbon": true\n}' >"$vault/.obsidian/appearance.json"
cp "$vault/.obsidian/appearance.json" "$data/obsidian-before.json"
"$cli" --run omarchy-theme-set nord >/dev/null 2>&1; check "a theme is set" $? 0
for _ in $(seq 40); do grep -q Winakase "$vault/.obsidian/appearance.json" && break; sleep 0.25; done
check "the vault uses it" "$(grep -c '"cssTheme": "Winakase"' "$vault/.obsidian/appearance.json")" 1
[[ -s $vault/.obsidian/themes/Winakase/theme.css ]]; check "and has it" $? 0
attrib +R "$(cygpath -w "$vault/.obsidian/themes/Winakase")"
"$cli" --in-shell winakase-theme-app obsidian off; check "left out" $? 0
cmp -s "$vault/.obsidian/appearance.json" "$data/obsidian-before.json"; check "its own settings are back, letter for letter" $? 0
[[ ! -e $vault/.obsidian/themes/Winakase ]]; check "the theme's folder is gone, read-only or not" $? 0
[[ -d $vault/.obsidian/themes ]]; check "the user's themes folder stays" $? 0
exit $rc
