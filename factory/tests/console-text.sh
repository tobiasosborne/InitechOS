#!/bin/sh
# console_text reads back exactly the text drawn by console-text-fixture
# and refuses a pixel of a third colour and a second cursor (initech-1azxs).
# Usage: console-text.sh <console_text> <console-text-fixture> <scratch dir>
set -eu
decode=$1 fixture=$2 dir=$3
rm -rf "$dir"
mkdir -p "$dir"
"$fixture" "$dir"
{
    printf '%s\n' 'Initech DOS 3.30' '' 'A:\>DIR *.TXT' 'A:\>'
    i=5; while [ "$i" -le 24 ]; do echo; i=$((i+1)); done
    printf '%79s~\n' ''
} > "$dir/expected"
"$decode" "$dir/rom.bin" "$dir/screen.ppm" > "$dir/screen.txt"
cmp "$dir/expected" "$dir/screen.txt" || {
    echo 'FAIL console_text: decoded screen differs from the drawn text' >&2
    diff "$dir/expected" "$dir/screen.txt" >&2 || true; exit 1; }
for bad in stray cursor2; do
    rc=0
    "$decode" "$dir/rom.bin" "$dir/$bad.ppm" > /dev/null 2> "$dir/$bad.err" || rc=$?
    [ "$rc" -eq 1 ] || { echo "FAIL console_text: $bad.ppm exits $rc, want 1" >&2; exit 1; }
done
grep -q 'cell row 3 col 3' "$dir/stray.err" || {
    echo 'FAIL console_text: the stray pixel is not named' >&2; exit 1; }
echo 'ok console_text: drawn text read back; stray pixel and second cursor refused'
