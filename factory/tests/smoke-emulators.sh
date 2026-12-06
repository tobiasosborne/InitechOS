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
# A deferring caller goes on to grade QEMU, then sees the Bochs status.
rc=0
out=$work/defer sh -c '
 set -e
 mkdir "$out"
 INITECH_FULL_SMOKE=1 SMOKE_EMULATORS_DEFER=1
 run_emulator() { [ "$1" = qemu ] || exit 19; }
 . factory/smoke-emulators.sh
 smoke_emulators qemu bochs
 [ -f "$out/qemu.checks" ] && [ ! -f "$out/bochs.checks" ] && echo graded qemu
 exit "$smoke_rc"
' > "$work/defer.stdout" 2> "$work/defer.stderr" || rc=$?
[ "$rc" -eq 19 ] && grep -Fx 'graded qemu' "$work/defer.stdout" > /dev/null ||
 fail "deferred status: exit $rc, $(cat "$work/defer.stdout" "$work/defer.stderr")"
echo 'ok smoke-emulators: unreadable log reported, the other status kept, deferred status'
