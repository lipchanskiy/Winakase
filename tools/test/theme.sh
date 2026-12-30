#!/bin/bash
# A theme and a background are chosen, in the test copy only: every app outside it is left out
# first, and Windows' own colours are compared before and after.
#   tools/test/headless.sh 1 tools/test/theme.sh
root=$(cd "$(dirname "$0")/../.." && pwd)
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
state=$data/home/.local/state/omarchy
mkdir -p "$state/toggles"
for app in windows terminal vscode zed vscode-insiders codium cursor obsidian chrome claude herdr-app pi t3code; do touch "$state/toggles/skip-$app-theme-changes"; done
colours() { reg query 'HKCU\Software\Microsoft\Windows\DWM' //v AccentColor; reg query 'HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize' //v AppsUseLightTheme; }
before=$(colours)
for theme in nord gruvbox; do
  out=$("$cli" --run omarchy-theme-set "$theme" 2>&1); check "$theme is set" "$?" 0
  [[ $out != *failed* ]]; check "with nothing failed${out:+ ($(tail -1 <<<"$out" | cut -c1-120))}" $? 0
  check "it is the current one" "$("$cli" --run omarchy-theme-current | tr -d '\r' | tr 'A-Z' 'a-z')" "$theme"
done
picture=$data/picture.png; cp "$root/vendor/omarchy/icon.png" "$picture"; echo "no picture" >"$data/no-picture.png"
"$cli" --run omarchy-theme-bg-set "$(cygpath -m "$picture")" >"$data/bg.txt" 2>&1; check "a background is set ($(tail -1 "$data/bg.txt" | cut -c1-120))" $? 0
"$cli" --run omarchy-theme-bg-current | grep -qi picture; check "it is the current one" $? 0
"$cli" --run omarchy-theme-bg-set "$(cygpath -m "$data/no-picture.png")" >/dev/null 2>&1; check "a file that is no picture is refused" $? 1
check "the console starts the agent" "$("$cli" --run omarchy-default-qconsole | tr -d '\r')" agent
"$cli" --run omarchy-default-qconsole terminal; check "or a terminal" "$("$cli" --run omarchy-default-qconsole | tr -d '\r')" terminal
rm -f "$data/home/.config/omarchy/defaults/qconsole"
[[ $(colours) == "$before" ]]; check "Windows' own colours are as they were" $? 0
exit $rc
