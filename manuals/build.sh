#!/bin/sh
# Typeset the books from clean auxiliary directories. The two InitechBase
# volumes also take a final pass to include the other volume in their indexes.
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")" && pwd -P)
out=$1
gen=$2
export SOURCE_DATE_EPOCH=699408000 FORCE_SOURCE_DATE=1 TZ=UTC
export TEXMFVAR="$out/tex-cache" TEXMFCACHE="$out/tex-cache"
export TEXINPUTS="$root/class:$root/common:$gen:" INDEXSTYLE="$root/class:"
export INITECH_PUBS_OUT="$out" INITECH_PUBS_PASS=${INITECH_PUBS_PASS:-1}
mkdir -p "$TEXMFVAR"

build_one() {
    book=${1%/*}
    doc=${1##*/}
    dir=$out/$book
    if ! (cd "$root/books/$book" &&
        "${LATEXMK:-latexmk}" -norc -r "$root/latexmkrc" -recorder -g \
            -outdir="$dir" "$doc.tex") > "$dir/$doc.latexmk.out" 2>&1; then
        tail -40 "$dir/$doc.latexmk.out" >&2
        return 1
    fi
    printf '%s\n' "$book/$doc.pdf"
}

case $3 in
    worker) build_one "$4"; exit ;;
esac
jobs=$3
units=$(mktemp "$out/jobs.XXXXXX")
trap 'rm -f "$units"' EXIT HUP INT TERM
for bookdir in "$root"/books/*; do
    [ -f "$bookdir/main.tex" ] || continue
    book=${bookdir##*/}
    rm -rf "$out/$book"
    mkdir -p "$out/$book"
    for doc in main strip; do
        [ -f "$bookdir/$doc.tex" ] || continue
        printf '%s/%s\n' "$book" "$doc"
    done
done > "$units"
test -s "$units"
# Let the first invocation initialize the shared LuaTeX font cache.
IFS= read -r first < "$units"
build_one "$first"
sed '1d' "$units" | xargs -n 1 -P "$jobs" sh "$root/build.sh" "$out" "$gen" worker
# The second pass reads each partner's first-pass index from a copy, so the
# volumes can be typeset at the same time.
INITECH_PUBS_PASS=2
rm -rf "$out/partner-index"
mkdir -p "$out/partner-index"
for marker in "$root"/books/*/MASTERINDEX; do
    [ -f "$marker" ] || continue
    book=${marker%/*}
    book=${book##*/}
    cp "$out/$book/main.own.idx" "$out/partner-index/$book.idx"
    printf '%s/main\n' "$book"
done > "$units"
xargs -r -n 1 -P "$jobs" sh "$root/build.sh" "$out" "$gen" worker < "$units"
