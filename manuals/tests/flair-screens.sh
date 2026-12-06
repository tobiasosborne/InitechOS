#!/bin/sh
# Replay every FLAIR figure of the named books on the shipped image
# (screens/flair-replay.sh) and compare each with the grey listing the
# book prints.
# Usage, from the repository root: tests/flair-screens.sh <out dir> <book> ...
set -eu
out=$1
shift
bad=0 n=0
for book do
    dir=manuals/books/$book/screens
    sh manuals/screens/flair-replay.sh "$dir" "$out/$book" || bad=1
    while IFS='|' read -r name crop disks; do
        case $name in ''|'#'*) continue ;; esac
        n=$((n + 1))
        if ! cmp -s "$dir/$name.grey" "$out/$book/$name.grey"; then
            printf 'Manuals: %s figure %s differs from the shipped image\n' "$book" "$name" >&2
            bad=1
        fi
    done < "$dir/REPLAY"
    # Every figure the book prints is replayed.
    for g in "$dir"/*.grey; do
        name=$(basename "$g" .grey)
        grep -q "^$name|" "$dir/REPLAY" || {
            printf 'Manuals: %s figure %s is not replayed\n' "$book" "$name" >&2; bad=1; }
    done
done
[ "$bad" -eq 0 ] || exit 1
printf 'manuals smoke: %s FLAIR figures replayed on the shipped image, all equal\n' "$n"
