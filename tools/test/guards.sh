#!/bin/bash
# The menu's conditions about what is installed, asked of the running test shell: a file, an
# app package, a program, each there and not there.
#   tools/test/headless.sh 12 tools/test/guards.sh
script=$'__omarchy_groups=1\n' want= n=0
ask() { # <expected 1|0> <condition>
  n=$((n + 1)); want+="t$n:w:$1"$'\n'
  script+="if { $2; } >/dev/null 2>&1; then echo t$n:w:1; else echo t$n:w:0; fi"$'\n'
}
ask 1 "winakase-file '%WINDIR%/explorer.exe'"
ask 0 "winakase-file '%WINDIR%/no-such-file.exe'"
ask 1 "winakase-appx Microsoft.WindowsStore_8wekyb3d8bbwe"
ask 0 "winakase-appx No.Such_8wekyb3d8bbwe"
ask 1 "winakase-installed \"^No such\" || winakase-appx Microsoft.WindowsStore_8wekyb3d8bbwe"
ask 1 "winakase-installed '^Microsoft Edge'"
ask 1 "winakase-has cmd"
ask 0 "winakase-has no-such-program"
ask 1 "! winakase-has no-such-program"
got=$(MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*' "$cli" --in-shell bash -c "$script" | tr -d '\r')
if [[ "$got" == "${want%$'\n'}" ]]; then echo "ok   $n conditions"; else echo "FAIL"; diff <(echo "$got") <(echo -n "$want"); exit 1; fi
