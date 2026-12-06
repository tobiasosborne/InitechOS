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
    books/tps-report-generator/screens/firststart.keys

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

# InitechBase named refusals: the words the product refuses by name
# (apps/initechbase/cmd/flow.c omitted_verbs, message 83 of the shipped
# catalogue in spec/ibase/dbase_msg_codes.tsv) must be documented as
# refusals in Using InitechBase and must not be registered as commands.
omitted=$(awk '/omitted_verbs\[\]/ { n = split($0, a, "\"");
    for (i = 2; i < n; i += 2) printf "%s ", a[i] }' \
    ../apps/initechbase/cmd/flow.c)
test -n "$omitted" || fail "no omitted verbs read from InitechBase flow.c"
msg83=$(awk -F'\t' '$1 == 83 { print $2 }' \
    ../apps/initechbase/spec/ibase/dbase_msg_codes.tsv)
test -n "$msg83" || fail "message 83 absent from the InitechBase catalogue"
grep -qxF "83|$msg83|GATED" "$out/initechbase-volume-one/main.msgs" ||
    fail "message 83 is not a GATED entry of Using InitechBase"
pdftotext -layout "$out/initechbase-volume-one/main.pdf" "$work/base.txt"
# Normalise typesetting line breaks before looking for the printed refusals.
tr '\n' ' ' < "$work/base.txt" | tr -s ' ' > "$work/base.flat"
for verb in $omitted; do
    grep -qF "$verb $msg83" "$work/base.flat" ||
        fail "Using InitechBase does not print the $verb refusal"
    if grep -qh "^$verb|command|GATED|" \
        "$out/initechbase-volume-one/main.cmds" \
        "$out/initechbase-quick-reference/main.cmds"; then
        fail "$verb is registered as a shipped InitechBase command"
    fi
done

# InitechWord Reference: the shipped word keys, Ctrl-M token, List Files
# Look route and the two phase 4 status messages must be the ones the
# Reference prints, and the retired key aliases must stay out of it.
# The message texts are read from the product source, not repeated here.
pdftotext -layout "$out/initechword-reference/main.pdf" "$work/word.txt"
tr '\n' ' ' < "$work/word.txt" | tr -s ' ' > "$work/word.flat"
for msg in 'ERROR: Margins overlap' 'ERROR: Invalid drive/path specification'; do
    grep -rqF "\"$msg\"" ../apps/initechword/app/ ||
        fail "InitechWord no longer ships the message: $msg"
    grep -qF "$msg" "$work/word.flat" ||
        fail "InitechWord Reference does not print: $msg"
done
for phrase in 'Ctrl-M' 'Delete Word' 'Next Doc' 'Notice for both'; do
    grep -qF "$phrase" "$work/word.flat" ||
        fail "InitechWord Reference does not print: $phrase"
done
for stale in 'are kept: NOTICE' 'NOTICE for MEMO'; do
    if grep -qF "$stale" "$work/word.flat"; then
        fail "InitechWord Reference still prints the old Replace result: $stale"
    fi
done
word_cmds=$out/initechword-reference/main.cmds
for key in 'Ctrl-Left|wpkey|GATED|Cursor Movement' \
    'Ctrl-Right|wpkey|GATED|Cursor Movement' \
    'Ctrl-Delete|wpkey|GATED|Delete' \
    'Srch:Ctrl-M|wpkey|GATED|Search' \
    'Rplc:Ctrl-M|wpkey|GATED|Replace'; do
    grep -qxF "$key" "$word_cmds" ||
        fail "InitechWord Reference does not document key: $key"
done
for alias in 'Ctrl-Left=Left' 'Ctrl-Right=Right' 'Ctrl-Delete=Delete'; do
    if grep -q "^$alias|" "$word_cmds"; then
        fail "InitechWord Reference still aliases a word key: $alias"
    fi
done

# Turbo Initech run-time errors: every message the shipped run-time
# library prints when it stops a program (turbo/seed/rt/fileio.asm, from
# which the runtime table in turbo.pas is regenerated) is an error entry
# of the Programmer's Guide and the Quick Reference.
sed -n "s/^[[:space:]]*db '\(FILEIO-ERROR AX=\|Runtime error [0-9]* at \)', 0$/\1/p" \
    ../turbo/seed/rt/fileio.asm > "$work/rtl.msgs"
test "$(wc -l < "$work/rtl.msgs")" -ge 2 || fail "no run-time messages read from fileio.asm"
for book in turbo-initech-programmers-guide turbo-initech-quick-reference; do
    sed -n 's/^RUN-[A-Z0-9]*|//p' "$out/$book/main.msgs" > "$work/rtl.printed"
    while IFS= read -r msg; do
        grep -qxF "$msg" "$work/rtl.printed" ||
            fail "$book does not list the run-time error: $msg"
    done < "$work/rtl.msgs"
done

# Turbo Initech semantic errors: every message FailType in the shipped
# compiler source prints is a TYPE error entry of both books.
sed -n '/^procedure FailType(/,/^end;/p' ../turbo/compiler/turbo.pas |
    sed -n "s/^ *\(else \)\{0,1\}Write('\([^ '][^']*\)'[,)].*/\2/p" |
    grep -v '^TURBO-' |
    sed 's/ *$//' > "$work/type.msgs"
test "$(wc -l < "$work/type.msgs")" -ge 8 || fail "no semantic error messages read from turbo.pas"
for book in turbo-initech-programmers-guide turbo-initech-quick-reference; do
    sed -n 's/^TYPE-[A-Z0-9]*|//p' "$out/$book/main.msgs" > "$work/type.printed"
    while IFS= read -r msg; do
        grep -qxF "$msg" "$work/type.printed" ||
            fail "$book does not list the semantic error: $msg"
    done < "$work/type.msgs"
done

# Every status line the compiler can print is in the User's Guide's table
# of the compiler's output (Chapter 8).
grep -o "'TURBO-[A-Z]*-[A-Z]*" ../turbo/compiler/turbo.pas | tr -d "'" | sort -u > "$work/protocol"
test "$(wc -l < "$work/protocol")" -ge 16 || fail "no status lines read from turbo.pas"
while IFS= read -r line; do
    grep -q "^$line|protocol|" "$out/turbo-initech-users-guide/main.cmds" ||
        fail "turbo-initech-users-guide does not list the compiler line $line"
done < "$work/protocol"

# Every capacity in the User's Guide's table (Chapter 8) is the constant
# of the same name in the shipped compiler source.
sed -n 's/^\([A-Z]*MAX\)=\([0-9,]*\)|limit|.*/\1 \2/p' "$out/turbo-initech-users-guide/main.cmds" |
while read -r name value; do
    want=$(grep -i -m1 "^ *$name = [0-9]*;" ../turbo/compiler/turbo.pas | sed 's/[^0-9]//g')
    [ "$(printf '%s' "$value" | tr -d ,)" = "$want" ] ||
        fail "turbo-initech-users-guide gives $name as $value; turbo.pas has ${want:-nothing}"
done

# The Self-Compilation Guide's corpus table names every corpus program.
for f in ../turbo/compiler/fixtures/gen_*.pas; do
    stem=$(basename "$f" .pas | sed 's/_/\\\\_/g')
    grep -q "^\\\\code{$stem}" books/turbo-initech-self-compilation-guide/appa-corpus.tex ||
        fail "turbo-initech-self-compilation-guide does not list the corpus program $(basename "$f")"
done

# Every standard routine the compiler recognizes by name has an entry in
# the Library Reference.
sed -n "/^function FileBuiltinId(/,/^end;/s/.*DumpText = '\([a-z]*\)'.*/\1/p" ../turbo/compiler/turbo.pas > "$work/builtins"
test "$(wc -l < "$work/builtins")" -ge 19 || fail "no standard routines read from turbo.pas"
while IFS= read -r name; do
    grep -q "^$name|routine|" "$out/turbo-initech-library-reference/main.cmds" ||
        fail "turbo-initech-library-reference has no entry for the standard routine $name"
done < "$work/builtins"

# Every entry point of the shipped run-time objects has an entry in the
# Library Reference, Appendix A.
cat ../turbo/seed/rt/start_dos.asm ../turbo/seed/rt/fileio.asm |
    sed -n 's/^global \([A-Za-z_][A-Za-z0-9_]*\).*/\1/p' | sort -u > "$work/rtl.globals"
test "$(wc -l < "$work/rtl.globals")" -ge 20 || fail "no run-time entry points read"
while IFS= read -r name; do
    grep -q "^$name|rtlentry|" "$out/turbo-initech-library-reference/main.cmds" ||
        fail "turbo-initech-library-reference has no entry for the run-time entry point $name"
done < "$work/rtl.globals"

# No other company's mark appears anywhere (CLAUDE.md, The constitution,
# point 2): the menu at the left of FLAIR's menu bar is the Blocks menu,
# under the Initech Building Blocks.  Read the printed text of every book,
# in any case (the Quick Reference sets its heads in capitals).
marked=
for doc do
    pdftotext "$out/$doc.pdf" "$work/mark.txt"
    if grep -iw 'apple' "$work/mark.txt" > "$work/mark.hits"; then
        printf 'Manuals: %s prints Apple %s times, as in: %s\n' "$doc" \
            "$(grep -oiw apple "$work/mark.hits" | wc -l)" "$(head -1 "$work/mark.hits")" >&2
        marked="$marked $doc"
    fi
done
[ -z "$marked" ] || fail "another company's mark in:$marked"

printf 'Manuals: %s PDFs checked, InitechDOS and TPS Report Generator inventories agree.\n' "$#"
printf 'manuals: %s tests, 0 failures\n' "$#"
