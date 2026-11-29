#!/bin/sh
# The DOS PRN binding is observable on the system's serial sink.
# Suppress screen copies while comparing the genuine parallel-port bytes.
set -eu
root=$1
out=$2
mkdir -p "$out"
export LC_ALL=C MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
fail() { echo "FAIL 60hn: $*" >&2; exit 1; }
. tests/native/media.sh
native_media_prepare
fixture=tests/audit-captures/initech-60hn
sed 's/$/\r/' > "$out/PRNTEST.PRG" <<'EOF'
SET TALK OFF
SET STATUS OFF
ON ERROR STORE ERROR() TO PRNERR
? "PRN-BEGIN"
SET CONSOLE OFF
SET PRINT ON
? "PRINTED-LINE"
USE PARTS
LIST CODE,QTY
SET PRINT OFF
LIST CODE,QTY TO PRINT
SET CONSOLE ON
? "PRN-END"
RETURN
EOF
printf '@echo off\r\necho AUDITFINISHED\r\n' > "$out/DONE.BAT"
mcopy -o -i "$media_work" "$fixture/PARTS.DBF" "$out/PRNTEST.PRG" "$out/DONE.BAT" ::APPS/
keys() { printf '%s\n' "$1" | "$root/build/factory/keys" | sed 's/\(^\|,\)/\1k/g'; }
spec="$(keys 'cd apps'),w300,$(keys initbase),w600,$(keys 'do prntest'),w500"
spec="$spec,$(keys quit),w700,$(keys done),w600"
media_run qemu "$root/build/factory/qemu_harness" --name run --out "$out" \
    --timeout-ms 25000 --mouse "$spec" --keys-after SHELL-READY \
    --expect AUDITFINISHED --legacy-quit > "$out/stdout" 2> "$out/report" ||
    fail "guest did not return through DOS (see $out/report)"
start=$(grep -abo 'PRN-BEGIN' "$out/run.serial" | cut -d: -f1)
end=$(grep -abo 'PRN-END' "$out/run.serial" | cut -d: -f1)
[ -n "$start" ] && [ -n "$end" ] || fail 'printer command did not finish'
start=$((start + 9))
end=$((end - 2))
[ "$end" -ge "$start" ] || fail 'invalid printer span'
dd if="$out/run.serial" of="$out/PRINTER.OUT" bs=1 skip="$start" count="$((end - start))" status=none
cmp "$fixture/PRINTER.REF" "$out/PRINTER.OUT" || fail 'printer bytes differ from genuine III+'
printf 'INITECH_CHECKS 1 failures=0\n'
