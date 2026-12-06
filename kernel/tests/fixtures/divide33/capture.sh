#!/bin/sh
# Real Packard Bell MS-DOS 3.30 on QEMU, booted from its own diskette. A .COM
# that divides by zero with no INT 0 handler of its own is run at the prompt
# (prompt), from a batch file (batch) and by EXEC from a probe that prints
# AH=4Dh (exec). Writes prompt.txt, batch.txt and exec.txt, blank lines kept
# and trailing ones dropped, in the directory given. Nothing from InitechDOS
# is used.
# capture.sh ABSOLUTE-NEW-DIRECTORY
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/../../../.." && pwd)
out=${1:?absolute capture output directory}
media=${DOS33_BOOT:-"$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img"}
test "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30
if [ -e "$out" ]; then echo "capture output must be a new directory" >&2; exit 2; fi
mkdir -p "$out"; cd "$out"
cc -O2 "$root/goldens/dataloss/drive.c" -o drive
here=$root/kernel/tests/fixtures/divide33
nasm -f bin -o DIVZ.COM "$here/divz.asm"
nasm -f bin -o XPROBE.COM "$here/xprobe.asm"
printf '@ECHO OFF\r\nPROMPT $P$G\r\nECHO READY\r\n' > AUTOEXEC.BAT
printf 'DIVZ\r\nECHO AFTER-DIVZ\r\n' > D.BAT
session() {  # NAME FIRST-LINE-PATTERN STEP...
 name=$1 from=$2; shift 2; d=$out/$name; mkdir "$d"
 cp "$media" "$d/boot.img"
 mdel -i "$d/boot.img" ::BACKUP.COM   # room on the full diskette
 mcopy -o -i "$d/boot.img" AUTOEXEC.BAT ::AUTOEXEC.BAT
 mcopy -i "$d/boot.img" DIVZ.COM XPROBE.COM D.BAT ::
 printf 'wait READY\n' > "$d/steps"; printf '%s\n' "$@" >> "$d/steps"
 printf 'sleep 5\nshot result\nend\n' >> "$d/steps"
 ./drive "$d" "$d/boot.img" - - "$d/steps"
 sed "s/ *\$//" "$d/result.txt" | sed -n "/$from/,\$p" | awk '/^$/{n++;next}{while(n){printf "\r\n";n--}printf "%s\r\n",$0}' > "$out/$name.txt"
}
session prompt '^A:.>divz' 'type divz' 'key ret' 'sleep 6' 'type echo survived' 'key ret' &
session batch '^A:.>d$' 'type d' 'key ret' 'sleep 6' 'type echo survived' 'key ret' &
session exec '^A:.>xprobe' 'type xprobe' 'key ret' 'sleep 6' &
wait
