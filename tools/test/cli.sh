#!/bin/bash
# Checks of the command line that need no running shell: tools/test/cli.sh build/winakase.exe
cli=${1:-build/winakase.exe}
failed=0
export PATH="/c/Qt/6.12.1/msvc2022_64/bin:$PATH" # the development build finds Qt there
expect() { # <exit code> <text in the output> <arguments...>
  local code=$1 text=$2 out rc
  shift 2
  out=$("$cli" "$@" 2>&1); rc=$?
  if [[ $rc == "$code" && $out == *"$text"* ]]; then echo "ok    winakase $*"
  else echo "FAIL  winakase $* -> $rc: ${out:0:200}"; failed=1; fi
}
"${cli%winakase.exe}winakase-shell.exe" --prepare-commands || exit 1 # as each start of the shell does
out=$("$cli" 2>&1)
[[ $out != *"boot loader"* && $out != *"Boot loader"* && $out == *"Theme management"* ]] && echo "ok    help lists only groups that work" || { echo "FAIL  help groups"; failed=1; }
expect 0 "Tokyo Night" theme list
expect 0 "" version
expect 0 "" --version
expect 0 "" theme current
expect 0 "winakase theme list" theme --help
expect 0 "Usage:" theme list --help
expect 127 "Linux only. On Windows:" boot sync
expect 127 "doesn't work on Windows yet" hw display
expect 127 "Unknown" no-such-command
expect 0 "" cmd present ls
expect 0 "Weather unavailable" --run omarchy-i18n weather.unavailable
expect 0 "" --run omarchy-toggle winakase-cli-test on
expect 0 "" --run omarchy-toggle-enabled winakase-cli-test
expect 0 "" --run omarchy-toggle winakase-cli-test off
expect 1 "" --run omarchy-toggle-enabled winakase-cli-test
expect 0 "/c/" --run omarchy-theme-dir nord
expect 2 "" --run ../omarchy
expect 1 "" cmd present no-such-program
expect 2 "" --in-shell
out=$("$cli" theme list 2>&1 >/dev/null); [[ -z $out ]] && echo "ok    theme list has no errors" || { echo "FAIL  theme list: $out"; failed=1; }
out=$(WINAKASE_BASH='C:\\none\\bash.exe' "$cli" theme list </dev/null 2>&1); [[ $? == 127 && $out == *"Git.Git"* ]] && echo "ok    says what to install without Git" || { echo "FAIL  without Git: $out"; failed=1; }
out=$("$cli" --run omarchy-plugin-catalog 2>&1); [[ $out == *'"omarchy.'* && $out != *$'\r'* ]] && echo "ok    jq writes no CR" || { echo "FAIL  jq: ${out:0:200}"; failed=1; }
out=$("$cli" --bash 'gum --version; type -p gum' 2>&1); [[ $out == *"gum version"* && $out == */stage/tools/gum* ]] && echo "ok    gum runs, from the state folder" || { echo "FAIL  gum: ${out:0:200}"; failed=1; }
exit $failed
