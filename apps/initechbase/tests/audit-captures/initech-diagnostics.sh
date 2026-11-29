#!/bin/sh
# Phase 4 III+ captures initech-jkhg/genuine/err.txt and real-dot/typo.txt.
set -eu
root=$1
out=$2
mkdir -p "$out"
export MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
fail() { echo "FAIL diagnostics: $*" >&2; exit 1; }
. tests/native/media.sh
native_media_prepare
printf '? "INBAD"\r\nUSE NOSUCH\r\n? "NEVER"\r\nRETURN\r\n' > "$out/BAD.PRG"
printf '@echo off\r\necho AUDITFINISHED\r\n' > "$out/DONE.BAT"
mcopy -o -i "$media_work" "$out/BAD.PRG" "$out/DONE.BAT" ::APPS/
keys() { printf '%s\n' "$1" | "$root/build/factory/keys" | sed 's/\(^\|,\)/\1k/g'; }
spec="$(keys 'cd apps'),w300,$(keys initbase),w600,$(keys 'do bad'),w500,kc,w300"
spec="$spec,$(keys lsit),w300,kn,w200,kshift-slash,$(keys ' 8872'),w300,$(keys quit),w700,$(keys done),w600"
media_run qemu "$root/build/factory/qemu_harness" --name run --out "$out" \
    --timeout-ms 25000 --mouse "$spec" --keys-after SHELL-READY \
    --expect AUDITFINISHED --legacy-quit > "$out/stdout" 2> "$out/report" ||
    fail "guest did not return through DOS (see $out/report)"
tr '\r' '\n' < "$out/run.serial" > "$out/trace.txt"
grep -Fx 'File does not exist.' "$out/trace.txt" || fail 'program error on its own line'
grep -Fx 'USE NOSUCH' "$out/trace.txt" || fail 'failed statement'
grep -Fx 'Called from - C:bad.prg' "$out/trace.txt" || fail 'program and drive'
grep -F 'Cancel, Ignore, or Suspend? (C, I, or S)' "$out/trace.txt" || fail 'recovery choices'
if grep -F 'NEVER' "$out/trace.txt"; then fail 'Cancel stops the program'; fi
grep -Fx '*** Unrecognized command verb.' "$out/trace.txt" || fail 'dot-prompt error text'
grep -Fx '      ?' "$out/trace.txt" || fail 'error marker below the command'
grep -Fx 'lsit' "$out/trace.txt" || fail 'mistyped command is echoed again'
grep -F 'Do you want some help? (Y/N) No' "$out/trace.txt" || fail 'dot-prompt help offered and declined'
grep -Eq '^ *8872(\.|$)' "$out/trace.txt" || fail 'next dot command still runs'
printf 'INITECH_CHECKS 9 failures=0\n'
