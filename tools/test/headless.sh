#!/bin/bash
# Runs the development build without a screen, beside a running Winakase: no windows, no
# hotkeys, no tray, its own state. Then runs the given script against it and quits it.
#   tools/test/headless.sh <seconds to settle, once loaded> <script.sh>
#   $cli in the script is winakase.exe; $data the state folder.
root=$(cd "$(dirname "$0")/../.." && pwd)
export data=$root/.sandbox/tmp/headless cli=$root/build/winakase.exe
export QT_QPA_PLATFORM=offscreen WINAKASE_INSTANCE=.test WINAKASE_NO_TRAY=1 WINAKASE_NO_TOASTS=1 WINAKASE_KEEP_TASKBAR=1
export WINAKASE_DATA=$(cygpath -m "$data") WINAKASE_HOME=$(cygpath -m "$data/home")
export PATH="/c/Qt/6.12.1/msvc2022_64/bin:$PATH"
mkdir -p "$data/home"
rm -f "$data/commands.tsv"
"$root/build/winakase-shell.exe" --no-wm --restage >"$data/out.txt" 2>&1 &
for _ in $(seq 60); do grep -q 'shell call hotkeys' "$data/out.txt" && break; sleep 0.5; done # loaded: the first start after a build is slow
sleep "$1"
bash "$2"; rc=$?
"$cli" quit
wait
exit $rc
