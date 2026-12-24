#!/bin/bash
# Checks windows/tools-bin: tools/test/tools-bin.sh, in Git's bash. Opens no windows.
# The clipboard's text is put back at the end and never shown; with anything else on the
# clipboard (a picture, files, formatted text) the clipboard checks are skipped.
root=$(cygpath -u "$(cd "$(dirname "$0")/../.." && pwd)")
export PATH="$root/windows/tools-bin:$PATH" WINAKASE_DRY_RUN=1
export WINAKASE_PWSH=${WINAKASE_PWSH:-$(command -v pwsh || command -v powershell)}
tmp=$(mktemp -d)
cd "$tmp" || exit 1
failed=0
ok() { echo "ok    $1"; }
fail() { echo "FAIL  $1"; failed=1; }
check() { local name=$1; shift; if "$@"; then ok "$name"; else fail "$name"; fi; }
code() { local want=$1; shift; "$@" >/dev/null 2>&1 </dev/null; [[ $? == "$want" ]]; }
is() { [[ $1 == "$2" ]]; }

# timedatectl
zone=$(timedatectl show -p Timezone --value)
zones=$(timedatectl list-timezones)
check "timedatectl show: $zone" grep -qE '^[A-Za-z]+(/[A-Za-z_-]+)*$' <<<"$zone"
check "timedatectl list-timezones" grep -qx 'Asia/Tokyo' <<<"$zones"
check "timedatectl list-timezones has the current zone" grep -qx "$zone" <<<"$zones"
check "timedatectl set-timezone is refused" code 1 timedatectl set-timezone Asia/Tokyo

# xdg-open
name="при [1] & 'x' %PATH% 😀.txt"
touch "$name" run.js run.exe
check "xdg-open a file" is "$(xdg-open "$name")" "$(cygpath -wa "$name")"
check "xdg-open a file: URI" is "$(xdg-open "file://$(cygpath -u "$(cygpath -wa .)")/%D0%BF%D1%80%D0%B8%20[1]%20&%20'x'%20%25PATH%25%20😀.txt")" "$(cygpath -wa "$name")"
check "xdg-open a URL" is "$(xdg-open 'https://e.org/a?b=$(id)&c="d e"|f;g')" 'https://e.org/a?b=$(id)&c=%22d%20e%22|f;g'
check "xdg-open a missing file" code 2 xdg-open nowhere.txt
check "xdg-open a file on another computer" code 2 xdg-open file://host/share/x.txt
check "xdg-open runs no script" code 4 xdg-open run.js
check "xdg-open runs no program" code 4 xdg-open run.exe
check "xdg-open an unknown option" code 1 xdg-open --what

# setsid
start=$EPOCHREALTIME
bash -c 'setsid -f bash -c "sleep 1; echo \"\$1\" >out" _ "a  b" </dev/null >/dev/null 2>&1'
took=$(((${EPOCHREALTIME/./} - ${start/./}) / 1000))
[[ ! -e out && $took -lt 900 ]] && ok "setsid -f returns at once" || fail "setsid -f took $took ms"
sleep 1.6
check "setsid's program outlives the script" is "$(cat out 2>/dev/null)" "a  b"
check "setsid starts a session" is "$(setsid bash -c 'read -r s </proc/self/sid; echo $(($s == $$))')" 1
check "setsid -w gives the exit code" code 7 setsid -f -w bash -c 'exit 7'
check "setsid a missing program" code 127 setsid -w no-such-program
check "setsid an unknown option" code 1 setsid --what true

# flock
(
  exec 9>lock
  flock 9 || exit 1
  touch held
  sleep 1.2
) &
for _ in {1..60}; do [[ -e held ]] && break; sleep 0.05; done
exec 8>lock
check "flock -n on a held lock" code 1 flock -n 8
check "flock -n <file> on a held lock" code 1 flock -n lock true
check "flock -w gives up" code 1 flock -w 0.2 8
check "flock -w gets it" code 0 flock -w 5 8
wait
check "flock holds after it ends" code 1 flock -n lock true
check "flock -u" code 0 flock -u 8
check "flock is free after -u" code 0 flock -n lock true
check "flock <file> <program> gives its exit code" code 5 flock lock bash -c 'exit 5'
flock lock bash -c 'touch inside; sleep 1' &
for _ in {1..60}; do [[ -e inside ]] && break; sleep 0.05; done
check "flock <file> holds while the program runs" code 1 flock -n 8
wait
exec 8>&-
echo 0 >count
for _ in 1 2 3 4 5 6; do (exec 9>lock; flock 9; read -r n <count; sleep 0.05; echo $((n + 1)) >count) & done
wait
check "flock keeps six writers apart" is "$(<count)" 6
check "flock an unknown option" code 64 flock --what lock true

# The clipboard
formats() {
  powershell.exe -NoProfile -NonInteractive -Command "Add-Type -AssemblyName System.Windows.Forms; \$d = [Windows.Forms.Clipboard]::GetDataObject(); if (\$d) { '|' + (\$d.GetFormats(\$false) -join '|') + '|' }" </dev/null | tr -d '\r'
}
check "wl-copy an unknown option" code 2 wl-copy --what
check "wl-copy an unknown type" code 2 wl-copy --type text/html
check "wl-paste --watch is refused" code 2 wl-paste --watch cat
before=$(formats)
if grep -qiE '\|(Bitmap|DeviceIndependentBitmap|Format17|PNG|FileDrop|FileName[W]?|Shell IDList Array|HTML Format|Rich Text Format|[^|]*Metafile[^|]*)\|' <<<"$before" ||
  [[ -n $before && $before != *'|UnicodeText|'* ]]; then
  echo "skip  the clipboard holds more than plain text; its checks would lose that"
else
  saved=$(wl-paste --type text 2>/dev/null; echo .)
  saved=${saved%.}
  keep=()
  [[ $before == *'|ExcludeClipboardContentFromMonitorProcessing|'* || $before == *'|CanIncludeInClipboardHistory|'* ]] && keep=(--sensitive)
  last=$saved
  # Someone at the computer may copy something meanwhile: that is theirs to keep.
  mine() { [[ $(wl-paste --type text 2>/dev/null; echo .) == "$last". ]]; }
  put_back() {
    if ! mine; then echo "note  something else was copied during the test; left as it is"
    elif [[ -n $saved ]]; then printf '%s' "$saved" | wl-copy "${keep[@]}"
    else wl-copy --clear; fi
    last=$saved
    mine || fail "the clipboard's text was not put back"
  }
  trap 'put_back; exit 1' INT TERM
  copied() { # <name> <text> <wl-copy arguments...>: by stdin
    local name=$1 text=$2
    shift 2
    mine || return 0
    printf '%s' "$text" | wl-copy "$@" || fail "$name: wl-copy"
    last=$text
    check "$name" mine
  }
  text=$'Привет, 😀\r\n\ttab  \\ "q" $x \uf0e0\n\n'
  copied "text there and back" "$text" --type text/plain
  check "text as Windows has it" is "$(powershell.exe -NoProfile -NonInteractive -Command 'Add-Type -AssemblyName System.Windows.Forms; $t = [Windows.Forms.Clipboard]::GetText(); [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($t))' </dev/null | tr -d '\r')" "$(printf '%s' "$text" | base64 -w0)"
  copied "sensitive text there and back" "$text" --sensitive
  marks=$(formats)
  check "sensitive text is marked" is "$(grep -oE 'ExcludeClipboardContentFromMonitorProcessing|CanIncludeInClipboardHistory|CanUploadToCloudClipboard' <<<"$marks" | wc -l)" 3
  check "wl-paste --list-types: sensitive text" is "$(wl-paste --list-types | tr '\n' ' ')" "text/plain text/plain;charset=utf-8 UTF8_STRING x-kde-passwordManagerHint "
  copied "a long text" "$(printf 'строка 😀 %s\n' {1..20000})" --sensitive
  if mine; then
    wl-copy --sensitive -n -- $'--a\n' && last=--a
    check "wl-copy -n -- <text>" mine
    printf 'a\xff' | wl-copy 2>/dev/null
    check "wl-copy refuses what is not UTF-8, keeping the clipboard" mine
  fi
  if mine; then
    base64 -d >dot.png <<<iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==
    wl-copy --type image/png --sensitive <dot.png && last=
    wl-paste --type image/png >back.png
    check "a picture there and back" cmp -s dot.png back.png
    check "wl-paste --list-types: a picture" grep -qx image/png <<<"$(wl-paste --list-types)"
    check "wl-paste: no text beside a picture" code 1 wl-paste --type text
    check "a picture for Windows' programs" grep -q '|Bitmap|' <<<"$(formats)"
  fi
  if mine; then
    printf 'file://%s/%%D0%%BF%%D1%%80%%D0%%B8%%20[1]%%20&%%20%%27x%%27%%20%%25PATH%%25%%20😀.txt\n' "$tmp" | wl-copy --type text/uri-list --sensitive && last=
    check "a file: URI is copied as a file" grep -q '|FileDrop|' <<<"$(formats)"
    check "wl-copy --clear" code 0 wl-copy --clear
    check "wl-paste on an empty clipboard" code 1 wl-paste
    check "wl-paste --list-types on an empty clipboard" code 1 wl-paste --list-types
  fi
  put_back
  trap - INT TERM
fi
cd / && rm -rf "$tmp"
exit $failed
