#!/bin/sh
# Drive the real InitechText chooser. mtools provides the inputs and readback.
set -eu
emulator=$1
scenario=$2
out=$(mktemp -d "$PWD/build/sf.XXXXXX")
markers=$out/markers
: > "$markers"
. factory/desktop-trace.sh

fail() { echo "FAIL Standard File $emulator $scenario: $* ($out)" >&2; exit 1; }
data=$out/data.img
cp build/image/data.img "$data"
app_entries=$(mdir -b -i "$data" ::APPS/)
printf 'parent original\r\n' > "$out/parent"
printf 'child original\r\n' > "$out/child"
printf 'edit' > "$out/edit"

add_files() {
    i=0
    while [ "$i" -lt "$1" ]; do
        mcopy -i "$data" "$out/child" "::$2F$i.TXT"
        i=$((i + 1))
    done
}
case $scenario in
    child)
        mmd -i "$data" ::BULK
        mcopy -i "$data" "$out/parent" ::MEMO.TXT
        mcopy -i "$data" "$out/child" ::BULK/MEMO.TXT
        add_files 32 BULK/
        ;;
    root) add_files 9 '' ;;
    hidden)
        mcopy -i "$data" "$out/parent" ::UNTITLED
        mattrib -i "$data" +h ::UNTITLED
        ;;
    *) fail 'unknown fixture' ;;
esac

down() {
    row=0
    while [ "$row" -lt "$1" ]; do
        inject 'kdown,w105'
        row=$((row + 1))
    done
}
edit_and_save() {
    inject 'kctrl-a,ke,kd,ki,kt,kctrl-s'
    await_marker 'ax=0x008b path='
}
done_mark='TENANT-EXIT rc=0 via=exit'
if [ "$scenario" = hidden ]; then done_mark='TENANT-SF-REPLY good=0'; fi
trace=$(
    open_volume
    inject "$open_apps"
    await_marker 'FINDER-OPEN-FOLDER name=APPS'
    launch_app TEXT.EXE
    case $scenario in
        child)
            inject kctrl-o
            await_marker 'TENANT-SF get up dir=/ n=26'
            down 24
            inject 'kret,w300'
            # The first visible row in BULK is MEMO.TXT. An incorrect
            # descent leaves the old scroll offset in place.
            row=0
            while [ "$row" -lt 25 ]; do
                inject 'kup,w105'
                row=$((row + 1))
            done
            inject kret
            await_marker 'TENANT-SF-REPLY good=1 path='
            edit_and_save
            ;;
        root)
            inject kctrl-o
            await_marker 'TENANT-SF get up dir=/ n=33'
            down 32
            inject kret
            await_marker 'TENANT-SF-REPLY good=1 path=F8.TXT'
            inject 'kctrl-n,ke,kd,ki,kt,kctrl-s'
            await_marker 'TENANT-SF put up dir=/ n=33 name=UNTITLED'
            inject kret
            await_marker 'new="UNTITLED" -> 0'
            ;;
        hidden)
            inject 'ke,kd,ki,kt,kctrl-s'
            await_marker 'TENANT-SF put up dir=/ n=24 name=UNTITLED'
            inject kret
            await_marker 'TENANT-SF replace UNTITLED'
            inject 'kesc,w500,kesc'
            ;;
    esac
    if [ "$scenario" != hidden ]; then inject kctrl-w; fi
)
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 DESKTOP_SERIAL="$out/$emulator.serial"
case $emulator in
    qemu)
        driver=build/factory/qemu_harness
        set -- --mouse "${trace%,}"
        ;;
    bochs)
        driver=build/factory/desktop-bochs
        set -- --keys "${trace%,}" --rtc-time0 699440400 --allow-reboot
        ;;
    *) fail 'unknown emulator' ;;
esac
"$driver" --disk build/image/boot.img --disk2 "$data" --keys-after FLAIR-LIVE-READY \
    "$@" --expect "$done_mark" --quit-after "$done_mark" --timeout-ms 65000 \
    --name "$emulator" --out "$out" > "$out/stdout" 2> "$out/report" ||
    fail "$(tail -n 3 "$DESKTOP_SERIAL")"

check_file() {
    mcopy -i "$data" "::$1" "$out/actual"
    cmp -s "$out/actual" "$out/$2" || fail "$1 differs from $2"
    rm "$out/actual"
}
case $scenario in
    child)
        check_file MEMO.TXT parent
        check_file BULK/MEMO.TXT edit
        ;;
    root)
        check_file F8.TXT child
        check_file UNTITLED edit
        ;;
    hidden) check_file UNTITLED parent ;;
esac
printf 'ok Standard File %s %s (%s)\n' "$emulator" "$scenario" "$out"
