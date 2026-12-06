#!/bin/sh
# smoke_emulators reports every emulator's status even when one log cannot
# be read (review of 522a6186, row 6: a directory at qemu.smoke-log made
# the collector exit at cat and drop the Bochs exit 19).
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
fail() { echo "FAIL smoke-emulators: $*" >&2; exit 1; }
# Its own shell: set -e is off inside a command tested by ||.
rc=0
out=$work sh -c '
 set -e
 INITECH_FULL_SMOKE=1
 run_emulator() { [ "$1" = qemu ] || exit 19; }
 . factory/smoke-emulators.sh
 mkdir "$out/qemu.smoke-log"
 smoke_emulators qemu bochs
' > "$work/stdout" 2> "$work/stderr" || rc=$?
[ "$rc" -ne 0 ] || fail 'an unreadable log and a failed emulator passed'
grep -F 'bochs (exit 19)' "$work/stderr" > /dev/null || fail "Bochs exit 19 lost: $(cat "$work/stderr")"
grep -F 'qemu' "$work/stderr" > /dev/null || fail "unreadable QEMU log not reported: $(cat "$work/stderr")"
echo 'ok smoke-emulators: unreadable log reported, the other status kept'
