#!/bin/sh
# Prompt framing, ECHO., FOR redirection and PROMPT $T $D typed at the
# genuine MS-DOS 3.30 prompt (initech-h3upc). Run from the repository root:
# sh dos/command/tests/dos33/capture-shell-framing.sh
set -eu
root=$(pwd)
media=$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img
[ "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30 ]
d=$root/build/dos-shell-framing-capture
rm -rf "$d"; mkdir -p "$d"
cp "$media" "$d/boot.img"
truncate -s 1474560 "$d/data.img"
mformat -i "$d/data.img" -f 1440 -N 19920302 ::
crlf() { awk '{printf "%s\r\n",$0}'; }
printf '@echo off\necho off-line\n' | crlf > "$d/ECHOOFF.BAT"
printf 'echo on-line\necho.\necho.dot-text\n' | crlf > "$d/ECHOON.BAT"
printf 'for %%%%b in (0 1 2) do echo file %%%%b >forr.txt\n' | crlf > "$d/FORR.BAT"
printf 'for %%%%b in (0 1 2) do echo add %%%%b >>fora.txt\n' | crlf > "$d/FORA.BAT"
printf '@prompt $t $d$g\n' | crlf > "$d/PT.BAT"
printf '@prompt $n$g\n' | crlf > "$d/PR.BAT"
touch -t 199203020900 "$d"/*.BAT
for f in ECHOOFF ECHOON FORR FORA PT PR; do mcopy -m -i "$d/data.img" "$d/$f.BAT" "::$f.BAT"; done
printf '@echo off\r\nB:\r\n' > "$d/AUTOEXEC.BAT"
mcopy -o -i "$d/boot.img" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
gzip -n -c "$d/data.img" > "$d/before-data.img.gz"
step() { printf 'type %s\nkey ret\nsleep 2\n' "$1"; }
# One typed line per row of shell-framing-input.txt; "<ret>" is a bare Enter
# and each "cls" ends the previous screen (sN.txt).
{
  printf 'sleep 8\n'
  n=0
  while IFS= read -r c; do
    if [ "$c" = cls ] && [ $n -gt 0 ]; then printf 'shot s%d\n' "$n"; fi
    [ "$c" = cls ] && n=$((n+1))
    if [ "$c" = '<ret>' ]; then printf 'key ret\nsleep 1\n'; else step "$c"; fi
  done < dos/command/tests/dos33/shell-framing-input.txt
  printf 'shot s%d\nend\n' "$n"
} > "$d/steps"
cc -std=c11 -O2 -Wall -Wextra -Werror goldens/dataloss/drive.c -o "$d/drive"
"$d/drive" "$d" "$d/boot.img" "$d/data.img" - "$d/steps" > "$d/driver.log" 2>&1
gzip -n -c "$d/data.img" > "$d/data.img.gz"
