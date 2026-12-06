#!/bin/sh
# Replay against the installed C: system (initech-5o7p3). FDISK on the
# system disk shows its menu and partition data and refuses the options that
# would change it (operator 2026-12-06, initech-q0kg7; initech-136z5): keys
# from a redirected file choose Display, then Create, Change and Delete,
# each answered with ESC, and ESC leaves FDISK with status 0. The partition
# row must be the one sfdisk reads from the same MBR, on FDISK's fixed
# 16-head, 63-sector cylinders (fdisk.c CYL_SECTORS).
# Run from the product root after make image. Use a short, fresh output path.
set -eu
cpu=$1 mode=$2 out=$3
case $cpu in qemu|bochs) ;; *) exit 2;; esac
case $mode in alone|with-data) ;; *) exit 2;; esac
mkdir "$out"
out=$(realpath "$out")
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C
fail() { echo "FAIL FDISK $cpu $mode: $*" >&2; exit 1; }

{
    printf '@ECHO OFF\r\nECHO FDISK-C-START\r\n'
    printf 'IF NOT EXIST C:\\FDISK.COM GOTO FAIL\r\n'
    if [ "$mode" = with-data ]; then
        printf 'A:\r\nIF NOT EXIST FDISKA.TXT GOTO FAIL\r\n'
    fi
    printf 'C:\\FDISK.COM <C:\\FDKEYS.TXT\r\nIF ERRORLEVEL 1 GOTO FAIL\r\n'
    printf 'ECHO FDISK-REFUSED\r\nC:\\FDISK.COM /Z\r\nIF ERRORLEVEL 2 GOTO FAIL\r\nIF NOT ERRORLEVEL 1 GOTO FAIL\r\n'
    printf 'ECHO FDISK-SWITCH-REFUSED\r\nGOTO DONE\r\n:FAIL\r\nECHO FDISK-WRONG-STATUS\r\n'
    printf ':DONE\r\nECHO FDISK-NATIVE-DONE\r\n'
} > "$out/C-AUTOEXEC.BAT"
printf '4\r\0331\r\0332\r\0333\r\033\033' > "$out/FDKEYS.TXT"
cp build/image/boot.img "$out/boot.img"
mcopy -o -i "$out/boot.img@@32256" "$out/C-AUTOEXEC.BAT" ::AUTOEXEC.BAT
mcopy -o -i "$out/boot.img@@32256" "$out/FDKEYS.TXT" ::FDKEYS.TXT
cp "$out/boot.img" "$out/before-c.img"
set -- --disk "$out/boot.img"
if [ "$mode" = with-data ]; then
    cp build/image/data.img "$out/data.img"
    printf 'Independent A volume\r\n' > "$out/FDISKA.TXT"
    printf '@ECHO OFF\r\nECHO FDISK-WRONG-AUTOEXEC\r\nECHO FDISK-NATIVE-DONE\r\n' > "$out/A-AUTOEXEC.BAT"
    mcopy -o -i "$out/data.img" "$out/A-AUTOEXEC.BAT" ::AUTOEXEC.BAT
    mcopy -o -i "$out/data.img" "$out/FDISKA.TXT" ::FDISKA.TXT
    cp "$out/data.img" "$out/before-a.img"
    set -- "$@" --disk2 "$out/data.img"
fi
if [ "$cpu" = qemu ]; then set -- "$@" --boot-rw; fi

# FDISK reads every key from the file; one it waited for would stop the
# batch, and the completion marker would never arrive.
rc=0
"build/factory/${cpu}_harness" "$@" --out "$out" --name fdisk \
    --expect FDISK-NATIVE-DONE --quit-after FDISK-NATIVE-DONE \
    --timeout-ms "${FDISK_NATIVE_TIMEOUT_MS:-30000}" \
    > "$out/stdout" 2> "$out/report" || rc=$?
actual=$out/boot.img
if [ "$cpu" = bochs ]; then
    actual=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/report")
    [ -f "$actual" ] || fail 'missing Bochs writable boot copy'
fi
cmp "$out/before-c.img" "$actual" || fail 'whole physical C disk changed'
if [ "$mode" = with-data ]; then
    cmp "$out/before-a.img" "$out/data.img" || fail 'whole physical A disk changed'
fi
[ "$rc" = 0 ] || fail "session did not complete (harness exit $rc)"
tr -d '\r' < "$out/fdisk.serial" > "$out/text"
grep -Fx 'Directory of C:\' "$out/text" >/dev/null || fail 'C startup missing'
grep -Fx 'FDISK-C-START' "$out/text" >/dev/null || fail 'C AUTOEXEC missing'
grep -Fx 'FDISK-REFUSED' "$out/text" >/dev/null || fail 'FDISK did not return status 0 after ESC'
session=$(sed -n '/^FDISK-C-START$/,/^FDISK-REFUSED$/p' "$out/text")
printf '%s\n' "$session" | grep -Fx 'Choose one of the following:' >/dev/null || fail 'no FDISK menu on the system disk'
printf '%s\n' "$session" | grep -Fx 'Display Partition Information' >/dev/null || fail 'no partition data on the system disk'
refusals=$(printf '%s\n' "$session" | grep -Fxc 'Cannot use FDISK on the system disk' || :)
[ "$refusals" = 3 ] || fail "$refusals system-disk refusals for Create, Change and Delete, want 3"
# The row an independent reader gives: sfdisk's start and size of the
# active primary partition, in cylinders of 1008 sectors.
row=$(sfdisk --dump "$out/before-c.img" 2>/dev/null | awk -F'[=,]' '/bootable/ {
    for (i = 1; i <= NF; i++) { gsub(/ /, "", $i); if ($i == "start") s = $(i+1); if ($i == "size") n = $(i+1) }
    a = int(s / 1008); z = int((s + n - 1) / 1008); printf " C:  1       A    PRI DOS%6d%6d%6d", a, z, z - a + 1 }')
[ -n "$row" ] || fail 'sfdisk read no active partition'
printf '%s\n' "$session" | grep -Fx "$row" >/dev/null || fail "no partition row \"$row\""
sed -n '/^FDISK-REFUSED$/,/^FDISK-SWITCH-REFUSED$/p' "$out/text" |
    grep -Fx 'Invalid parameter' >/dev/null || fail 'missing unsupported-switch refusal'
grep -Fx FDISK-SWITCH-REFUSED "$out/text" >/dev/null || fail 'FDISK /Z did not return status 1'
if grep -E 'FDISK-WRONG-|Bad command or file name|PANIC' "$out/text"; then
    fail 'unexpected guest path'
fi
echo "GREEN FDISK $cpu $mode: system disk shown, its changes refused, entire attached disks unchanged"
