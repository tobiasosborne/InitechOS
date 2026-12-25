#!/bin/sh
# Replay the Word books on the distribution. A chain shares only its own
# disk. Independent chains and the other manuals scripts can run alongside.
# Usage from the repository root after make image and make -C manuals all:
#   sh manuals/tests/iword-screens.sh BUILD OUT initechword-reference initechword-workbook
set -eu

if [ "${1:-}" = --chain ]; then
    build=$2 out=$3 book=$4
    shift 4
    mkdir -p "$out/$book"
    disk=$out/$book/$1.img
    cp build/image/boot.img "$disk"
    trap 'rm -f "$disk"' EXIT
    for block do
        log=$out/$book/$block.log
        if ! sh manuals/screens/iword-replay.sh "$build/$book/main.wpreplay" \
            "$block" "$out/$book/$block" "$disk" > "$log" 2>&1; then
            cat "$log" >&2
            exit 1
        fi
    done
    exit 0
fi

build=$1 out=$2
shift 2
mkdir -p "$out"
out=$(cd "$out" && pwd)
jobs=$out/jobs
: > "$jobs"
for book do
    replay=$build/$book/main.wpreplay
    test -s "$replay"
    awk -v book="$book" '
        FNR == NR {
            if ($1 != book) next
            chain = $2
            command = $0
            commands[chain] = command
            for (i = 2; i <= NF; i++) {
                if ($i in member) {
                    print "Replay block appears in two chains: " $i > "/dev/stderr"
                    bad = 1
                }
                member[$i] = chain
            }
            next
        }
        $1 == "BEGIN" {
            seen[$2] = 1
            if (!($2 in member)) print book, $2
            else if ($2 == member[$2]) print commands[$2]
        }
        END {
            for (block in member)
                if (!(block in seen)) { print "Missing replay block " block > "/dev/stderr"; bad = 1 }
            exit bad
        }
    ' manuals/tests/iword-chains.txt "$replay" >> "$jobs"
done
test -s "$jobs"
cc -O2 -o "$out/ppm_rows" manuals/tools/ppm_rows.c
export IWORD_PPM_ROWS="$out/ppm_rows"
bad=0 n=0
# Start the shared-disk chains early so the two books can run side by side
# while the pool also works through the independent examples.
awk 'NF > 2 { print; next } { single[++n] = $0 } END { for (i = 1; i <= n; i++) print single[i] }' "$jobs" |
    xargs -P "${IWORD_REPLAY_JOBS:-4}" -L 1 sh "$0" --chain "$build" "$out" || bad=1

for book do
    screens=manuals/books/$book/screens
    replay=$build/$book/main.wpreplay
    awk '$1 == "BEGIN" { block = $2 } $1 == "screen" { print block, $2 }' \
        "$replay" > "$out/$book/screens"
    for scr in "$screens"/*.scr; do
        name=$(basename "$scr" .scr)
        block=$(awk -v name="$name" '$2 == name { print $1 }' "$out/$book/screens")
        n=$((n + 1))
        if [ -z "$block" ] || [ ! -f "$out/$book/$block/$name.txt" ]; then
            printf '%s %s was not replayed\n' "$book" "$name" >&2
            bad=1
        elif ! head -24 "$scr" | cmp -s - "$out/$book/$block/$name.txt"; then
            printf '%s %s differs\n' "$book" "$name" >&2
            head -24 "$scr" | diff -u - "$out/$book/$block/$name.txt" || :
            bad=1
        fi
    done
    while read -r block name; do
        if [ ! -f "$screens/$name.scr" ]; then
            printf '%s replay %s has no printed screen\n' "$book" "$name" >&2
            bad=1
        fi
    done < "$out/$book/screens"
done
[ "$bad" -eq 0 ] || exit 1
printf 'manuals smoke: %s InitechWord screens replayed on the shipped image, all equal\n' "$n"
