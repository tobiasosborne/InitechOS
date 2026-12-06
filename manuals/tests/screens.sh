#!/bin/sh
# Replay every console screen of the named books on the shipped image
# (screens/replay.sh) and compare each with the screen the book prints.
# Usage, from the repository root: tests/screens.sh <out dir> <book> ...
set -eu
out=$1
shift
bad=0 n=0
for book do
    dir=manuals/books/$book/screens
    sh manuals/screens/replay.sh "$dir" "$out/$book" || bad=1
    while IFS='|' read -r name marker disk; do
        case $name in ''|'#'*) continue ;; esac
        n=$((n + 1))
        if ! cmp -s "$dir/$name.txt" "$out/$book/$name.txt"; then
            printf 'Manuals: %s screen %s differs from the shipped image\n' "$book" "$name" >&2
            diff "$dir/$name.txt" "$out/$book/$name.txt" >&2 || :
            bad=1
        fi
    done < "$dir/SCREENS"
done
[ "$bad" -eq 0 ] || exit 1
printf 'manuals smoke: %s screens replayed on the shipped image, all equal\n' "$n"
