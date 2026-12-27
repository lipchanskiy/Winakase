#!/bin/bash
# No default agent yet: the console's terminal asks for one, keeps it and starts it. gum is
# a stand-in that takes the first line; no agent is started.
#   WINAKASE_DRY_RUN=1 tools/test/headless.sh 1 tools/test/agent.sh
[[ $WINAKASE_DRY_RUN == 1 ]] || { echo "FAIL WINAKASE_DRY_RUN=1 is not set"; exit 1; }
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
default=$data/home/.config/winakase/defaults/agent; old=$(cat "$default" 2>/dev/null); rm -f "$default"
out=$("$cli" --run omarchy-agent --pick | tr -d '\r')
[[ $out == *"<--run>"*"<omarchy-agent>"*"<--inline>"*"<--pick>"* ]]; check "a terminal opens to ask" $? 0
root=$(cd "$(dirname "$0")/../.." && pwd)
said=$(HOME="$data/home" WINAKASE_EXE="$cli" powershell -NoProfile -ExecutionPolicy Bypass -Command ". '$(cygpath -w "$root/windows/bin/winakase-agents.ps1")'; function Find-Agent(\$n) { \$n -eq 'codex' }; function Get-Command { }; function Read-Host { '1' }; Select-Agent" 2>&1 | tr -d '\r' | tail -1)
check "one that is here comes first" "$said" codex
mkdir -p "${default%/*}"; echo claude >"$default"
check "one chosen before isn't asked for" "$(WINAKASE_AGENT_DRYRUN=1 "$cli" --run omarchy-agent --pick | grep -c 'choose')" 0
if [[ -n $old ]]; then echo "$old" >"$default"; else rm -f "$default"; fi
exit $rc
