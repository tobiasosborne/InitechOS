#!/bin/sh
# Replay every console screen of the named books on the shipped image
# (screens/replay.sh) and compare each with the screen the book prints.
# Usage, from the repository root: tests/screens.sh <out dir> <book> ...
# SCREENS_ONLY="name ..." replays only the screens of those names.
# The page shows the running clock of a designer screen as it was captured; the
# comparison takes any time of day there, because the seconds depend on how
# fast the machine under the emulator is. Nothing else is left out.
set -eu
out=$1
shift
bad=0 n=0
same_text() {
    sed '1s/  [01][0-9]:[0-5][0-9]:[0-5][0-9] [ap]m$/  hh:mm:ss/' "$1"
}
for book do
    dir=manuals/books/$book/screens
    sh manuals/screens/replay.sh "$dir" "$out/$book" ${SCREENS_ONLY:-} || bad=1
    while IFS='|' read -r name marker disk; do
        case $name in ''|'#'*) continue ;; esac
        case " ${SCREENS_ONLY:-$name} " in *" $name "*) ;; *) continue ;; esac
        n=$((n + 1))
        same_text "$dir/$name.txt" > "$out/$book/$name.book"
        same_text "$out/$book/$name.txt" > "$out/$book/$name.image"
        if ! cmp -s "$out/$book/$name.book" "$out/$book/$name.image"; then
            printf 'Manuals: %s screen %s differs from the shipped image\n' "$book" "$name" >&2
            diff "$out/$book/$name.book" "$out/$book/$name.image" >&2 || :
            bad=1
        fi
    done < "$dir/SCREENS"
done
[ "$bad" -eq 0 ] || exit 1
printf 'manuals smoke: %s screens replayed on the shipped image, all equal\n' "$n"
