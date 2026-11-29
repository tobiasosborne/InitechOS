#!/bin/sh
# InitechBase DOS smoke establishes the dot prompt and QUIT. Open the
# installed executable through Finder and check that its window survives.
set -eu
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
out=$(mktemp -d "$PWD/build/finder-exec.XXXXXX")
fail() { echo "FAIL Finder DOS launch: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
markers=/dev/null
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
        inject 'kq,ku,ki,kt,kret'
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
        fail "$emulator open, QUIT and return to the APPS window"
    tr -d '\r' < "$out/$emulator.serial" | grep -q '^31415[.] quit' ||
        fail "$emulator result of InitechBase command ? 31415"
    grep -F 'triple_fault=0' "$out/$emulator.report" >/dev/null || fail "$emulator CPU fault"
    echo "ok Finder $emulator: native InitechBase command and return to APPS ($out)"
done
