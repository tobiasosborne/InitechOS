#!/bin/sh
# Check the typeset artifacts and their registered commands against the product.
set -eu
out=$1
shift
fail() { printf 'Manuals: %s\n' "$*" >&2; exit 1; }

for doc do
    pdf=$out/$doc.pdf
    info=$(pdfinfo "$pdf") || fail "unreadable PDF $doc"
    printf '%s\n' "$info" | grep -Eq '^Pages:[[:space:]]+[1-9][0-9]*$' ||
        fail "$doc has no pages"
    if printf '%s\n' "$info" | grep -Eq '^(CreationDate|ModDate):' ||
        grep -aEq '/ID[[:space:]]*\[' "$pdf"; then
        fail "$doc has a timestamp or document identifier"
    fi
    test -s "$out/$doc.fls" || fail "missing input manifest for $doc"
    if grep -Eq '^INPUT (.*[/])?attic/' "$out/$doc.fls"; then
        fail "$doc reads the legacy attic"
    fi
done

work=$(mktemp -d "$out/check.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
sed -n 's/^[[:space:]]*{ "\([A-Z]*\)",[[:space:]]*CMD_[A-Z_]* *}.*/\1|internal/p' \
    ../dos/command/command.c > "$work/dos"
awk '$2 ~ /\.COM$/ {name=$2; sub(/^.*\//, "", name); sub(/\.COM$/, "", name); print name "|external"}' \
    ../system/working-volume.list >> "$work/dos"
test -s "$work/dos"
awk -F'|' '
    NR == FNR { shipped[$0] = 1; next }
    $3 == "GATED" && ($2 == "internal" || $2 == "external") {
        checked++
        key = $1 "|" $2
        if (!shipped[key]) { print FILENAME ": absent from the product: " key > "/dev/stderr"; bad=1 }
    }
    END { if (!checked || bad) exit 1 }
' "$work/dos" "$out"/initechdos-*/main.cmds

sh tests/tps-start.sh books/tps-report-generator/s2-leaving-flair.tex \
    books/tps-report-generator/screens/first-start.txt

inventory=$out/tools/tps_inventory
"$inventory" inventory ../dos/tpsrep/tests/reference/ritual.json > "$work/tps"
"$inventory" check "$work/tps" "$out/tps-report-generator/main.cmds" "$work/dos"

printf 'Manuals: %s PDFs checked, InitechDOS and TPS Report Generator inventories agree.\n' "$#"
