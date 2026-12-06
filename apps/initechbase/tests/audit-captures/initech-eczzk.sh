#!/bin/sh
# Genuine III+ (eczzk/TRACE.REF): ON KEY runs again at every statement
# while its key is still unread; the second run reads INKEY() = 120.
set -eu
root=$1
out=$2
mkdir -p "$out"
export MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
fail() { echo "FAIL eczzk: $*" >&2; exit 1; }
. tests/native/media.sh
native_media_prepare
cp tests/audit-captures/eczzk/*.PRG "$out/"
printf '@echo off\r\necho AUDITFINISHED\r\n' > "$out/DONE.BAT"
mcopy -o -i "$media_work" "$out/"*.PRG "$out/DONE.BAT" ::APPS/
keys() { printf '%s\n' "$1" | "$root/build/factory/keys" | sed 's/\(^\|,\)/\1k/g'; }
spec="$(keys 'cd apps'),w300,$(keys initbase),w1500,$(keys 'do cap'),WLOOPSTART,kx,WHITS"
spec="$spec,w300,kret,w500,$(keys quit),w1200,$(keys done),w600"
media_run qemu "$root/build/factory/qemu_harness" --name run --out "$out" \
    --timeout-ms 30000 --mouse "$spec" --keys-after SHELL-READY \
    --expect AUDITFINISHED --legacy-quit > "$out/stdout" 2> "$out/report" ||
    fail "guest did not return through DOS (see $out/report)"
media_readback qemu "$out/report"
mcopy -o -i "$media_volume" ::APPS/TRACE.TXT "$out/"
tr -d '\r\032' < "$out/TRACE.TXT" > "$out/trace.txt"
tr -d '\r\032' < tests/audit-captures/eczzk/TRACE.REF > "$out/trace.ref"
cmp -s "$out/trace.ref" "$out/trace.txt" || { diff "$out/trace.ref" "$out/trace.txt" >&2; fail 'trace differs from genuine'; }
printf 'INITECH_CHECKS 1 failures=0\n'
