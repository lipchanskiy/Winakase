#!/bin/bash
# The screensaver, its switch, the file Windows starts, and pictures as text for its logo.
#   tools/test/headless.sh 12 tools/test/screensaver.sh
root=$(cd "$(dirname "$0")/../.." && pwd)
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
for _ in {1..40}; do grep -q 'command hotkeys' "$data/out.txt" && break; sleep 0.5; done
said() { grep -c "$1" "$data/out.txt"; }
branding=$data/home/.config/omarchy/branding
[[ -s $branding/screensaver.txt && -s $branding/about.txt ]]; check "both texts are there to edit" $? 0

# Only read here: Windows' choice of a screensaver is the user's, and never this test's file.
before=$(said 'screensaver: started')
"$cli" --in-shell winakase-screensaver on; check "off until it is chosen" $? 1
"$cli" --run omarchy-launch-screensaver; sleep 0.5; check "does not start while off" "$(said 'screensaver: started')" "$before"
"$cli" --run omarchy-launch-screensaver force; sleep 0.5; check "starts from the menu all the same" "$(said 'screensaver: started')" $((before + 1))
"$cli" --run omarchy-toggle-screensaver; sleep 0.5; check "switched on, Windows' settings choose it" "$(said 'desk.cpl,InstallScreenSaver .*Winakase.scr')" 1

# As Windows starts it. Nothing is seen: its window is offscreen.
cmp -s "$data/Winakase.scr" "$root/build/winakase-screensaver.exe"; check "the file for Windows is there" $? 0
cat >"$data/scr.ps1" <<'P'
param($scr)
$p = Start-Process $scr '/s' -PassThru
$drawing = { @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)").Count }
foreach ($i in 1..40) { if ((& $drawing) -or $p.HasExited) { break }; Start-Sleep -Milliseconds 100 }
"drawn by $(& $drawing)"
$child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" | Select-Object -First 1 -ExpandProperty ProcessId
$p.Kill()
foreach ($i in 1..50) { if (-not ($child -and (Get-Process -Id $child -ErrorAction Ignore))) { break }; Start-Sleep -Milliseconds 100 }
"left $(@(if ($child) { Get-Process -Id $child -ErrorAction Ignore }).Count)"
P
check "Windows' file has Winakase draw, and ends it" "$(pwsh -NoProfile -File "$(cygpath -w "$data/scr.ps1")" "$(cygpath -w "$data/Winakase.scr")" | tr -d '\r' | tr '\n' ' ')" "drawn by 1 left 0 "
rm -f "$data/scr.ps1"

out=$data/art.txt; rm -f "$out"
printf '<svg xmlns="http://www.w3.org/2000/svg" width="40" height="40"><rect x="10" y="10" width="20" height="20"/></svg>' >"$data/art.svg"
"$cli" --run omarchy-transcode-ascii "$data/art.svg" "$out" --mode block --width 4 --height 2 >/dev/null
check "a square as blocks" "$(tr -d '\r' <"$out")" $'████\n████'
"$cli" --run omarchy-transcode-ascii "$data/art.svg" "$out" --width 2 --height 1 >/dev/null
check "a square as dots" "$(tr -d '\r' <"$out")" "⣿⣿"
"$cli" --run omarchy-transcode-ascii "$data/no-such.png" "$out" >/dev/null 2>&1; check "no picture, no text" $? 1
rm -f "$data/art.svg" "$out"
exit $rc
