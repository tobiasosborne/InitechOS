#!/bin/sh
# GM item 8: the ready-made distribution. One directory, InitechOS/, with
# the two disks, the launcher, the README and the manuals, and the same
# directory as a reproducible tar file. Nothing in it refers back to the
# source checkout.
#
#   sh factory/image/dist.sh [IMAGES [OUT [MANUALS]]]
#
# MANUALS is the manuals build (default build/manuals, `make -C manuals`).
# Every book under manuals/books must have its PDF there. MANUALS "-"
# leaves the manuals out; only the start checks use that.
set -eu
cd "$(dirname "$0")/../.."
images=${1:-build/image}
out=${2:-build/dist}
manuals=${3:-build/manuals}
for disk in boot.img data.img; do
    [ -f "$images/$disk" ] || { echo "dist: $images/$disk is missing; run make image" >&2; exit 1; }
done
rm -rf "$out"
mkdir -p "$out/InitechOS"
cp "$images/boot.img" "$images/data.img" LICENSE SOFTWARE-LICENSE-AGREEMENT.md "$out/InitechOS/"
# The shipped README is the top README without its source-tree section.
sed '/^<!-- source tree -->$/,/^<!-- end source tree -->$/d' README.md > "$out/InitechOS/README.md"
cp factory/image/start.sh "$out/InitechOS/start.sh"
if [ "$manuals" != - ]; then
    mkdir "$out/InitechOS/manuals"
    for book in manuals/books/*/; do
        book=$(basename "$book")
        pdf=$manuals/$book/main.pdf
        [ -s "$pdf" ] || { echo "dist: $pdf is missing; run make -C manuals" >&2; exit 1; }
        cp "$pdf" "$out/InitechOS/manuals/$book.pdf"
        # A book's function-key template ships beside it, under the
        # product's name (initechword-install -> initechword-template).
        if [ -f "manuals/books/$book/strip.tex" ]; then
            [ -s "$manuals/$book/strip.pdf" ] || { echo "dist: $manuals/$book/strip.pdf is missing" >&2; exit 1; }
            cp "$manuals/$book/strip.pdf" "$out/InitechOS/manuals/${book%%-*}-template.pdf"
        fi
    done
    chmod 755 "$out/InitechOS/manuals"
    chmod 644 "$out/InitechOS/manuals/"*
fi
chmod 644 "$out/InitechOS/"*.img "$out/InitechOS/"*.md "$out/InitechOS/LICENSE"
chmod 755 "$out/InitechOS/start.sh"
# Fixed order, owner and date (the guest clock's 1 March 1992), so the same
# disks give the same bytes.
LC_ALL=C tar -C "$out" --sort=name --format=ustar --owner=0 --group=0 --numeric-owner \
    --mtime=@699440400 -cf "$out/InitechOS.tar" InitechOS
echo "dist: $out/InitechOS.tar"
