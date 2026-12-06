#!/bin/sh
# A slow disk is not a failed disk (initech-rn1zs). QEMU throttles DATA's
# writes to 256 bytes a second, so each sector, and the cache flush after
# it, keeps BSY set for about two seconds. An ATA drive may hold BSY for up
# to 31 seconds (ATA-1, X3T9.2/791D, power-on and reset), so COPY must
# finish as genuine DOS 3.30 reports a copy (critical33/copy-fail.txt form)
# and the file must read back. Red before: the driver gave up after a fixed
# poll count, about 1.5 seconds on QEMU, and the copy stopped at "General
# Failure error writing drive A". QEMU only: Bochs has no write throttle.
# The throttle rides in the harness's --disk2 drive string.
set -eu
top=$(cd "$1" && pwd)
out=$2
cd "$top"
mkdir -p "$out"
out=$(cd "$out" && pwd)
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
fail() { echo "RED slow-disk: $*"; exit 1; }

cp build/image/boot.img "$out/boot.img"
cp build/image/data.img "$out/data.img"
mcopy -o -i "$out/boot.img@@32256" ::HELLO.TXT "$out/hello.txt" || fail 'no C:\HELLO.TXT'
keys=$(printf 'copy hello.txt a:slow.txt\n' | build/factory/keys)
export DESKTOP_SERIAL="$out/run.serial"
build/factory/qemu_harness --disk "$out/boot.img" \
    --disk2 "$out/data.img,throttling.bps-write=256" --keys "$keys" --boot-rw \
    --keys-after SHELL-READY --timeout-ms 120000 --expect 'copied' \
    --quit-after 'copied' --name run --out "$out" \
    > "$out/stdout" 2> "$out/report" ||
    { tr -d '\r' < "$out/run.serial" | grep -a 'error writing' || :; fail "COPY did not finish ($out/report)"; }
grep -F 'triple_fault=0' "$out/report" >/dev/null || fail 'CPU fault'
tr -d '\r' < "$out/run.serial" | grep -Fx '        1 File(s) copied' >/dev/null || fail 'no copy report'
if grep -a 'General Failure' "$out/run.serial"; then fail 'critical error on a slow write'; fi
mcopy -o -i "$out/data.img" ::SLOW.TXT "$out/slow.txt" || fail 'A:\SLOW.TXT missing'
cmp "$out/hello.txt" "$out/slow.txt" || fail 'A:\SLOW.TXT has the wrong bytes'
echo 'ok slow-disk: a two-second write completes; COPY reports it and the bytes read back'
