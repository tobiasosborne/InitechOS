#!/bin/sh
# Replay the genuine III+ length boundary and prove that the command after
# an oversized line still runs, for both STATUS settings.
set -eu
root=$1
out=$2
mkdir -p "$out"
export MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
fail() { echo "FAIL s872: $*" >&2; exit 1; }
. tests/native/media.sh
native_media_prepare
keys() { printf '%s\n' "$1" | "$root/build/factory/keys" | sed 's/\(^\|,\)/\1k/g'; }
command_of_length() {
    awk -v goal="$1" 'BEGIN {
        printf "kshift-slash,kspc,kl,ke,kn,kshift-9,kapostrophe"
        for (i = 9; i < goal; i++) printf ",ka"
        printf ",kapostrophe,kshift-0,kret\n"
    }'
}
printf '@echo off\r\necho AUDITFINISHED\r\n' > "$out/DONE.BAT"
mcopy -o -i "$media_work" "$out/DONE.BAT" ::APPS/
short=$(command_of_length 254)
long=$(command_of_length 300)
# A 255-byte line with a valid assignment prefix must leave the variable alone.
boundary=$(awk 'BEGIN {
    printf "ka,kequal,k6,k6,k7,k5"
    for (i = 6; i < 255; i++) printf ",kspc"
    printf ",kret\n"
}')
spec="$(keys 'cd apps'),w200,$(keys initbase),w600,$(keys 'set status off'),w200"
spec="$spec,$short,w250,$long,w250,kshift-slash,$(keys ' 6672'),w250"
spec="$spec,$(keys 'set status on'),w200,$short,w250,$(keys 'a=0'),$boundary,w250"
spec="$spec,kshift-slash,kspc,k6,k6,k7,k3,kshift-equal,ka,kret,w250,$(keys quit),w700,$(keys done),w600"
media_run qemu "$root/build/factory/qemu_harness" --name run --out "$out" \
    --timeout-ms 125000 --mouse "$spec" --keys-after SHELL-READY \
    --expect AUDITFINISHED --legacy-quit > "$out/stdout" 2> "$out/report" ||
    fail "guest did not return through DOS (see $out/report)"
tr -d '\r' < "$out/run.serial" > "$out/trace.txt"
grep -Eq '^ *6672(\.|$)' "$out/trace.txt" || fail 'command after the 300-character line'
grep -Eq '^ *6673(Enter a dBASE III PLUS command\.|$)' "$out/trace.txt" ||
    fail '255-character line must leave the variable alone'
[ "$(grep -Ec '^ *245(\. |Enter a dBASE III PLUS command\.|$)' "$out/trace.txt")" -eq 2 ] ||
    fail '254 characters in both modes'
[ "$(grep -c '18  Line exceeds maximum of 254 characters\.' "$out/trace.txt")" -eq 2 ] ||
    fail 'error 18 for both rejected lines'
printf 'INITECH_CHECKS 4 failures=0\n'
