#!/bin/bash
# Monitors without having them: which block each gets, and the pointer deciding which one is
# in use, on two made-up ones side by side. No hotkeys, and only windows named wktest-*.
#   tools/test/monitors.sh
root=$(cd "$(dirname "$0")/../.." && pwd); data=$root/.sandbox/tmp/headless; rc=0
mkdir -p "$data/home"
export PATH="/c/Qt/6.12.1/msvc2022_64/bin:$PATH" QT_QPA_PLATFORM=offscreen WINAKASE_INSTANCE=.test WINAKASE_NO_TRAY=1 WINAKASE_NO_TOASTS=1 WINAKASE_KEEP_TASKBAR=1 WINAKASE_WM_FILTER=wktest-
export WINAKASE_DATA=$(cygpath -m "$data") WINAKASE_HOME=$(cygpath -m "$data/home")
run() { local out; out=$(WINAKASE_SELFTEST=$1 timeout 40 "$root/build/winakase-shell.exe" $2 2>&1 | grep -E 'selftest:|the pointer is on|wm: monitors' | sed 's/^[^]]*\] //'); echo "$out"; [[ $out == *"done, 0 failure"* ]] || rc=1; }
run monitors --no-wm
printf 'LEFT -1920 65 1920 1080\nRIGHT 0 0 1920 1200\n' >"$data/two.txt"
WINAKASE_TEST_MONITORS=$(cygpath -m "$data/two.txt") run pointer
exit $rc
