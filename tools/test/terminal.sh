#!/bin/bash
# What the menu opens in a terminal, as Windows Terminal runs it but in this one: the logo,
# commands of all three kinds (bash, PowerShell, jq) and the texts. Every one must be found.
#   tools/test/headless.sh 12 tools/test/terminal.sh
bad=0
in_terminal() { # as xdg-terminal-exec hands it over
  local words; words=$(mktemp)
  printf '%s\0' bash -c "$1" >"$words"
  MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*' "$cli" --terminal "$(cygpath -w "$words")" 2>&1
}
expect() { # <name> <command> <pattern>
  local out; out=$(in_terminal "$2")
  if grep -qE "$3" <<<"$out" && ! grep -qE "No such file|not recognized|command not found|done\.(failed|success)" <<<"$out"; then echo "ok   $1"
  else echo "FAIL $1"; sed 's/^/     /' <<<"$out" | head -6; bad=1; fi
}
expect logo 'TERM=xterm omarchy-show-logo' '██'
expect texts 'omarchy-i18n done.failed 1; echo; omarchy-i18n done.success' 'Fail|Done|Press'
expect update 'omarchy-update --nonsense' 'Usage: omarchy update'
expect jq 'echo "{\"a\":5}" >"$HOME/t.json"; jq .a "$HOME/t.json"' '^5'
expect packages 'WINAKASE_DRY_RUN=1 omarchy-pkg-add handy-bin' 'andy'
exit $bad
