#!/bin/bash
# A program installed while the shell runs is in its list of apps, and gone once removed: a
# shortcut in a folder of the Start menu that was there before, which only Windows tells of.
#   tools/test/headless.sh 12 tools/test/apps.sh
count() { grep -oE 'apps: [0-9]+ apps' "$data/out.txt" "$data"/*.log 2>/dev/null | tail -1 | grep -oE '[0-9]+ apps' | cut -d' ' -f1; }
until_count() { for _ in $(seq 40); do [[ "$(count)" == "$1" ]] && return 0; sleep 0.5; done; return 1; }
menu="$(cygpath -u "$APPDATA")/Microsoft/Windows/Start Menu/Programs"
dir="$menu/Winakase Test $$"; link="$dir/Winakase Test App $$.lnk"
trap 'rm -f "$link"; rmdir "$dir" 2>/dev/null' EXIT
rc=0
mkdir "$dir"; sleep 13 # past both looks the new folder itself causes
before=$(count)
[[ -n "$before" ]] || { echo "FAIL no list of apps in the log"; exit 1; }
LINK=$(cygpath -w "$link") powershell -NoProfile -Command '$s=(New-Object -ComObject WScript.Shell).CreateShortcut($env:LINK);$s.TargetPath="$env:windir\System32\where.exe";$s.Arguments="winakase-test";$s.Save()'
if until_count $((before + 1)); then echo "ok   new app listed"; else echo "FAIL new app: $(count), was $before"; rc=1; fi
rm -f "$link"
if until_count "$before"; then echo "ok   removed app gone"; else echo "FAIL removed app: $(count), was $before"; rc=1; fi
exit $rc
