#!/bin/sh
# The installed-pair audit reproduced a relative USE editing the root decoy.
# Drive the real program through Finder and grade both DBFs with mtools.
set -eu
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
out=$(mktemp -d "$PWD/build/finder-dos.XXXXXX")
fail() { echo "FAIL Finder DOS programs: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
markers=/dev/null

type_line() {
    printf '%s\n' "$1" | awk '{
        for (i = 1; i <= length($0); i++) {
            c = substr($0, i, 1)
            printf "k%s,", c == " " ? "spc" : c
        }
        printf "kret,"
    }'
}

for emulator in ${FINDER_DOS_EMULATORS:-qemu bochs}; do
    boot=$out/$emulator.img
    cp build/image/boot.img "$boot"
    mcopy -o -i "$boot@@32256" ::SAMPLES/PARTS.DBF "$out/parts.dbf"
    mcopy -i "$boot@@32256" "$out/parts.dbf" ::CHK7.DBF
    mcopy -i "$boot@@32256" "$out/parts.dbf" ::APPS/CHK7.DBF
    trace=$(
        start_flair
        open_volume
        inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
        inject 'kup,ki,kn,ki,kt,kb,ka,ks,ke,kdot,ke,kx,ke'
        await_marker 'name=INITBASE.EXE count=1'
        inject kctrl-o
        await_marker 'FLAIR-TEXT name=INITBASE.EXE'
        type_line 'use chk7'
        type_line 'append blank'
        type_line 'replace qty with 777'
        type_line 'quit'
        await_marker 'FLAIR-TEXT-EXIT rc=0'
        await_marker FLAIR-RESUME
        inject kctrl-w
    )
    export DESKTOP_SERIAL="$out/$emulator.serial"
    if [ "$emulator" = bochs ]; then
        driver=build/factory/desktop-bochs
        set -- --keys "${trace%,}" --rtc-time0 699440400
    else
        driver=build/factory/qemu_harness
        set -- --mouse "${trace%,}" --boot-rw
    fi
    "$driver" --disk "$boot" "$@" --keys-after SHELL-READY --timeout-ms 40000 \
        --expect 'FINDER-CLOSE-WINDOW win=1' --quit-after 'FINDER-CLOSE-WINDOW win=1' \
        --name "$emulator" --out "$out" > "$out/$emulator.stdout" 2> "$out/$emulator.report" ||
        fail "$emulator open, QUIT and return to Finder"
    grep -F 'triple_fault=0' "$out/$emulator.report" >/dev/null || fail "$emulator CPU fault"
    if [ "$emulator" = bochs ]; then
        boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/$emulator.report")
        [ -f "$boot" ] || fail "$emulator missing retained boot clone"
    fi
    mcopy -o -i "$boot@@32256" ::CHK7.DBF "$out/$emulator-root.dbf"
    mcopy -o -i "$boot@@32256" ::APPS/CHK7.DBF "$out/$emulator-apps.dbf"
    cmp "$out/parts.dbf" "$out/$emulator-root.dbf" || fail "$emulator root decoy changed"
    set -- $(od -An -tu1 -j4 -N4 "$out/$emulator-apps.dbf")
    [ "$*" = "5 0 0 0" ] || fail "$emulator APPS table must have five records"
    set -- $(od -An -tu1 -j8 -N4 "$out/$emulator-apps.dbf")
    # dBASE III header length, record length, then deletion flag and CODE C3.
    qty_offset=$(($1 + 256 * $2 + 4 * ($3 + 256 * $4) + 4))
    qty=$(dd if="$out/$emulator-apps.dbf" bs=1 skip="$qty_offset" count=5 status=none)
    [ "$qty" = '  777' ] || fail "$emulator APPEND/REPLACE result"
    echo "ok Finder $emulator: InitechBase edits only the table beside its program ($out)"
done
