#!/bin/bash
# The shell never waits for Windows' Wi-Fi service. Reads only: nothing is joined or switched.
#   tools/test/headless.sh 1 tools/test/wifi.sh                            # the service as it is
#   WINAKASE_SLOW_WIFI=25000 tools/test/headless.sh 0 tools/test/wifi.sh   # as if it didn't answer
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
grep -q 'shell call hotkeys' "$data/out.txt"; check "the shell has loaded" $? 0
start=$(date +%s%N)
timeout 8 "$cli" --in-shell winakase-themed windows >/dev/null 2>&1; [[ $? != 124 ]]; check "it answers" $? 0
echo "     in $(( ($(date +%s%N) - start) / 1000000 )) ms"
if [[ -n $WINAKASE_SLOW_WIFI ]]; then
  ! grep -q 'network: Wi-Fi is there' "$data/out.txt"; check "before the Wi-Fi service did" $? 0
elif [[ -n $(netsh wlan show interfaces | grep -i guid) ]]; then
  for _ in $(seq 20); do grep -q 'network: Wi-Fi is there' "$data/out.txt" && break; sleep 0.25; done
  grep 'network: Wi-Fi is there' "$data/out.txt" | grep -qv ' 0 networks'; check "it has the Wi-Fi networks" $? 0
fi
exit $rc
