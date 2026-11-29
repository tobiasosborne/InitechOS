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

awk 'NF == 2 && $1 !~ /^#/ { print $2 }' ../system/working-volume.list > "$work/volume"
awk -F'|' '
    NR == FNR { shipped[$0] = 1; next }
    $3 == "GATED" && $2 == "file" {
        checked++
        path = $1
        gsub(/\\/, "/", path)
        if (!shipped[path]) { print FILENAME ": absent from the system volume: " path > "/dev/stderr"; bad=1 }
    }
    END { if (!checked || bad) exit 1 }
' "$work/volume" "$out/flair-users-guide/main.cmds"

sh tests/tps-start.sh books/tps-report-generator/s2-leaving-flair.tex \
    books/tps-report-generator/screens/first-start.txt

sh tests/utility-messages.sh books/initechdos-reference/appa-messages.tex

shift_ref=../dos/command/tests/dos33/reference/shift-window
pdftotext -layout "$out/initechdos-reference/main.pdf" "$work/reference.txt"
sed -n "/^OPEN=/p;/^TEN=/p" "$shift_ref/trace.txt" > "$work/shift.want"
sed 's/^[[:space:]]*//' "$work/reference.txt" |
    grep -Fx -f "$work/shift.want" > "$work/shift.printed" || :
cmp "$work/shift.want" "$work/shift.printed" || fail "SHIFT example differs from the DOS 3.30 capture"

pdftotext -layout "$out/initech123-setting-up/main.pdf" "$work/tutorial.txt"
# Normalise typesetting spaces around the captured rows.
awk '{$1=$1} $1 == "4,360.00" || $1 == "Target"' \
    books/initech123-setting-up/examples/forecast27.txt > "$work/forecast.want"
awk '{$1=$1} $1 == "4,360.00" || $1 == "Target"' \
    "$work/tutorial.txt" > "$work/forecast.printed"
test -s "$work/forecast.want" &&
    cmp "$work/forecast.want" "$work/forecast.printed" ||
    fail "forecast example differs from the distribution capture"

inventory=$out/tools/tps_inventory
"$inventory" inventory ../dos/tpsrep/tests/reference/ritual.json > "$work/tps"
"$inventory" check "$work/tps" "$out/tps-report-generator/main.cmds" "$work/dos"

printf 'Manuals: %s PDFs checked, InitechDOS and TPS Report Generator inventories agree.\n' "$#"
printf 'manuals: %s tests, 0 failures\n' "$#"
