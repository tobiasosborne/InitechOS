#!/bin/sh
# DIR on the installed C:, against genuine DOS 3.30 on the same disk
# (dos/command/tests/dos33/reference/dir-release-stamp; initech-qypj7, ipg18).
# DIR C:\SAMPLES > C:\DIRS.TXT must be the captured file byte for byte but
# for the free-byte count, which follows the disk's contents. On QEMU,
# DIR C:\ /P must pause after 23 entries with "Strike a key when ready . . ."
# (the capture's PAUSE.TXT) and go on after Return.
#   sh dos/tests/runtime/dir-genuine.sh ROOT OUT
set -eu
root=$(realpath "${1:?root}") out=${2:?output}
cd "$root"
mkdir -p "$out"; out=$(realpath "$out")
ref=$root/dos/command/tests/dos33/reference/dir-release-stamp
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C TZ=UTC
fail() { echo "FAIL DIR genuine: $*" >&2; exit 1; }
free() { sed 's/[0-9][0-9]* bytes free/<free> bytes free/' "$1"; }
printf '@ECHO OFF\r\nDIR C:\\SAMPLES > C:\\DIRS.TXT\r\nECHO DIR-REDIRECTED\r\n' > "$out/AUTOEXEC.BAT"
printf 'DIR C:\\ /P\r\nECHO DIR-GENUINE-DONE\r\n' >> "$out/AUTOEXEC.BAT"
for cpu in qemu bochs; do
    d=$out/$cpu; mkdir -p "$d"
    cp build/image/boot.img "$d/boot.img"
    if [ "$cpu" = bochs ]; then
        # No key reaches a Bochs batch here: list C:\ without /P.
        sed 's|DIR C:\\ /P|DIR C:\\ /W|' "$out/AUTOEXEC.BAT" > "$d/AUTOEXEC.BAT"
    else cp "$out/AUTOEXEC.BAT" "$d/AUTOEXEC.BAT"; fi
    mcopy -o -i "$d/boot.img@@32256" "$d/AUTOEXEC.BAT" ::AUTOEXEC.BAT
    set -- --disk "$d/boot.img"
    if [ "$cpu" = qemu ]; then set -- "$@" --boot-rw --keys ret --keys-after 'Strike a key when ready'; fi
    "build/factory/${cpu}_harness" "$@" --out "$d" --name dir --expect DIR-GENUINE-DONE \
        --quit-after DIR-GENUINE-DONE --timeout-ms 60000 > "$d/stdout" 2> "$d/report" ||
        fail "$cpu session ($d/report)"
    disk=$d/boot.img
    if [ "$cpu" = bochs ]; then disk=$(sed -n 's/^\[bochs\] private_boot=//p' "$d/report"); fi
    mcopy -o -i "$disk@@32256" ::DIRS.TXT "$d/DIRS.TXT" || fail "$cpu no C:\\DIRS.TXT"
    free "$ref/DIRS.TXT" > "$d/expected"; free "$d/DIRS.TXT" > "$d/actual"
    cmp "$d/expected" "$d/actual" || fail "$cpu DIR C:\\SAMPLES differs from genuine DOS 3.30 ($d)"
    if [ "$cpu" = qemu ]; then
        tr -d '\r' < "$d/dir.serial" | sed -n '/^DIR-REDIRECTED$/,/Strike a key when ready/p' > "$d/page"
        entries=$(grep -cE '^[^ ].{12}(<DIR>| *[0-9]+ )' "$d/page" || :)
        [ "$entries" = 23 ] || fail "qemu DIR /P paused after $entries entries; genuine DOS 3.30 after 23"
        grep -Fq 'Strike a key when ready . . .' "$d/page" || fail 'qemu DIR /P pause text'
        grep -Fxq 'Strike a key when ready . . .' "$ref/PAUSE.TXT" ||
            sed 's/ *$//' "$ref/PAUSE.TXT" | grep -Fxq 'Strike a key when ready . . .' || fail 'reference pause line'
    fi
    echo "GREEN DIR $cpu: C:\\SAMPLES as genuine DOS 3.30 lists it on the same disk"
done
