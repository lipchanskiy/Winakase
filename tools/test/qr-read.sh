#!/bin/bash
# Reads what qr-read.js drew: tools/test/headless.sh 10 tools/test/qr-read.sh
dir=$data/qr; rm -rf "$dir"; mkdir -p "$dir"
node "$(cygpath -w "$(dirname "$0")/qr-read.js")" "$(cygpath -w "$dir")" || exit 1
bad=0 n=0
while IFS=$'\t' read -r file name text; do
  ((n++))
  [[ $("$cli" --in-shell omarchy-capture-qr "$(cygpath -m "$dir/$file")" 2>&1 | tr -d '\r') == "$text" ]] || { echo "FAIL $name"; bad=1; }
done <"$dir/list.tsv"
echo "$n codes read"
exit $bad
