#!/bin/sh
# iword-check.sh -- every screen an InitechWord book prints, replayed on the
# shipped image and compared with the book (initech-ipu5, GOLDEN-MASTER 8).
#
# Usage, from the top of a checkout with `make image` and `make -C manuals`
# done:  sh manuals/screens/iword-check.sh BOOK OUT
# BOOK is initechword-reference or initechword-workbook. Each BEGIN..END of
# the book's main.wpreplay runs through iword-replay.sh, and the 24 text rows
# of each printed screens/<name>.scr must equal the replayed screen. The
# Reference's examples are independent, except that ref-retrieve retrieves
# the letter of Getting Started, so it follows gs-brief on the same disk. The
# Workbook's lessons build on one another and run in order on one disk.
# The attribute rows (bold, underline, cursor) are not compared.
set -eu
book=$1 out=$2
mkdir -p "$out"
out=$(cd "$out" && pwd)
replay=build/manuals/$book/main.wpreplay
screens=manuals/books/$book/screens
test -s "$replay" || { echo "iword-check: no $replay; run make -C manuals" >&2; exit 1; }
run() { sh manuals/screens/iword-replay.sh "$replay" "$@"; }
blocks=$(awk '$1 == "BEGIN" { print $2 }' "$replay")
case $book in
initechword-reference)
    for b in $blocks; do
        case $b in ref-retrieve) continue ;; esac
        run "$b" "$out/$b" > "$out/$b.log" 2>&1 &
    done
    cp build/image/boot.img "$out/chain.img"
    { run gs-brief "$out/chain-gs-brief" "$out/chain.img" &&
      run ref-retrieve "$out/ref-retrieve" "$out/chain.img"; } > "$out/ref-retrieve.log" 2>&1 &
    wait ;;
initechword-workbook)
    cp build/image/boot.img "$out/chain.img"
    for b in $blocks; do
        run "$b" "$out/$b" "$out/chain.img" > "$out/$b.log" 2>&1 || :
    done ;;
*) echo "iword-check: unknown book $book" >&2; exit 2 ;;
esac
bad=0
for scr in "$screens"/*.scr; do
    name=$(basename "$scr" .scr)
    got=$(ls "$out"/*/"$name.txt" 2>/dev/null | grep -v '/chain-' | head -1)
    if [ -z "$got" ]; then
        echo "NOT REPLAYED $name"; bad=$((bad+1)); continue
    fi
    if head -24 "$scr" | cmp -s - "$got"; then
        echo "ok $name"
    else
        echo "DIFFERS $name"; head -24 "$scr" | diff - "$got" | sed 's/^/    /'; bad=$((bad+1))
    fi
done
echo "iword-check $book: $bad screens differ or were not replayed"
[ "$bad" -eq 0 ]
