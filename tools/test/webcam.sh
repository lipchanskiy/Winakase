#!/bin/bash
# A recording with the webcam overlay in its corner: its place, its sizes, its end. Without a
# device named, the picture is a drawing and no camera is turned on.
#   export WINAKASE_RECORD_AREA=0,0,960,540 OMARCHY_SCREENRECORD_DIR=<a folder to empty after>
#   tools/test/headless.sh 1 tools/test/webcam.sh          (shows the overlay for some seconds)
#   WEBCAM=video0 tools/test/headless.sh 1 tools/test/webcam.sh          (turns the camera on)
export WINAKASE_RECORD_AREA # headless.sh's shell must have it: 0,0,960,540
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
rect() { # the overlay's size, or none
  python -c '
import ctypes as c, ctypes.wintypes as w
u=c.windll.user32; u.SetProcessDPIAware(); u.FindWindowW.restype=w.HWND
h=u.FindWindowW("WebcamOverlay",None); r=w.RECT()
print("%dx%d"%(r.right-r.left,r.bottom-r.top) if h and u.GetWindowRect(w.HWND(h),c.byref(r)) else "none")' | tr -d '\r'
}
processes() { powershell -NoProfile -Command '@(Get-CimInstance Win32_Process | Where-Object { $_.Name -eq "winakase-shell.exe" -and $_.CommandLine -like "*--webcam*" }).Count' | tr -d '\r'; }
state() { "$cli" --run omarchy-capture-screenrecording --status >/dev/null 2>&1 && echo on || echo off; }
[[ $WINAKASE_RECORD_AREA == 0,0,960,540 ]] || { echo "FAIL set WINAKASE_RECORD_AREA=0,0,960,540"; exit 1; }
check "a list of cameras" "$("$cli" --run omarchy-capture-webcam-list | grep -vcE '^video[0-9]+  .')" 0
"$cli" --run omarchy-capture-screenrecording --fullscreen --with-webcam --webcam-device="${WEBCAM:-test}"
for _ in $(seq 40); do [[ $(state) == on ]] && break; sleep 0.25; done
check "recording" "$(state)" on
check "a process of its own" "$(processes)" 1
check "a quarter of the height" "$(rect)" 120x135
"$cli" --run omarchy-capture-webcam-resize larger; sleep 0.3; check "larger" "$(rect)" 162x182
"$cli" --run omarchy-capture-webcam-resize larger; sleep 0.3; check "no larger than large" "$(rect)" 162x182
"$cli" --run omarchy-capture-webcam-resize small; sleep 0.3; check "small" "$(rect)" 86x97
"$cli" --run omarchy-capture-webcam-resize reset; sleep 1; check "reset" "$(rect)" 120x135
"$cli" --run omarchy-capture-screenrecording --stop-recording
for _ in $(seq 40); do [[ $(state) == off ]] && break; sleep 0.25; done
sleep 1
check "stopped" "$(state)" off
check "the camera's window is gone" "$(rect)" none
check "and its process" "$(processes)" 0
exit $rc
