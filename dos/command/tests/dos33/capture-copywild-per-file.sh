#!/bin/sh
set -eu
media=$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img
[ "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30 ]
d=$PWD/build/dos-copywild-per-file-capture
ref=$PWD/dos/command/tests/dos33/reference/copywild-per-file
mkdir -p "$d"
cp "$media" "$d/boot.img"
truncate -s 0 "$d/data.img"
truncate -s 368640 "$d/data.img"
mformat -i "$d/data.img" -f 360 -N 19920302 ::
mmd -i "$d/data.img" ::EXAMPLE
printf 'One\r\n' > "$d/ONE.TXT"
printf 'Two\r\n' > "$d/TWO.TXT"
printf 'One\r\nTwo\r\n' > "$d/BOTH.TXT"
mcopy -i "$d/data.img" "$d/ONE.TXT" "$d/TWO.TXT" "$d/BOTH.TXT" ::EXAMPLE/
gzip -n -c "$d/data.img" > "$d/before-data.img.gz"
{
    printf '@echo off\r\n'
    sed 's/$/\r/' "$ref/commands.txt"
} > "$d/CPYCASE.BAT"
mcopy -i "$d/data.img" "$d/CPYCASE.BAT" ::EXAMPLE/
printf '@echo off\r\npath A:\\\r\nB:\r\ncd EXAMPLE\r\ncommand /c CPYCASE.BAT >A:\\TRACE.TXT\r\necho CAPTURE-DONE\r\n' > "$d/AUTOEXEC.BAT"
mcopy -o -i "$d/boot.img" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
printf 'wait CAPTURE-DONE\nshot result\nend\n' > "$d/steps"
cc -std=c11 -O2 -Wall -Wextra -Werror goldens/dataloss/drive.c -o "$d/drive"
"$d/drive" "$d" "$d/boot.img" "$d/data.img" - "$d/steps" > "$d/driver.log" 2>&1
mtype -i "$d/boot.img" ::TRACE.TXT > "$d/TRACE.TXT"
for name in ONE TWO BOTH; do
    for ext in BAK SAV; do
        mtype -i "$d/data.img" "::EXAMPLE/$name.$ext" > "$d/$name.$ext"
    done
done
