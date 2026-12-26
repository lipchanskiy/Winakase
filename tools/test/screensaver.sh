#!/bin/bash
# The screensaver, its switch, and pictures as text for its logo.
#   tools/test/headless.sh 12 tools/test/screensaver.sh
root=$(cd "$(dirname "$0")/../.." && pwd)
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
for _ in {1..40}; do grep -q 'command hotkeys' "$data/out.txt" && break; sleep 0.5; done
starts() { grep -c 'screensaver: on' "$data/out.txt"; }
branding=$data/home/.config/omarchy/branding flag=$data/home/.local/state/omarchy/toggles/screensaver-off
[[ -s $branding/screensaver.txt && -s $branding/about.txt ]]; check "both texts are there to edit" $? 0

rm -f "$flag"; before=$(starts)
"$cli" --run omarchy-toggle-screensaver >/dev/null 2>&1; [[ -f $flag ]]; check "switched off" $? 0
"$cli" --run omarchy-launch-screensaver; sleep 0.5; check "does not start while off" "$(starts)" "$before"
"$cli" --run omarchy-launch-screensaver force; sleep 0.5; check "starts from the menu all the same" "$(starts)" $((before + 1))
"$cli" --run omarchy-toggle-screensaver >/dev/null 2>&1; [[ ! -f $flag ]]; check "switched on" $? 0

out=$data/art.txt; rm -f "$out"
printf '<svg xmlns="http://www.w3.org/2000/svg" width="40" height="40"><rect x="10" y="10" width="20" height="20"/></svg>' >"$data/art.svg"
"$cli" --run omarchy-transcode-ascii "$data/art.svg" "$out" --mode block --width 4 --height 2 >/dev/null
check "a square as blocks" "$(tr -d '\r' <"$out")" $'████\n████'
"$cli" --run omarchy-transcode-ascii "$data/art.svg" "$out" --width 2 --height 1 >/dev/null
check "a square as dots" "$(tr -d '\r' <"$out")" "⣿⣿"
"$cli" --run omarchy-transcode-ascii "$data/no-such.png" "$out" >/dev/null 2>&1; check "no picture, no text" $? 1
rm -f "$data/art.svg" "$out"
exit $rc
