#!/bin/bash
# The SSH key for GitHub, in a home folder of its own, with stand-ins for the browser and the
# clipboard: tools/test/ssh.sh
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
export USERPROFILE=$(cygpath -w "$work/me") LOG=$work/log PATH=$work/bin:$PATH
mkdir -p "$work/bin" "$work/me/.ssh"
printf '#!/bin/bash\necho "open $*" >>"$LOG"\n' >"$work/bin/omarchy-launch-browser"
printf '#!/bin/bash\necho "copy $(cat)" >>"$LOG"\n' >"$work/bin/wl-copy"
chmod +x "$work/bin"/*
rc=0
check() { if [[ "$2" == "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; rc=1; fi; }
publish=$root/windows/tools-bin/omarchy-security-ssh-publish
echo secret >"$work/me/.ssh/id_ed25519"
bash "$publish" >/dev/null 2>&1; check "a private key alone stops it" $? 1
check "and stays as it was" "$(cat "$work/me/.ssh/id_ed25519")" secret
[[ ! -e $LOG ]]; check "nothing copied or opened" $? 0
rm "$work/me/.ssh/id_ed25519"; ssh-keygen -q -t ed25519 -N '' -C test -f "$work/me/.ssh/id_ed25519"
public=$(cat "$work/me/.ssh/id_ed25519.pub")
bash "$publish" >/dev/null; check "the key that is there is copied" "$(sed -n 1p "$LOG")" "copy $public"
check "GitHub's page opens" "$(sed -n 2p "$LOG")" "open https://github.com/settings/ssh/new"
! grep -q PRIVATE "$LOG"; check "the private half never leaves" $? 0
bash "$root/windows/tools-bin/omarchy-security-ssh-revoke" | grep -q "$(ssh-keygen -lf "$work/me/.ssh/id_ed25519.pub" | cut -d' ' -f2)"; check "revoke tells its fingerprint" $? 0
[[ -f $work/me/.ssh/id_ed25519 ]]; check "and keeps the file" $? 0
exit $rc
