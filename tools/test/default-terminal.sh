#!/bin/bash
# The default terminal: Windows Terminal until another is chosen, Rex only where it is.
#   WINAKASE_DRY_RUN=1 tools/test/headless.sh 1 tools/test/default-terminal.sh
[[ $WINAKASE_DRY_RUN == 1 ]] || { echo "FAIL WINAKASE_DRY_RUN=1 is not set"; exit 1; }
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
rm -f "$data/home/.local/state/omarchy/defaults/terminal"
run() { "$cli" --run "$@" 2>/dev/null | tr -d '\r'; }
checked() { "$cli" --in-shell bash -c $'__omarchy_groups=1\nif { winakase-default terminal '"$1"$'; } >/dev/null 2>&1; then echo a:w:1; else echo a:w:0; fi' | tr -d '\r'; }
check "Windows Terminal at first" "$(run omarchy-default-terminal)" wt
check "checked in the menu" "$(checked wt)" a:w:1
"$cli" --run omarchy-default-terminal kitty >/dev/null 2>&1; check "an unknown one is refused" $? 1
if [[ -x $(cygpath -u "$LOCALAPPDATA")/Superlogical/Rex/bin/rex.exe ]]; then
  run omarchy-default-terminal rex
  check "Rex chosen" "$(run omarchy-default-terminal)" rex
  check "checked in the menu" "$(checked rex)" a:w:1
  check "Super + Enter opens it" "$(run omarchy-launch-terminal)" "rex app $(cygpath -w "$data/home")"
  [[ $(run omarchy-launch-terminal btop) == *"<btop>"* ]]; check "a program keeps a window of its own" $? 0
  run omarchy-default-terminal wt
  check "and back" "$(run omarchy-default-terminal)" wt
else
  "$cli" --run omarchy-default-terminal rex >/dev/null 2>&1; check "Rex is refused where it isn't" $? 1
fi
exit $rc
