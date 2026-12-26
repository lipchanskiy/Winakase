#!/bin/bash
# The keys that start programs: PATH after an install, the offer to install what is missing,
# Obsidian's window by its class.
#   WINAKASE_DRY_RUN=1 tools/test/headless.sh 12 tools/test/keys.sh
# (dry: a terminal is not opened, only named)
root=$(cd "$(dirname "$0")/../.." && pwd)
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }

[[ $WINAKASE_DRY_RUN == 1 ]] || { echo "FAIL WINAKASE_DRY_RUN=1 is not set"; exit 1; }
for _ in {1..40}; do line=$(grep 'command hotkeys' "$data/out.txt" | tail -1); [[ -n $line ]] && break; sleep 0.5; done
[[ -n $line ]] || { echo "FAIL no hotkeys"; exit 1; }
echo "     ${line#*bindings: }"
for name in omarchy-launch-terminal-herdr omarchy-menu-herdr-keybindings omarchy-launch-or-focus omarchy-launch-tui; do
  [[ "${line#*Windows:}" != *"$name"* ]]; check "a key runs $name" $? 0
done

# Pressed: the program, or the offer when it is missing.
press() { # <chord> <program> <its name>
  local want="$3, which is not installed: offered" ran
  type -P "$2" >/dev/null && want="$3, which is here"
  "$cli" --in-shell omarchy-menu-keybindings --dispatch winakase "$1" >/dev/null 2>&1
  for _ in {1..10}; do ran=$(grep 'commands: a key for' "$data/out.txt" | tail -1 | tr -d '\r'); [[ $ran == *"$want" ]] && break; sleep 0.3; done
  check "$1" "${ran#*a key for }" "$want"
}
press "SUPER + SHIFT + T" btop btop
press "SUPER + SHIFT + D" lazydocker lazydocker
press "SUPER + CTRL + RETURN" herdr Herdr
press "SUPER + SHIFT + ALT + M" cliamp cliamp
"$cli" --in-shell omarchy-menu-keybindings | grep -q 'Obsidian'; check "Obsidian has its key" $? 0
"$cli" --in-shell omarchy-menu-keybindings | grep -q 'Passwords'; check "1Password has its key" $? 0

# A command started from a program with an old PATH finds what is in the account's.
mine=$(powershell -NoProfile -Command '[Environment]::GetEnvironmentVariable("Path","User").Split(";") | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1' | tr -d '\r')
want=$(cygpath -u "$mine"); want=${want%/}
got=$(PATH=/usr/bin:/c/Windows/System32:/c/Qt/6.12.1/msvc2022_64/bin "$cli" --bash 'printf "%s\n" "$PATH"' | tr ':' '\n' | sed 's:/$::' | grep -cixF "$want")
check "the account's PATH reaches a command" "$got" 1

pattern='^obsidian(\.exe)?$'
jq=$root/build-tools/x64/jq.exe
for class in Obsidian.exe obsidian; do
  check "class $class is Obsidian" "$("$jq" -nr --arg c "$class" --arg p "$pattern" '$c|test("\\b" + $p + "\\b";"i")' | tr -d '\r')" true
done
check "a page about Obsidian is not" "$("$jq" -nr --arg c "Obsidian - Google Chrome" --arg p "$pattern" '$c|test("\\b" + $p + "\\b";"i")' | tr -d '\r')" false

# The offer, with stand-ins for the installer and the command line.
stub=$(mktemp -d)
printf '#!/bin/bash\necho "add $*" >>"$LOG"; exit ${ADD:-0}\n' >"$stub/omarchy-pkg-add"
printf '#!/bin/bash\necho "start ${*:4}" >>"$LOG"\n' >"$stub/cli"
chmod +x "$stub"/*
offer() { : >"$stub/log"; printf "$1" | LOG=$stub/log ADD=${2:-0} WINAKASE_CLI=$stub/cli PATH=$stub:$PATH bash "$root/windows/tools-bin/winakase-offer" btop btop omarchy-launch-tui btop >/dev/null 2>&1; tr '\n' '|' <"$stub/log"; }
check "Enter installs and starts" "$(offer '\n')" "add btop|start omarchy-launch-tui btop|"
check "n does nothing" "$(offer 'n\n')" ""
check "a failed install starts nothing" "$(offer 'y\n\n' 1)" "add btop|"
rm -r "$stub"
exit $rc
