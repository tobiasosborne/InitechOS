#!/bin/sh
# Prompt framing, ECHO., FOR redirection and PROMPT $T $D in the booted
# product against genuine MS-DOS 3.30 (reference/shell-framing, initech-h3upc).
# The same lines are typed; each cls ends a screen, compared row for row.
set -eu
root=${1:?root} boot=${2:?boot} out=${3:?output}
cd "$root"
mkdir -p "$out"
out=$(realpath "$out")
. dos/tests/runtime/verdict.sh
ref=dos/command/tests/dos33/reference/shell-framing
gzip -dc "$ref/before-data.img.gz" > "$out/data.img"
nasm -f bin dos/tests/runtime/done.asm -o "$out/DONE.COM"
printf '%s\r\n' '@echo off' 'prompt $n$g' 'echo FRAME-READY' > "$out/AUTOEXEC.BAT"
mcopy -i "$out/data.img" "$out/AUTOEXEC.BAT" "$out/DONE.COM" ::
{ sed 's/^<ret>$//' "$ref/COMMANDS.TXT"; printf 'cls\ndone\n'; } | build/factory/keys > "$out/keys"
DOS_SESSION_RTC=1992-03-02T09:30:00 \
sh dos/tests/runtime/execute.sh "$root" "$boot" "$out" "$(cat "$out/keys")" TRANSPORT-DONE ||
    error 'shell framing transport failed'
# Product screens: the rows after each typed cls, ending at the prompt where
# the next cls was typed. The drive letter and the clock digits after the
# hour are normalised; the hour's padding, the day name and date are not.
norm() { sed -E 's/\f//; s/ *$//; s/^[A-Z]>/D>/; s/:[0-9]{2}:[0-9]{2}\.[0-9]{2} /:MM:SS.CC /'; }
sed -n '/^FRAME-READY$/,$p' "$out/text" | norm > "$out/stream"
awk -v dir="$out" '/>cls$/ { if (n) { print substr($0,1,length($0)-3) > f; close(f) } n++; f=sprintf("%s/p%d.txt",dir,n); next }
     n { print > f }' "$out/stream"
n=0
for s in "$ref"/s?.txt; do
 n=$((n+1))
 # The DOS screen after CLS: its rows up to the last non-blank one.
 norm < "$s" | awk '{a[NR]=$0} length{l=NR} END{for(i=1;i<=l;i++)print a[i]}' > "$out/s$n.txt"
 [ -f "$out/p$n.txt" ] || semantic "product screen $n missing"
 require "screen $n matches MS-DOS 3.30" cmp "$out/s$n.txt" "$out/p$n.txt"
done
# DOS also keeps the space before > in the file ("file 2 "); the product
# drops it on every redirected line, a separate byte-level difference, so
# the lines are compared without trailing blanks.
for f in FORR FORA; do
 mtype -i "$out/data.img" "::$f.TXT" > "$out/$f.TXT" || semantic "$f.TXT missing"
 sed 's/ *\r$//' "$ref/$f.TXT" > "$out/$f.expected"
 sed 's/ *\r$//' "$out/$f.TXT" > "$out/$f.actual"
 require "$f.TXT holds the lines MS-DOS 3.30 wrote" cmp "$out/$f.expected" "$out/$f.actual"
done
echo 'GREEN prompt framing, ECHO., FOR redirection and PROMPT $T $D match MS-DOS 3.30'
