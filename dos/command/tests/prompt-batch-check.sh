#!/bin/sh
set -eu
ref=$1 out=$2 volume=$3 mode=$4
transcript() {
    awk 'BEGIN { part="PIPE" }
        /^redir-begin$/ { part="TRACE" }
        /^for-begin$/ { part="VISIT" }
        /^more-begin$/ { part="MORE" }
        /^(OUTER|END|WRONG|pipe-consumer)$/ && part==wanted { print }' wanted="$1" "$2"
}
cases='PIPE TRACE VISIT'
[ "$mode" = host ] || cases="$cases MORE"
count=0 failures=0
for name in $cases; do
    count=$((count+1))
    transcript "$name" "$ref/screen.txt" > "$out/$name.expected-screen"
    transcript "$name" "$out/text" > "$out/$name.actual-screen"
    good=1
    if ! diff -u "$out/$name.expected-screen" "$out/$name.actual-screen"; then
        printf 'FAIL %s console output differs from DOS 3.30\n' "$name"
        good=0
    fi
    if ! mtype -i "$volume" "::$name.OUT" > "$out/$name.actual" ||
       ! cmp "$ref/$name.OUT" "$out/$name.actual"; then
        printf 'FAIL %s disk output differs from DOS 3.30\n' "$name"
        good=0
    fi
    if [ "$good" -eq 1 ]; then
        printf 'GREEN %s prompt batch agrees with DOS 3.30\n' "$name"
    else
        failures=$((failures+1))
    fi
done
printf 'INITECH_CHECKS %s failures=%s\n' "$count" "$failures"
[ "$failures" -eq 0 ]
