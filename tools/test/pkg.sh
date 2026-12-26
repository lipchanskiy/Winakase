#!/bin/bash
# Checks windows/packages.txt and the omarchy-pkg-* scripts: tools/test/pkg.sh, in Git's
# bash. Installs and removes nothing: add and drop only print their command lines.
# WINAKASE_PWSH picks the PowerShell (powershell for 5.1).
root=$(cd "$(dirname "$0")/../.." && pwd)
pwsh=${WINAKASE_PWSH:-$(command -v pwsh || command -v powershell)}
export WINAKASE_DRY_RUN=1
failed=0
ok() { echo "ok    $1"; }
fail() { echo "FAIL  $1"; failed=1; }
pkg() { local verb=$1; shift; "$pwsh" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$root/windows/bin/omarchy-pkg-$verb.ps1")" "$@" </dev/null 2>&1 | tr -d '\r'; return "${PIPESTATUS[0]}"; }
expect() { # <exit code> <the whole output, or a pattern> <arguments...>
  local code=$1 text=$2 out rc
  shift 2
  out=$(pkg "$@"); rc=$?
  # shellcheck disable=SC2053
  [[ $rc == "$code" && $out == $text ]] && ok "pkg $*" || fail "pkg $* -> $rc: ${out:0:300}"
}

# The table: every line is understood, no name twice, ids as winget writes them, or npm's, the Store's or the maker's address.
lines=$(grep -v '^ *\(#\|$\)' "$root/windows/packages.txt")
bad=$(grep -vP '^\S+\s+([\w+-]+(\.[\w+-]+)+|npm:(@[\w.-]+/)?[\w.-]+|store:[A-Z0-9]{12}|maker:https://\S+)(\s+(appx:[\w.-]+_[a-z0-9]{13}|(scoop|choco):[\w.-]+|own:%[A-Z]+%\\\S+))*(\s+\^.*\S)?$' <<<"$lines")
[[ -z $bad ]] && ok "packages.txt: $(wc -l <<<"$lines") packages" || fail "packages.txt: $bad"
twice=$(awk '{print $1}' <<<"$lines" | sort | uniq -d)
[[ -z $twice ]] && ok "packages.txt names each once" || fail "packages.txt: twice $twice"

expect 0 "" present
expect 1 "" missing
expect 1 "" present no-such-package
expect 0 "" missing no-such-package
start=$EPOCHREALTIME
pkg present no-such-package
took=$(((${EPOCHREALTIME/./} - ${start/./}) / 1000))
((took < 1500)) && ok "present takes $took ms" || fail "present takes $took ms"

# Something that is here and something that isn't, to ask add and drop about.
here='' gone=''
for name in google-chrome github-cli visual-studio-code-bin ripgrep brave-origin-bin moonlight-qt sunshine; do
  [[ -n $here && -n $gone ]] && break
  if pkg present "$name"; then here=${here:-$name}; else gone=${gone:-$name}; fi
done
id() { awk -v name="$1" '$1 == name { print $2 }' <<<"$lines"; }
if [[ -n $here ]]; then
  expect 1 "" missing "$here"
  expect 1 "" present "$here" no-such-package
  expect 0 "" add "$here"
  expect 0 "@(winget uninstall -e --id $(id "$here") --source winget --accept-source-agreements|scoop uninstall *|choco uninstall -y *)" drop "$here" "$here"
  expect 1 "No Windows package is known for: no-such-package.*" drop "$here" no-such-package
fi
if [[ -n $gone ]]; then
  expect 0 "" missing "$gone"
  expect 0 "" drop "$gone"
  command -v winget >/dev/null && expect 0 "winget install -e --id $(id "$gone") --source winget --accept-source-agreements --accept-package-agreements" add "$gone" "$gone"
  expect 1 "No Windows package is known for: no-such-package.*" add "$gone" no-such-package
fi
pkg present git && expect 1 "Winakase's commands run in Git's bash*" drop git
expect 0 "" add
expect 0 "" drop
expect 0 "winakase-pkg install" install
expect 0 "winakase-pkg remove" remove
exit $failed
