#!/bin/sh
# The Bochs harness fails a replay whose completion marker arrives while
# input is still unsent (trace_late), but not one with only "w<ms>" pauses
# left: a journey that quits on its last key ends with such a pause.
set -eu
cd "$(dirname "$0")/../.."
make -s -C factory "$PWD/build/factory/bochs_harness"
export INITECH_TEST_RAM_MB=8
mkdir -p build/factory
out=$(mktemp -d "$PWD/build/factory/trace-late.XXXXXX")
echo "Trace-late evidence: $out"
fail() { echo "FAIL trace late: $* ($out)" >&2; exit 1; }
run() {
 name=$1 keys=$2
 rc=0
 build/factory/bochs_harness --disk build/image/boot.img --keys-after SHELL-READY \
  --keys "$keys" --quit-after 'Bad command or file name' --timeout-ms 90000 \
  --name run --out "$out/$name" > "$out/$name.report" 2>&1 || rc=$?
 grep -F 'quit_marker_found=1' "$out/$name.report" > /dev/null || fail "$name: no completion marker"
 echo "$rc"
}
mkdir "$out/pause" "$out/input"
[ "$(run pause 'kz,kq,kret,w8000')" = 0 ] || fail 'a trailing pause counted as late input'
[ "$(run input 'kz,kq,kret,w8000,kx')" != 0 ] && grep -F 'trace_late=1' "$out/input.report" > /dev/null ||
 fail 'a key left unsent was not late'
echo 'ok trace late: trailing pause completes, unsent key fails'
