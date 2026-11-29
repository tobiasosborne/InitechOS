#!/bin/sh
set -eu
root=${1:?root} out=${3:?output}
cd "$root"
mkdir -p "$out"
out=$(realpath "$out")
. factory/image/test-media.sh
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C TZ=UTC
ref=$root/dos/command/tests/dos33/reference/prompt-batch
cc -std=c11 -O2 -Wall -Wextra -Werror dos/tests/runtime/interact-keys.c -o "$out/keys-tool"
for cpu in ${DOS_PROMPT_BATCH_EMULATORS:-qemu bochs}; do
    d=$(mktemp -d "$out/$cpu.XXXXXX")
    media_prepare "${DOS_TEST_MEDIA:-staged}" with-data "$d"
    [ "$media_system" = C ]
    sh dos/command/tests/prompt-batch-media.sh "$ref" "$d" "$media_work"
    printf '@echo off\r\necho PROMPT-BATCH-READY\r\n' > "$d/AUTOEXEC.BAT"
    mcopy -o -i "$media_work" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
    "$out/keys-tool" < "$ref/commands.txt" > "$d/keys"
    media_run "$cpu" "build/factory/${cpu}_harness" \
        --keys-after SHELL-READY --keys "$(cat "$d/keys")" \
        --expect prompt-batch-done --quit-after prompt-batch-done --timeout-ms 60000 \
        --out "$d" --name run > "$d/stdout" 2> "$d/report" ||
        { cat "$d/report" >&2; exit 2; }
    grep -F 'OK=1' "$d/report" >/dev/null
    grep -F 'triple_fault=0' "$d/report" >/dev/null
    tr -d '\r' < "$d/run.serial" > "$d/text"
    grep -qx prompt-batch-done "$d/text"
    media_readback "$cpu" "$d/report"
    sh dos/command/tests/prompt-batch-check.sh "$ref" "$d" "$media_volume" installed
done
