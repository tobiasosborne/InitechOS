#!/bin/sh
# ibase-transcripts.sh -- regenerate the printed transcripts of the
# InitechBase books from the shipped dot-prompt loop.
#
# Usage, from the repository root: ibase-transcripts.sh <work dir> <book> ...
# Builds the tools and the sample diskette (ibase-tools.sh) and writes, for
# every manuals/books/<book>/examples/<stem>.dot, the screen the session
# leaves to manuals/books/<book>/examples/<stem>.txt. Each session runs in a
# fresh copy of the diskette. `make -C manuals smoke` (tests/ibase-screens.sh)
# checks every transcript against INITBASE.EXE on the shipped image.
set -eu
work=$1
shift
mkdir -p "$work"
work=$(cd "$work" && pwd)
sh manuals/screens/ibase-tools.sh "$work"
fail=0
for book do
    for dot in manuals/books/$book/examples/*.dot; do
        rm -rf "$work/run"
        cp -r "$work/disk" "$work/run"
        if "$work/ibase_replay" "$work/run" "$dot" > "${dot%.dot}.txt.new"; then
            mv "${dot%.dot}.txt.new" "${dot%.dot}.txt"
        else
            echo "ibase-transcripts.sh: $dot did not replay" >&2
            rm -f "${dot%.dot}.txt.new"
            fail=1
        fi
    done
done
rm -rf "$work/run"
exit "$fail"
