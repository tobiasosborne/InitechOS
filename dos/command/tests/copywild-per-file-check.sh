#!/bin/sh
set -eu
ref=$1 out=$2 volume=$3
for name in ONE TWO BOTH; do
    for ext in BAK SAV; do
        mtype -i "$volume" "::EXAMPLE/$name.$ext" > "$out/$name.$ext"
        cmp "$ref/$name.$ext" "$out/$name.$ext"
    done
done
tr -d '\r' < "$ref/TRACE.TXT" | sed -n '/ File(s) copied$/p' > "$out/count.expected"
tr -d '\r' < "$out/text" | sed -n '/ File(s) copied$/p' > "$out/count.actual"
diff -u "$out/count.expected" "$out/count.actual"
