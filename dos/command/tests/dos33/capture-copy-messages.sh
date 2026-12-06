#!/bin/sh
# COPY and REN diagnostics typed at the genuine MS-DOS 3.30 prompt
# (initech-kmcjj). Each command runs on a cleared screen; the screen is the
# record. Run from the repository root: sh dos/command/tests/dos33/capture-copy-messages.sh
set -eu
root=$(pwd)
media=$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img
[ "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30 ]
d=$root/build/dos-copy-messages-capture
rm -rf "$d"; mkdir -p "$d"
cp "$media" "$d/boot.img"
truncate -s 1474560 "$d/data.img"
mformat -i "$d/data.img" -f 1440 -N 19920302 ::
printf 'alpha line\r\n' > "$d/a"
printf 'first part\r\n' > "$d/x1"
touch -t 199203020900 "$d/a" "$d/x1"
mcopy -m -i "$d/data.img" "$d/a" ::A.TXT
mcopy -m -i "$d/data.img" "$d/x1" ::X1.TXT
mcopy -m -i "$d/data.img" "$d/x1" ::RO.TXT
mattrib -i "$d/data.img" +r ::RO.TXT
mmd -i "$d/data.img" ::SUB
printf '@echo off\r\nB:\r\n' > "$d/AUTOEXEC.BAT"
mcopy -o -i "$d/boot.img" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
gzip -n -c "$d/data.img" > "$d/before-data.img.gz"
cp dos/command/tests/dos33/copy-messages-input.txt "$d/COMMANDS.TXT"
{
  printf 'sleep 8\n'
  n=0
  while IFS= read -r c; do
    n=$((n+1))
    printf 'type cls\nkey ret\nsleep 1\ntype %s\nkey ret\nsleep 3\nshot s%02d\n' "$c" "$n"
  done < "$d/COMMANDS.TXT"
  printf 'end\n'
} > "$d/steps"
cc -std=c11 -O2 -Wall -Wextra -Werror goldens/dataloss/drive.c -o "$d/drive"
"$d/drive" "$d" "$d/boot.img" "$d/data.img" - "$d/steps" > "$d/driver.log" 2>&1
gzip -n -c "$d/data.img" > "$d/data.img.gz"
mtype -i "$d/data.img" ::X1.TXT > "$d/X1.TXT"
mdir -a -b -i "$d/data.img" :: > "$d/names"
