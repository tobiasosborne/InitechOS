#!/bin/sh
# Real Packard Bell MS-DOS 3.30 on QEMU, booted from its own diskette, with a
# 10 MB FAT12 C: (mtools) whose AUDIT.TXT first sector, LBA 112, fails every
# read (blkdebug). Writes the second set of captures in this directory:
# fail-fail-abort, probe, batch-abort, copy-ignore and copy-fail. Nothing
# from InitechDOS is used. capture.sh ABSOLUTE-NEW-DIRECTORY
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/../../../.." && pwd)
out=${1:?absolute capture output directory}
media=${DOS33_BOOT:-"$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img"}
test "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30
if [ -e "$out" ]; then echo "capture output must be a new directory" >&2; exit 2; fi
mkdir -p "$out"; cd "$out"
cc -O2 "$root/goldens/dataloss/drive.c" -o drive
nasm -f bin -o PROBE.COM "$root/kernel/tests/fixtures/critical33/probe.asm"
awk 'BEGIN { for (i = 0; i < 80; i++) printf "AUDIT LINE %04d\r\n", i }' | head -c 1235 > AUDIT.TXT
printf '@ECHO OFF\r\nPROMPT $P$G\r\nECHO READY\r\n' > AUTOEXEC.BAT
printf 'TYPE C:\\AUDIT.TXT\r\nECHO AFTER-TYPE\r\n' > T.BAT
export MTOOLSRC="$out/mtoolsrc"
printf 'drive c: file="%s/hd0.img" partition=1\nmtools_skip_check=1\n' "$out" > "$MTOOLSRC"
truncate -s $((20*16*63*512)) hd0.img
mpartition -I c:; mpartition -c -t 20 -h 16 -s 63 -a c:
mformat -T 20097 -h 16 -s 63 -H 63 c:
printf '\001' | dd of=hd0.img bs=1 seek=$((0x1be+4)) conv=notrunc 2>/dev/null  # type 01h
touch -d "1992-03-02 09:30" AUDIT.TXT; mcopy -m AUDIT.TXT c:AUDIT.TXT
test "$(mshowfat c:AUDIT.TXT)" = "C:/AUDIT.TXT <2>"           # cluster 2 = LBA 112
printf '[inject-error]\nevent = "read_aio"\nerrno = "5"\nsector = "112"\nonce = "off"\nimmediately = "off"\n' > blk.conf
session() {  # NAME FIRST-LINE-PATTERN STEP...
 name=$1 from=$2; shift 2; d=$out/$name; mkdir "$d"
 cp "$media" "$d/boot.img"; cp hd0.img "$d/hd.img"
 mcopy -o -i "$d/boot.img" AUTOEXEC.BAT ::AUTOEXEC.BAT
 mcopy -i "$d/boot.img" PROBE.COM T.BAT ::
 printf 'wait READY\n' > "$d/steps"; printf '%s\n' "$@" >> "$d/steps"
 printf 'sleep 5\nshot result\nend\n' >> "$d/steps"
 ./drive "$d" "$d/boot.img" - "blkdebug:$out/blk.conf:$d/hd.img" "$d/steps"
 grep -v '^ *$' "$d/result.txt" | sed 's/ *$//' | sed -n "/$from/,\$p" | awk '{printf "%s\r\n",$0}' > "$out/$name.txt"
}
session fail-fail-abort 'type c:' 'type type c:\audit.txt' 'key ret' 'sleep 8' \
 'type f' 'sleep 8' 'type f' 'sleep 8' 'type a' 'sleep 4' 'type echo survived' 'key ret' &
session probe '^A:.>probe' 'type probe' 'key ret' 'sleep 8' 'type f' &
session batch-abort '^A:.>t$' 'type t' 'key ret' 'sleep 8' 'type a' &
session copy-ignore '^A:.>copy' 'type copy c:\audit.txt c:\out.txt' 'key ret' 'sleep 8' 'type i' &
session copy-fail '^A:.>copy' 'type copy c:\audit.txt c:\out.txt' 'key ret' 'sleep 8' 'type f' \
 'sleep 6' 'type dir c:' 'key ret' &
wait
