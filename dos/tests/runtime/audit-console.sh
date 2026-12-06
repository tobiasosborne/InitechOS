#!/bin/sh
set -eu
root=${1:?root} boot=${2:?boot} out=${3:?output}
cd "$root"
mkdir -p "$out"
out=$(realpath "$out")
. factory/image/test-media.sh
. dos/tests/runtime/session-media.sh
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C TZ=UTC
ref=$root/dos/command/tests/dos33/reference
sed 's/$/\r/' "$ref/batch-echo/commands.txt" > "$out/ECHOTST.BAT"
printf '@echo off\r\necho AUDIT-CONSOLE-READY\r\n' > "$out/AUTOEXEC.BAT"
cc -std=c11 -O2 -Wall -Wextra -Werror dos/tests/runtime/interact-keys.c -o "$out/keys-tool"
# Only a short line is typed ahead while ECHOTST runs: a longer one can
# overrun the keyboard buffer while the batch is still scrolling.
printf '@echo off\r\ndir catalog\\*.txt >list.doc\r\necho audit-console-done\r\n' > "$out/AFTER.BAT"
printf '%s\n' 'echotst operand' 'after' |
    "$out/keys-tool" > "$out/keys"
row_endings() {
    awk '$2=="TXT" || $2=="File(s)" {
        printf "%s %s\n", $1, substr($0,length($0),1)=="\r" ? "CRLF" : "LF"
    }' "$1"
}
for cpu in ${DOS_AUDIT_CONSOLE_EMULATORS:-qemu bochs}; do
    d=$(mktemp -d "$out/$cpu.XXXXXX")
    media_prepare with-data "$d" "$(dirname "$boot")" "$boot"
    mcopy -o -i "$media_work" "$out/ECHOTST.BAT" "$out/AFTER.BAT" "$out/AUTOEXEC.BAT" ::
    mmd -i "$media_work" ::CATALOG
    for name in ONE TWO THREE; do
        printf '%s\r\n' "$name" > "$d/$name.TXT"
        mcopy -i "$media_work" "$d/$name.TXT" ::CATALOG/
    done
    media_run "$cpu" "build/factory/${cpu}_harness" \
        --keys-after AUDIT-CONSOLE-READY --keys "$(cat "$out/keys")" \
        --expect audit-console-done --quit-after audit-console-done --timeout-ms 30000 \
        --out "$d" --name run > "$d/stdout" 2> "$d/report" ||
        { cat "$d/report" >&2; exit 2; }
    session_report_ok "$d/report"
    media_readback "$cpu" "$d/report"
    failed=0
    sh dos/command/tests/batch-echo-check.sh "$ref/batch-echo/ECHO.OUT" "$d/run.serial" "$d" || failed=1
    ! mdir -i "$media_volume" ::NEVER.OUT >/dev/null 2>&1 || failed=1
    mtype -i "$media_volume" ::FOR.OUT > "$d/FOR.OUT"
    cmp "$ref/batch-echo/FOR.OUT" "$d/FOR.OUT" || failed=1
    mtype -i "$media_volume" ::LIST.DOC > "$d/LIST.DOC"
    row_endings "$ref/dir-redirection/LIST.DOC" > "$d/dir.expected"
    row_endings "$d/LIST.DOC" > "$d/dir.actual"
    diff -u "$d/dir.expected" "$d/dir.actual" || failed=1
    [ "$failed" -eq 0 ]
    echo "GREEN $cpu audit console: batch ECHO and redirected DIR agree with DOS 3.30"
done
