#!/bin/sh
set -eu
export TZ=UTC
media=$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img
[ "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30 ]
ref=$PWD/dos/command/tests/dos33/reference
d=$PWD/build/dos-audit-console-capture
mkdir -p "$d"
cp "$media" "$d/boot.img"
truncate -s 0 "$d/data.img"
truncate -s 368640 "$d/data.img"
mformat -i "$d/data.img" -f 360 -N 19920302 ::
mmd -i "$d/data.img" ::CATALOG
for name in ONE TWO THREE; do
    printf '%s\r\n' "$name" > "$d/$name.TXT"
    touch -t 199203020930 "$d/$name.TXT"
    mcopy -m -i "$d/data.img" "$d/$name.TXT" ::CATALOG/
done
sed 's/$/\r/' "$ref/batch-echo/commands.txt" > "$d/ECHOTST.BAT"
mcopy -i "$d/data.img" "$d/ECHOTST.BAT" ::
printf '%s\r\n' '@echo off' 'path A:\' 'B:' 'prompt $P$G' \
    'command /c ECHOTST.BAT operand >A:\ECHO.OUT' \
    'dir CATALOG\*.TXT >LIST.DOC' 'echo CAPTURE-DONE' > "$d/AUTOEXEC.BAT"
mcopy -o -i "$d/boot.img" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
printf 'wait CAPTURE-DONE\nshot result\nend\n' > "$d/steps"
cc -std=c11 -O2 -Wall -Wextra -Werror goldens/dataloss/drive.c -o "$d/drive"
"$d/drive" "$d" "$d/boot.img" "$d/data.img" - "$d/steps" > "$d/driver.log" 2>&1
mtype -i "$d/boot.img" ::ECHO.OUT > "$d/ECHO.OUT"
mtype -i "$d/data.img" ::FOR.OUT > "$d/FOR.OUT"
mtype -i "$d/data.img" ::LIST.DOC > "$d/LIST.DOC"
