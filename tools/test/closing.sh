#!/bin/bash
# Windows whose program is ended leave no empty tile behind (closing.ps1).
#   tools/test/closing.sh [winakase-shell.exe]
root=$(cd "$(dirname "$0")/../.." && pwd); data=$root/.sandbox/tmp/headless
mkdir -p "$data/home"; printf 'ONE 0 0 1920 1200\n' >"$data/one.txt"
export PATH="/c/Qt/6.12.1/msvc2022_64/bin:$PATH" QT_QPA_PLATFORM=offscreen WINAKASE_INSTANCE=.test WINAKASE_NO_TRAY=1 WINAKASE_NO_TOASTS=1 WINAKASE_KEEP_TASKBAR=1 WINAKASE_WM_FILTER=wktest-
export WINAKASE_DATA=$(cygpath -m "$data") WINAKASE_HOME=$(cygpath -m "$data/home") WINAKASE_TEST_MONITORS=$(cygpath -m "$data/one.txt")
timeout 70 pwsh -NoProfile -File "$(cygpath -w "$root/tools/test/closing.ps1")" "$(cygpath -w "${1:-$root/build/winakase-shell.exe}")" "$(cygpath -w "$root/build/winakase.exe")"
