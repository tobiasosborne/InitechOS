#!/bin/sh
# Ctrl-C stops TYPE with BREAK OFF (initech-p6gzx). At the prompt, BREAK
# OFF being the default, TYPE \TURBO\TURBO.PAS (268,997 bytes) and Ctrl-C
# one second in. Genuine DOS 3.30 stops at once: the output ends with ^C and
# the prompt follows (tests/fixtures/break33/type.txt). VER, typed after
# the key, must run within seconds, and TYPE must have printed only a
# part of the file. Red before: the key waited for the whole file, about
# 160 seconds on QEMU. QEMU only; the check is the same code on Bochs.
set -eu
top=$(cd "$1" && pwd)
out=$2
cd "$top"
mkdir -p "$out"
out=$(cd "$out" && pwd)
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
fail() { echo "RED break-off: $*"; exit 1; }
capture=kernel/tests/fixtures/break33/type.txt
tr -d '\r' < "$capture" | grep -Eq '\^C *$' || fail 'capture has no ^C line'
cp build/image/boot.img "$out/boot.img"
mcopy -o -i "$out/boot.img@@32256" ::TURBO/TURBO.PAS "$out/turbo.pas" || fail 'no C:\TURBO\TURBO.PAS'
size=$(wc -c < "$out/turbo.pas")
export DESKTOP_SERIAL="$out/run.serial"
k() { printf '%s' "$1" | build/factory/keys | sed 's/\([^,][^,]*\)/k\1/g'; }
trace="$(k 'break
'),w1000,$(k 'type \turbo\turbo.pas
'),w1000,kctrl-c,w1000,$(k 'ver
')"
build/factory/qemu_harness --disk "$out/boot.img" --mouse "$trace" \
    --keys-after SHELL-READY --timeout-ms 40000 --expect 'InitechDOS Version' \
    --quit-after 'InitechDOS Version' --name run --out "$out" \
    > "$out/stdout" 2> "$out/report" || fail "the line after Ctrl-C did not run in time ($out/report)"
grep -F 'triple_fault=0' "$out/report" >/dev/null || fail 'CPU fault'
tr -d '\r' < "$out/run.serial" > "$out/serial"
grep -q '\^C' "$out/serial" || fail 'no ^C'
printed=$(wc -c < "$out/serial")
[ "$printed" -lt "$size" ] || fail "TYPE printed $printed bytes, the file has $size"
grep -Fxq 'BREAK is off' "$out/serial" || fail 'BREAK was not off'
echo "ok break-off: Ctrl-C stopped TYPE after $printed of $size bytes, with BREAK off"
