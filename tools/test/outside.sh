#!/bin/bash
# The process outside the package that restarts, rolls back and removes Winakase: it is
# really started here, in both PowerShells, with a line that only writes a file.
root=$(cd "$(dirname "$0")/../.." && pwd); dir=$(mktemp -d); w=$(cygpath -w "$dir"); rc=0
cat >"$dir/line.ps1" <<'P'
param($scripts, $file)
. (Join-Path $scripts 'winakase-outside.ps1')
Start-Outside ((Get-WaitLine 'C:\it''s not here') + "Set-Content '$file' `$all.Count")
P
for ps in pwsh powershell; do
  said=$($ps -NoProfile -ExecutionPolicy Bypass -File "$w\\line.ps1" "$(cygpath -w "$root/windows/bin")" "$w\\$ps" | tr -d '\r')
  for _ in $(seq 40); do [[ -s $dir/$ps ]] && break; sleep 0.5; done
  if [[ $said == True && $(tr -d '\r\n' <"$dir/$ps" 2>/dev/null) == 0 ]]; then echo "ok   $ps"; else echo "FAIL $ps: $said $(cat "$dir/$ps" 2>&1)"; rc=1; fi
done
for f in "$root"/windows/bin/*.ps1; do echo "$(cygpath -w "$f")"; done >"$dir/list"
bad=$(pwsh -NoProfile -Command "Get-Content '$w\\list' | % { \$e = \$null; [void][Management.Automation.Language.Parser]::ParseFile(\$_, [ref]\$null, [ref]\$e); if (\$e) { \"\$_ \$(\$e[0])\" } }")
if [[ -z $bad ]]; then echo "ok   every script reads"; else echo "FAIL $bad"; rc=1; fi
rm -r "$dir"; exit $rc
