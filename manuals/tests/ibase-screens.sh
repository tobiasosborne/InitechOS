#!/bin/sh
# Check every printed dot-prompt transcript of the named InitechBase books
# against INITBASE.EXE on the shipped image.
# Usage, from the repository root after `make image`:
#   tests/ibase-screens.sh <out dir> <book> ...
# Every session runs on the image in its own boot (screens/ibase-replay.sh,
# REPLAY_JOBS boots at once). The rows of the screen it leaves between the
# system line at the top and the waiting dot prompt at the bottom, less
# trailing blank rows, must be the end of the printed transcript broken at
# column 80 as the console breaks it: all of it, or as much of its end as
# those rows hold. QUIT clears the page, so a session that ends with QUIT
# is read just before it, and its printed ". QUIT" line is left out of
# the comparison.
# REPLAY_ONLY="<stem> ..." checks only the sessions of those names, for work
# on a few pages; the smoke leaves it unset and checks every one.
# A transcript listed in tests/ibase-known.txt with its product fault is
# reported and not failed while it differs, and fails once it matches.
set -eu
out=$1
shift
mkdir -p "$out"
out=$(cd "$out" && pwd)
sh manuals/screens/ibase-tools.sh "$out/tools"
bad=0 n=0 n_known=0
# The sessions of a book, one path a line.
sessions() {
    for f in manuals/books/$1/examples/*.dot; do
        case " ${REPLAY_ONLY:-$(basename "$f" .dot)} " in
        *" $(basename "$f" .dot) "*) echo "$f" ;;
        esac
    done
}
# Every session of every named book goes into one queue of boots.
dots=
for book do
    dots="$dots $(sessions "$book")"
done
[ -z "${dots# }" ] || sh manuals/screens/ibase-replay.sh "$out/tools" "$out" $dots || :
for book do
    for dot in $(sessions "$book"); do
        name=$(basename "$dot" .dot)
        n=$((n + 1))
        if [ ! -f "$out/$book/$name.txt" ]; then
            printf 'Manuals: %s transcript %s was not replayed on the shipped image\n' "$book" "$name" >&2
            bad=1; continue
        fi
        if [ "$(sed -n '$p' "$dot")" = QUIT ]; then
            sed '$d' "${dot%.dot}.txt" | fold -w 80 > "$out/$book/$name.folded"
        else
            fold -w 80 "${dot%.dot}.txt" > "$out/$book/$name.folded"
        fi
        sed -n '2,24p' "$out/$book/$name.txt" | sed -e :a -e '/^\n*$/{$d;N;ba' -e '}' \
            > "$out/$book/$name.rows"
        lines=$(wc -l < "$out/$book/$name.folded")
        rows=$(wc -l < "$out/$book/$name.rows")
        [ "$lines" -le "$rows" ] || lines=$rows
        tail -n "$lines" "$out/$book/$name.rows" > "$out/$book/$name.screen"
        tail -n "$lines" "$out/$book/$name.folded" > "$out/$book/$name.want"
        known=$(awk -F'|' -v b="$book" -v s="$name" '$1 == b && $2 == s { print $3 }' \
            manuals/tests/ibase-known.txt)
        if cmp -s "$out/$book/$name.want" "$out/$book/$name.screen"; then
            if [ -n "$known" ]; then
                printf 'Manuals: %s transcript %s now matches; %s is fixed, remove it from tests/ibase-known.txt\n' \
                    "$book" "$name" "$known" >&2
                bad=1
            fi
        elif [ -n "$known" ]; then
            printf 'Manuals: %s transcript %s differs from the shipped image: known product fault %s\n' \
                "$book" "$name" "$known" >&2
            n_known=$((n_known + 1))
        else
            printf 'Manuals: %s transcript %s differs from the shipped image\n' "$book" "$name" >&2
            diff "$out/$book/$name.want" "$out/$book/$name.screen" >&2 || :
            bad=1
        fi
    done
done
[ "$bad" -eq 0 ] && [ "$n" -gt 0 ] || exit 1
printf 'manuals smoke: %s InitechBase transcripts replayed on the shipped image, all equal but %s known product faults\n' "$n" "$n_known"
