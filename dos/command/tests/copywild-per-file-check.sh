#!/bin/sh
set -eu
ref=$1 out=$2 volume=$3
for name in ONE TWO BOTH; do
    for ext in BAK SAV; do
        mtype -i "$volume" "::EXAMPLE/$name.$ext" > "$out/$name.$ext"
        cmp "$ref/$name.$ext" "$out/$name.$ext"
    done
done
tr -d '\r' < "$ref/TRACE.TXT" > "$out/console.expected"
tr -d '\r' < "$out/copy-output" > "$out/console.actual"
diff -u "$out/console.expected" "$out/console.actual"
