#!/bin/sh
# ECHO with a character straight after it, and a drive change, each with its
# output redirected, under genuine DOS 3.30. Run from the repository root.
set -eu
media=${DOS33_BOOT:-$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img}
d=$(pwd)/build/dos-dot-redirect-capture
rm -rf "$d"; mkdir -p "$d/files"
test "$(sha256sum "$media" | cut -d ' ' -f 1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30
cp "$media" "$d/boot.img"
truncate -s 368640 "$d/data.img"
mformat -i "$d/data.img" -f 360 -N 19920302 ::
printf '%s\r\n' '@echo off' 'path A:\' 'B:' 'call SEP' \
 'echo DOT' 'echo. > DOT.OUT' 'echo DOTHI' 'echo.hi > DOTHI.OUT' \
 'echo DOTAPP' 'echo.more >> DOTHI.OUT' \
 'echo COMMA' 'echo,hi > COMMA.OUT' 'echo SEMI' 'echo;hi > SEMI.OUT' \
 'echo COLON' 'echo:hi > COLON.OUT' 'echo EQUAL' 'echo=hi > EQUAL.OUT' \
 'echo SLASH' 'echo/hi > SLASH.OUT' 'echo PLUS' 'echo+hi > PLUS.OUT' \
 'echo BRACK' 'echo[hi > BRACK.OUT' 'echo BACK' 'echo\hi > BACK.OUT' \
 'echo QUOTE' 'echo"hi > QUOTE.OUT' \
 'echo OPENQ' 'echo say "hi > OPENQ.OUT' \
 'echo TWOQ' 'echo a "b > c" d "e > TWOQ.OUT' \
 'echo DRVNUL' 'a: > NUL' 'cd' 'b:' \
 'echo DRVFILE' 'a: > DRV.OUT' 'cd' 'b:' \
 'echo DRVBAD' 'z: > DRVBAD.OUT' \
 'echo BAD' 'nope > BAD.OUT' 'echo CAPTURE-DONE' > "$d/AUTOEXEC.BAT"
# SEP.BAT: after ECHO, each character n with "on", alone, doubled, and the state
# it leaves. nA.OUT, nB.OUT, nC.OUT the text; nS.OUT the state after "on".
n=0
for c in . , ';' : = / + '[' ']' '\' '"' - '*' '?' '(' '!' '~' ' '; do
 n=$((n + 1))
 printf '%s\r\n' "@echo${c}on > ${n}A.OUT" "@echo > ${n}S.OUT" '@echo off' \
  "@echo${c} > ${n}B.OUT" "@echo${c}${c}hi > ${n}C.OUT"
done > "$d/SEP.BAT"
mcopy -o -i "$d/data.img" "$d/SEP.BAT" ::SEP.BAT
mcopy -o -i "$d/boot.img" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
printf 'wait CAPTURE-DONE\nshot result\nend\n' > "$d/steps"
cc -std=c11 -O2 -Wall -Wextra -Werror goldens/dataloss/drive.c -o "$d/drive"
"$d/drive" "$d" "$d/boot.img" "$d/data.img" - "$d/steps" > "$d/driver.log" 2>&1
mdir -a -i "$d/data.img" :: > "$d/after.mdir"
mcopy -o -i "$d/data.img" '::*.OUT' "$d/files/"
(cd "$d/files" && for f in *; do printf '%s' "$f"; od -An -v -w64 -tx1 "$f"; [ -s "$f" ] || echo; done) > "$d/outputs.txt"
