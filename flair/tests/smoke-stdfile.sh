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
boot=$out/system.img
cp build/image/boot.img "$boot"
volume=$boot@@32256
app_entries=$(mdir -b -i "$volume" ::APPS/)
printf 'parent original\r\n' > "$out/parent"
printf 'child original\r\n' > "$out/child"
printf 'edit' > "$out/edit"

add_files() {
    i=0
    while [ "$i" -lt "$1" ]; do
        mcopy -i "$volume" "$out/child" "::$2F$i.TXT"
        i=$((i + 1))
    done
}
case $scenario in
    child)
        mmd -i "$volume" ::BULK
        mcopy -i "$volume" "$out/parent" ::MEMO.TXT
        mcopy -i "$volume" "$out/child" ::BULK/MEMO.TXT
        add_files 32 BULK/
        ;;
    root) add_files 9 '' ;;
    hidden)
        mcopy -i "$volume" "$out/parent" ::UNTITLED
        mattrib -i "$volume" +h ::UNTITLED
        ;;
    scroll) mcopy -i "$volume" "$out/child" ::LAST.TXT ;;
    deep)
        deep_dir=
        for folder in AAAAAAAA BBBBBBBB CCCCCCCC DDDDDDDD EEEEEEEE FFFFFFFF GGGGGGGG HHHHHHHH IIIIIIII; do
            deep_dir=${deep_dir:+$deep_dir/}$folder.DIR
            mmd -i "$volume" "::$deep_dir"
        done
        # The old reply named this sibling, which also has the same file.
        alias_dir=${deep_dir%IR}
        mmd -i "$volume" "::$alias_dir"
        mcopy -i "$volume" "$out/parent" "::$alias_dir/1234567.TXT"
        mcopy -i "$volume" "$out/child" "::$deep_dir/1234567.TXT"
        mcopy -i "$volume" "$out/child" "::$deep_dir/123456.TXT"
        exact_path=$(printf '%s/123456.TXT' "$deep_dir" | tr / '\\')
        ;;
    editname|savename|double|saveas) ;;
    *) fail 'unknown fixture' ;;
esac

down() {
    row=0
    while [ "$row" -lt "$1" ]; do
        inject 'kdown,w105'
        row=$((row + 1))
    done
}
# Two clicks on one row, each press and release 40 ms apart: well inside
# the Mouse control panel's 20-tick double-click interval.
double_click() { inject 'l1,l0,l1,l0'; }
edit_and_save() {
    inject 'kctrl-a,ke,kd,ki,kt,kctrl-s'
    await_marker 'ax=0x008b path='
}
done_mark='TENANT-EXIT rc=0 via=exit'
data=
case $scenario in
    hidden) done_mark='TENANT-SF-REPLY good=0' ;;
    double) done_mark='TENANT-SF-REPLY good=1 path=APPS\123.EXE' ;;
    saveas) done_mark='TENANT-SF-REPLY good=1 path=A:\UNTITLED' ;;
esac
if [ "$scenario" = saveas ]; then
    data=$out/data.img
    cp build/image/data.img "$data"
fi
trace=$(
    start_flair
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
        scroll)
            inject kctrl-o
            await_marker 'TENANT-SF get up dir=/ n=25'
            # Drag from the initial thumb to the bottom of the track.
            move_by 278 121
            inject 'l1,w250'
            move_by 0 97
            inject 'l0,w250'
            # Open the last visible row.
            move_by -148 -3
            inject 'l1,l0,kret'
            await_marker 'TENANT-SF-REPLY good=1 path='
            inject w500
            ;;
        deep)
            inject kctrl-o
            await_marker 'TENANT-SF get up dir=/ n=25'
            down 24
            for folder in 1 2 3 4 5 6 7 8 9; do inject 'kret,w175'; done
            inject kret
            await_marker 'TENANT-SF path too long'
            inject 'kret,w250,kdown,kret'
            await_marker "TENANT-SF-REPLY good=1 path=$exact_path"
            ;;
        editname)
            inject 'ke,kd,ki,kt,kctrl-s'
            await_marker 'TENANT-SF put up'
            capture name-selected
            inject 'kw,kdot,kt,kx,kt,kret'
            await_marker 'new="W.TXT" -> 0'
            inject 'kctrl-n,ke,kd,ki,kt,kctrl-s'
            await_marker 'TENANT-SF put up'
            inject 'kend,kctrl-a,ka,kb,kc,kdot,kt,kx,kt'
            inject 'khome,kdelete,ka,kshift-right,kz,kend,kshift-left,kg,kret'
            await_marker 'new="AZC.TXG" -> 0'
            ;;
        double)
            # A double-click opens the row it hits (Macintosh System 7
            # Standard File). Row 1 at the top of C: is APPS (mdir order,
            # IO.SYS and INITDOS.SYS hidden); APPS's row 0 is 123.EXE.
            inject kctrl-o
            await_marker 'TENANT-SF get up dir=/ n=24'
            move_by 110 124
            double_click
            move_by 0 -18
            double_click
            await_marker 'TENANT-SF-REPLY good=1 path=APPS\123.EXE'
            ;;
        saveas)
            # Save As, Desktop (INITECH, DATA), double-click DATA, Save:
            # the path of initech-ttywe, which saves on A:.
            inject 'ke,kd,ki,kt,kctrl-s'
            await_marker 'TENANT-SF put up'
            move_by 350 109
            inject 'l1,l0'
            await_marker 'TENANT-SF desktop dir=Desktop n=2'
            move_by -240 -13
            double_click
            await_marker 'TENANT-SF volume dir=A:/ n=2'
            inject kret
            await_marker 'TENANT-SF-REPLY good=1 path=A:\UNTITLED'
            ;;
        savename)
            inject 'ke,kd,ki,kt,kctrl-s'
            await_marker 'TENANT-SF put up'
            inject 'ka,kp,kp,ks,kret'
            await_marker 'TENANT-SF name conflict APPS'
            inject 'kret,w250,kctrl-a,ka,kp,kp,ks,kbackslash,kx,kdot,kt,kx,kt,kret'
            await_marker 'TENANT-SF badname APPS\X.TXT'
            inject 'kret,w250,kctrl-a,kf,ki,kx,ke,kd,kdot,kt,kx,kt,kret'
            await_marker 'new="FIXED.TXT" -> 0'
            ;;
    esac
    case $scenario in child|root|scroll|deep|editname|savename) inject kctrl-w ;; esac
)
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 DESKTOP_SERIAL="$out/$emulator.serial"
case $emulator in
    qemu)
        driver=build/factory/qemu_harness
        set -- --mouse "${trace%,}" --boot-rw ${data:+--disk2 "$data"}
        ;;
    bochs)
        driver=build/factory/desktop-bochs
        set -- --keys "${trace%,}" --rtc-time0 699440400 --allow-reboot \
            ${data:+--disk2 "$data"}
        ;;
    *) fail 'unknown emulator' ;;
esac
"$driver" --disk "$boot" --keys-after SHELL-READY \
    "$@" --expect "$done_mark" --quit-after "$done_mark" --timeout-ms 65000 \
    --name "$emulator" --out "$out" > "$out/stdout" 2> "$out/report" ||
    fail "$(tail -n 3 "$DESKTOP_SERIAL")"
if [ "$emulator" = bochs ]; then
    boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/report")
    [ -f "$boot" ] || fail 'Bochs did not retain its boot disk'
    volume=$boot@@32256
fi

check_file() {
    mcopy -i "$volume" "::$1" "$out/actual"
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
    scroll)
        last=$(mdir -b -i "$volume" ::/ | tail -n 1)
        grep -Fxq "TENANT-SF-REPLY good=1 path=${last#::/}" "$DESKTOP_SERIAL" ||
            fail "drag did not reach ${last#::/}"
        ;;
    deep)
        replies=$(grep -c 'TENANT-SF-REPLY good=' "$DESKTOP_SERIAL")
        [ "$replies" -eq 1 ] || fail 'the overlong selection produced a reply'
        check_file "$alias_dir/1234567.TXT" parent
        check_file "$deep_dir/123456.TXT" child
        ;;
    editname)
        check_file W.TXT edit
        check_file AZC.TXG edit
        ;;
    savename)
        check_file FIXED.TXT edit
        [ "$(mdir -b -i "$volume" ::APPS/)" = "$app_entries" ] ||
            fail 'the refused names changed the APPS folder'
        ;;
esac
printf 'ok Standard File %s %s (%s)\n' "$emulator" "$scenario" "$out"
