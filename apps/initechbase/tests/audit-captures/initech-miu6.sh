#!/bin/sh
# The phase 4 genuine III+ session typed x into the loop. INKEY in the
# handler reported 120 and the loop ended with DONE true.
set -eu
root=$1
out=$2
mkdir -p "$out"
export MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
fail() { echo "FAIL miu6: $*" >&2; exit 1; }
. tests/native/media.sh
native_media_prepare
cp tests/audit-captures/miu6/*.PRG "$out/"
printf '@echo off\r\necho AUDITFINISHED\r\n' > "$out/DONE.BAT"
mcopy -o -i "$media_work" "$out/"*.PRG "$out/DONE.BAT" ::APPS/
keys() { printf '%s\n' "$1" | "$root/build/factory/keys" | sed 's/\(^\|,\)/\1k/g'; }
spec="$(keys 'cd apps'),w300,$(keys initbase),w1500,$(keys 'do cap'),WLOOPSTART,kx,WLOOPEND"
spec="$spec,w300,kret,w500,$(keys quit),w1200,$(keys done),w600"
media_run qemu "$root/build/factory/qemu_harness" --name run --out "$out" \
    --timeout-ms 30000 --mouse "$spec" --keys-after SHELL-READY \
    --expect AUDITFINISHED --legacy-quit > "$out/stdout" 2> "$out/report" ||
    fail "guest did not return through DOS (see $out/report)"
media_readback qemu "$out/report"
mcopy -o -i "$media_volume" ::APPS/TRACE.TXT "$out/"
tr -d '\r\032' < "$out/TRACE.TXT" > "$out/trace.txt"
grep -Eq '^TRAPPED +120$' "$out/trace.txt" || fail 'handler must read the x that triggered it'
grep -Eq '^LOOPEND +[0-9]+ \.T\.$' "$out/trace.txt" || fail 'handler must stop the loop'
printf 'INITECH_CHECKS 2 failures=0\n'
