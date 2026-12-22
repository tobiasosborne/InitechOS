#!/bin/sh
# InitechBase DOS smoke establishes the dot prompt and QUIT. Open the
# installed executable through Finder and check that its window survives.
set -eu
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
out=$(mktemp -d "$PWD/build/finder-exec.XXXXXX")
fail() { echo "FAIL Finder DOS launch: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
markers=/dev/null
base_command() {
    printf '%s\n' "$1" | awk '{
        for (i = 1; i <= length($0); i++) {
            c = substr($0, i, 1)
            printf "k%s,", c == " " ? "spc" : c == "\\" ? "backslash" : c == "." ? "dot" : c
        }
        printf "kret,"
    }'
}
for emulator in ${FINDER_DOS_EMULATORS:-qemu bochs}; do
    boot=$out/$emulator.img
    cp build/image/boot.img "$boot"
    trace=$(
        inject 'kf,kl,ka,ki,kr,kret'; await_marker FLAIR-LIVE-READY
        open_volume
        inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
        inject 'kup,ki,kn,ki,kt,kb,ka,ks,ke,kdot,ke,kx,ke'
        await_marker 'name=INITBASE.EXE count=1'
        inject kctrl-o
        await_marker 'FLAIR-TEXT name=INITBASE.EXE'
        inject 'kshift-slash,kspc,k3,k1,k4,k1,k5,kret'
        base_command 'copy file \apps\ledger.txt to \apps\zznew.txt'
        # More mouse motion than the desktop's 256-event ring holds, with
        # Shift down until after it: the release must survive (ut5oi).
        if [ "$emulator" = qemu ]; then
            inject Kshift:1; awk 'BEGIN {for (i = 0; i < 300; i++) printf "m%d:0,", i % 2 ? 1 : -1}'
            inject Kshift:0
        fi
        base_command 'quit'
        await_marker 'FLAIR-TEXT-EXIT rc=0'
        await_marker FLAIR-RESUME
        inject 'w1100,kz,w500,kctrl-w'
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
        fail "$emulator open, QUIT and return to the APPS window"
    # The dot prompt's line is painted, so serial has the answer and not the
    # typing. ZZNEW.TXT below shows that COPY FILE ran.
    tr -d '\r' < "$out/$emulator.serial" | grep -q '^31415[.]' ||
        fail "$emulator result of InitechBase command ? 31415"
    # Set 1 make code 2C and the letter: 7A is z, 5A would be Z.
    tr -d '\r' < "$out/$emulator.serial" | sed -n '/^FLAIR-RESUME$/,$p' > "$out/$emulator.resumed"
    grep -q '^FLAIR-EVT what=3 .*2C7A$' "$out/$emulator.resumed" ||
        fail "$emulator Finder key after the DOS program is not a plain z: $(grep -m1 'what=3' "$out/$emulator.resumed")"
    ! grep -q 'FLAIR-EVT-DROP' "$out/$emulator.serial" || fail "$emulator desktop event ring overflowed"
    if [ "$emulator" = bochs ]; then
        boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/$emulator.report")
        [ -f "$boot" ] || fail "$emulator missing retained boot clone"
    fi
    # Real dBASE COPY FILE pads to a 512-byte block (DML-11 capture).
    mtype -i "$boot@@32256" ::APPS/LEDGER.TXT > "$out/$emulator.source"
    dd if="$out/$emulator.source" of="$out/$emulator.ledger" bs=512 conv=sync status=none
    mtype -i "$boot@@32256" ::APPS/ZZNEW.TXT | cmp "$out/$emulator.ledger" - ||
        fail "$emulator COPY FILE readback"
    grep -Fx 'FINDER-WIN-SELECT win=1 name=ZZNEW.TXT count=1' "$out/$emulator.serial" >/dev/null ||
        fail "$emulator the still-open APPS window must find ZZNEW.TXT"
    grep -F 'triple_fault=0' "$out/$emulator.report" >/dev/null || fail "$emulator CPU fault"
    echo "ok Finder $emulator: native InitechBase command and new file in open APPS ($out)"
done
