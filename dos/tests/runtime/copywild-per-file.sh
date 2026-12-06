#!/bin/sh
set -eu
root=${1:?root} boot=${2:?boot} out=${3:?output}
cd "$root"
mkdir -p "$out"
out=$(realpath "$out")
. factory/image/test-media.sh
. dos/tests/runtime/session-media.sh
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C TZ=UTC
ref=$root/dos/command/tests/dos33/reference/copywild-per-file
cc -std=c11 -O2 -Wall -Wextra -Werror dos/tests/runtime/interact-keys.c -o "$out/keys-tool"
{
    printf 'cd example\n'
    cat "$ref/commands.txt"
    printf 'echo copy-proof-done\n'
} | "$out/keys-tool" > "$out/keys"
gzip -dc "$ref/before-data.img.gz" > "$out/reference.img"
for cpu in ${DOS_COPYWILD_EMULATORS:-qemu bochs}; do
    d=$(mktemp -d "$out/$cpu.XXXXXX")
    media_prepare with-data "$d" "$(dirname "$boot")" "$boot"
    mmd -i "$media_work" ::EXAMPLE
    for name in ONE TWO BOTH; do
        mtype -i "$out/reference.img" "::EXAMPLE/$name.TXT" > "$d/$name.TXT"
        mcopy -i "$media_work" "$d/$name.TXT" ::EXAMPLE/
    done
    printf '@echo off\r\necho COPYWILD-READY\r\n' > "$d/AUTOEXEC.BAT"
    mcopy -o -i "$media_work" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
    completion=copy-proof-done
    # QEMU searches for a substring. Match the executed ECHO's output line.
    if [ "$cpu" = qemu ]; then completion=$(printf '\n%s\r' "$completion"); fi
    media_run "$cpu" "build/factory/${cpu}_harness" \
        --keys-after COPYWILD-READY --keys "$(cat "$out/keys")" \
        --expect "$completion" --quit-after "$completion" --timeout-ms 30000 \
        --out "$d" --name run > "$d/stdout" 2> "$d/report" ||
        { cat "$d/report" >&2; exit 2; }
    session_report_ok "$d/report"
    tr -d '\r' < "$d/run.serial" > "$d/text"
    grep -qx copy-proof-done "$d/text"
    # The reference is COPY's redirected output; the blank line before each
    # prompt belongs to the console, not to COPY.
    awk '/^C:\\EXAMPLE>copy / { copying=1 }
         copying && length && !/^C:\\EXAMPLE>/ && $0 != "copy-proof-done" { print }' \
        "$d/text" > "$d/copy-output"
    media_readback "$cpu" "$d/report"
    sh dos/command/tests/copywild-per-file-check.sh "$ref" "$d" "$media_volume"
    echo "GREEN $cpu wildcard COPY: names, counts, all six destinations and prompt return"
done
