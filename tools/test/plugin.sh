#!/bin/bash
# Runs one plugin in a shell of its own without a screen: its own folders, no windows, no
# hotkeys. Says what the log has about it and leaves pictures of its windows.
#   tools/test/plugin.sh <folder of the plugin> [open]    open: also opens its panel
root=$(cd "$(dirname "$0")/../.." && pwd); src=$1; id=$(basename "$src")
data=$root/.sandbox/tmp/plug/$id cli=$root/build/winakase.exe; mkdir -p "$data/home/.config/winakase/plugins"
export QT_QPA_PLATFORM=offscreen QT_QPA_FONTDIR='C:\Windows\Fonts' WINAKASE_INSTANCE=.$id WINAKASE_NO_TRAY=1 WINAKASE_NO_TOASTS=1 WINAKASE_KEEP_TASKBAR=1
export WINAKASE_DATA=$(cygpath -m "$data") WINAKASE_HOME=$(cygpath -m "$data/home")
export PATH="/c/Qt/6.12.1/msvc2022_64/bin:$PATH"
to=$data/home/.config/winakase/plugins/$id
[[ -d $to ]] || cp -r "$src" "$to"
echo "$id" >"$data/home/.config/winakase/plugins-allowed"
rm -rf "$data/captures"
"$root/build/winakase-shell.exe" --no-wm --restage --exit-after "${SECONDS_UP:-34}" >"$data/out.txt" 2>&1 &
for i in $(seq 40); do grep -q "shell call hotkeys\|idle-monitor: active" "$data/out.txt" && break; sleep 0.5; done; sleep 2
"$cli" plugin enable "$id" </dev/null >"$data/enable.txt" 2>&1; echo "enable rc $?" >>"$data/enable.txt"; sleep 4
[[ -z $2 ]] || "$cli" --in-shell omarchy-shell shell toggle "$id" '{}' >>"$data/enable.txt" 2>&1
wait
echo "=== $id: $(tail -2 "$data/enable.txt" | tr '\n' ' ' | cut -c1-160)"
grep -aE "$id|crash:|\[critical" "$data/out.txt" | grep -avE "\[debug\]|ted for C|\[info\] (winakase|staging)" | sed -E "s#file:///[^ ]*/plugins/$id/##g; s#\(file:.*##" | cut -c14-230 | sort | uniq -c | sort -rn | head -12
ls "$data/captures" 2>/dev/null | grep -v "winakase-b" | sed 's/^/   picture: /'
