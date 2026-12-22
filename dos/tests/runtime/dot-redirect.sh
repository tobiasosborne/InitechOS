#!/bin/sh
# ECHO with a character straight after it, and a drive change, each with its
# output redirected, against genuine DOS 3.30 (reference/dot-redirect).
set -eu
root=${1:?root}
out=${2:?output}
cd "$root"
mkdir -p "$out"
out=$(realpath "$out")
rm -rf "$out/assertion" "$out/result" "$out/transport.ok" "$out/files"
. "$root/dos/tests/runtime/verdict.sh"
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
ref=$root/dos/command/tests/dos33/reference/dot-redirect
truncate -s 0 "$out/data.img"
truncate -s 1474560 "$out/data.img"
mformat -i "$out/data.img" -f 1440 ::
nasm -f bin dos/tests/runtime/done.asm -o "$out/DONE.COM"
# The data disk is A: here and B: there; the other drive is C: here, A: there.
sed 's/^a: /c: /; s/^[bB]:/a:/' "$ref/AUTOEXEC.BAT" > "$out/AUTOEXEC.BAT"
mcopy -o -i "$out/data.img" "$out/AUTOEXEC.BAT" "$ref/SEP.BAT" "$out/DONE.COM" ::
printf 'done\n' | build/factory/keys > "$out/keys"
sh dos/tests/runtime/execute.sh "$root" "${DOS_SESSION_BOOT:-build/image/boot.img}" \
    "$out" "$(cat "$out/keys")" TRANSPORT-DONE ||
    error 'dot-redirect transport did not complete'
mkdir "$out/files"
mcopy -i "$out/data.img" '::*.OUT' "$out/files/"
(cd "$out/files" && for f in *; do printf '%s' "$f"; od -An -v -w64 -tx1 "$f"; [ -s "$f" ] || echo; done) > "$out/outputs.txt"
require 'the files DOS 3.30 wrote, and no others' diff "$ref/outputs.txt" "$out/outputs.txt"
sed -n '/^DOT *$/,/^CAPTURE-DONE/s/ *$//p' "$ref/result.txt" | sed 's/^A:\\$/C:\\/' > "$out/screen.expected"
sed -n '/^DOT *$/,/^CAPTURE-DONE/s/ *$//p' "$out/text" > "$out/screen"
require 'the screen DOS 3.30 showed' diff "$out/screen.expected" "$out/screen"
echo 'GREEN ECHO with a separator, and drive changes, redirected as DOS 3.30'
