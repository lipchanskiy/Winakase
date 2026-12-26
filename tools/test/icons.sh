#!/bin/bash
# Omarchy's icon sets: chosen, drawn in the theme's colours, on Windows' programs, and the
# preview of a set of one's own.
#   tools/test/headless.sh 12 tools/test/icons.sh
root=$(cd "$(dirname "$0")/../.." && pwd)
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
current=$data/home/.local/state/omarchy/current own=$data/home/.config/omarchy/icons/winakase-test
drawn() { grep -oE '[0-9]+ drawn' "$data/out.txt" | tail -1 | cut -d' ' -f1; }
wait_drawn() { for _ in {1..30}; do n=$(drawn); (($1)) && return 0; sleep 0.5; done; return 1; } # an expression of n
for _ in {1..40}; do grep -q 'command hotkeys' "$data/out.txt" && break; sleep 0.5; done

"$cli" --run omarchy-icons-set papercraft; check "papercraft is set" $? 0
[[ $(find "$current/icons" -name '*.svg' | wc -l) -gt 100 ]]; check "its icons are drawn" $? 0
! grep -lq '{{' "$current/icons"/*.svg; check "in the theme's colours" $? 0
wait_drawn 'n > 0'; check "programs show them ($n)" $? 0
"$cli" --run omarchy-icons-set original; wait_drawn 'n == 0'; check "the programs' own come back" $? 0

mkdir -p "$own"; cp "$root/vendor/omarchy/icons/papercraft/slack.svg.tpl" "$root/vendor/omarchy/icons/papercraft/vscode.svg.tpl" "$own/"
"$cli" --run omarchy-icons-list | grep -q 'Winakase Test'; check "one's own set is listed" $? 0
"$cli" --run omarchy-icons-preview "$own" "$data/preview.png"; check "its preview is drawn" $? 0
[[ $(head -c 4 "$data/preview.png" | tail -c 3) == PNG ]]; check "as a picture" $? 0
"$cli" --run omarchy-icons-remove winakase-test >/dev/null 2>&1; [[ ! -d $own ]]; check "and removed" $? 0

# Every name in the table is a drawing.
missing=$(grep -v '^ *\(#\|$\)' "$root/windows/icons.txt" | tr -d '\r' | while read -r _ name; do [[ -f $root/vendor/omarchy/icons/papercraft/$name.svg.tpl || -f $root/vendor/omarchy/icons/papercraft/$name.svg ]] || echo "$name"; done)
check "the table names real drawings" "$missing" ""
"$cli" --run omarchy-icons-set papercraft
exit $rc
