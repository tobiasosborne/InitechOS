#!/bin/sh
# GM item 8: read a distribution tar as the downloader gets it. Unpack it
# and check, without the scripts that made it:
# - every book in manuals/books ships as manuals/<book>.pdf (and a book's
#   function-key template as manuals/<product>-template.pdf), and pdfinfo
#   reads each as a document with pages;
# - the README names every file it ships with, and every relative link in
#   it resolves inside the unpacked directory;
# - the README cites none of the working documents, build steps or wrong
#   hardware the delivery audit found (initech-jgidt, initech-lds5i,
#   initech-a0aej).
# - the text files on both disks cite no working document either.
#   sh factory/image/tests/dist-contents.sh TAR [stub]
# With "stub" (the host test's stand-in disks and manuals) only the file
# list and the README are read.
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
tarfile=$1
mode=${2:-full}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
fail() { echo "FAIL dist contents: $*" >&2; exit 1; }
tar -C "$work" -xf "$tarfile"
dir=$work/InitechOS
[ -f "$dir/README.md" ] || fail 'no README.md'
readme=$dir/README.md

# The manuals.
for book in "$root"/manuals/books/*/; do
    book=$(basename "$book")
    echo "manuals/$book.pdf"
    [ ! -f "$root/manuals/books/$book/strip.tex" ] || echo "manuals/${book%%-*}-template.pdf"
done | LC_ALL=C sort > "$work/want"
(cd "$dir" && find manuals -type f 2>/dev/null) | LC_ALL=C sort > "$work/have"
[ -s "$work/have" ] || fail 'the distribution ships no manuals'
cmp -s "$work/want" "$work/have" || { diff "$work/want" "$work/have" >&2; fail 'manuals differ from the books in manuals/books'; }
if [ "$mode" = full ]; then
    while read -r m; do
        pages=$(pdfinfo "$dir/$m" 2>/dev/null | awk '$1 == "Pages:" { print $2 }')
        [ "${pages:-0}" -gt 0 ] || fail "$m is not a readable PDF"
    done < "$work/have"
fi

# Everything shipped is named in the README.
(cd "$dir" && find . -mindepth 1 -maxdepth 1 ! -name README.md ! -name manuals | sed 's|^\./||'; cat "$work/have") > "$work/shipped"
while read -r f; do
    grep -qF "$f" "$readme" || fail "README does not name $f"
done < "$work/shipped"
# Every relative link resolves.
grep -o '](\([^)]*\))' "$readme" | sed 's/^](//; s/)$//; s/#.*//' | while read -r link; do
    case $link in ''|http:*|https:*|mailto:*) continue;; esac
    [ -e "$dir/$link" ] || fail "README links $link, which is not in the distribution"
done
# Bochs hands the mouse to the guest only when asked (initech-8bxkf).
grep -q 'hold CTRL and click the middle' "$readme" || fail 'README does not say how to give the mouse to the workstation under Bochs'
# Words the audit found (CLAUDE.md "Straight face"; GM item 8).
for word in ADR docs/adr spec/ hardware.json CLAUDE.md PRD 'interim toolchain' i686-elf \
            'File Manager' 'Serial pointing' 'serial pointing' 'make dist' 'make run' 'make image' \
            'from source' 'source tree' Makefile gcc nasm; do
    ! grep -qF -- "$word" "$readme" || fail "README says \"$word\": $(grep -nF -- "$word" "$readme" | head -1)"
done
# The text files on both disks, read with mtools, cite no working document
# (initech-e8yv8: MICHAEL.CFG named the PRD). C:\TURBO\TURBO.PAS, which
# README.TXT offers as the compiler source, names none of the tracker ids,
# test paths, design records, reviews or other products the delivery
# audit found in it (initech-at9ve).
if [ "$mode" = full ]; then
    export MTOOLS_SKIP_CHECK=1
    mkdir "$work/c" "$work/a"
    mcopy -s -n -i "$dir/boot.img@@32256" '::*' "$work/c/"
    mcopy -s -n -i "$dir/data.img" '::*' "$work/a/"
    find "$work/c" "$work/a" -type f \( -iname '*.TXT' -o -iname '*.CFG' -o -iname '*.BAT' \
        -o -iname '*.SYS' -o -iname '*.PRG' -o -iname '*.DAT' -o -iname '*.PAS' \) > "$work/texts"
    grep -q '/APPS/MICHAEL.CFG$' "$work/texts" || fail 'C:\APPS\MICHAEL.CFG was not read'
    grep -q '/TURBO/TURBO.PAS$' "$work/texts" || fail 'C:\TURBO\TURBO.PAS was not read'
    while read -r f; do
        if LC_ALL=C grep -naE 'PRD|michael_bolton|ADR-[0-9]|CLAUDE|GOLDEN-MASTER|initech-[a-z0-9]{4,}|tests/|NATIVE\.md|README\.md|operator.s save|ruling|November|audit|MODE DELPHI|Delphi|FPC|TP ?5\.5|MINT06|decomp' "$f" > "$work/hit"; then
            fail "${f#$work/} says $(head -1 "$work/hit" | tr -d '\r')"
        fi
    done < "$work/texts"
fi
echo "ok dist contents: $(wc -l < "$work/have") manuals; README names all $(wc -l < "$work/shipped") shipped files; links resolve"
