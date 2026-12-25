#!/bin/sh
# A disk write error under FLAIR (initech-ypgcj). The DATA disk refuses
# every write (QEMU blkdebug, EIO) and the Finder copies a file onto it.
# Genuine DOS 3.30 names the failing drive and takes the answer from the
# keyboard (tests/fixtures/critical33/write-fail.txt line 2, here for A:);
# Fail returns the error to the program, which then reports it. The desktop
# must come back: the Finder's own alert, then Close Window from the keys.
# The DATA image must be unchanged. Red before: the prompt named drive C and
# ignored every key, so nothing after the prompt arrived. QEMU only: Bochs
# has no write-fault injection here.
#
# Then InitechText saves to C: with one write to the second FAT refused, and
# the answer is Abort. No program is there to end, so the save fails, the
# desktop stays, and the next save succeeds. Red before: the machine stopped
# at INT21-EXIT rc=35 with every open document.
set -eu
top=$(cd "$1" && pwd)
out=$2
cd "$top"
mkdir -p "$out"
out=$(cd "$out" && pwd)
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
emulator=qemu markers=$out/markers
: > "$markers"
fail() { echo "RED critical-desktop: $*"; exit 1; }
. factory/desktop-trace.sh

capture=kernel/tests/fixtures/critical33/write-fail.txt
message=$(sed -n '2{s/\r$//;s/drive C$/drive A/;p;}' "$capture")
[ "$message" = 'General Failure error writing drive A' ] || fail 'capture line 2 moved'
cp build/image/boot.img "$out/boot.img"
cp build/image/data.img "$out/data.img"
cp build/image/data.img "$out/data-before.img"
printf '[inject-error]\nevent = "write_aio"\nerrno = "5"\n' > "$out/blk.conf"

abort_save() {
    s=$out/save; mkdir -p "$s"; markers=$s/markers; : > "$markers"
    cp build/image/boot.img build/image/data.img "$s/"
    app_entries=$(mdir -b -i "$s/boot.img@@32256" ::APPS)
    # The first desktop writes its DESKTOP.DB; let it, without errors.
    first=$(start_flair)
    DESKTOP_SERIAL=$s/first.serial build/factory/qemu_harness --disk "$s/boot.img" \
        --disk2 "$s/data.img" --mouse "${first}w1500" --boot-rw --keys-after SHELL-READY \
        --timeout-ms 60000 --expect FLAIR-LIVE-READY --quit-after FLAIR-LIVE-READY \
        --name first --out "$s" > "$s/stdout" 2> "$s/first.report" || fail 'first desktop'
    fat2=$((63 + $(od -An -tu2 -j $((32256 + 14)) -N2 "$s/boot.img") + $(od -An -tu2 -j $((32256 + 22)) -N2 "$s/boot.img")))
    printf '[inject-error]\nevent = "write_aio"\nerrno = "5"\nsector = "%s"\nonce = "on"\n' "$fat2" > "$s/blk.conf"
    trace=$(
        start_flair
        open_volume
        inject "$open_apps"
        launch_app TEXT.EXE
        inject 'ka,kb,kc,kctrl-s'
        await_marker 'TENANT-SF put up'
        inject kret
        await_marker 'General Failure error writing drive C'
        inject w500,ka
        await_marker FLAIR-CRITICAL-RESUME
        # Dismiss the application's alert and save again.
        inject 'w1500,kret,w500,kctrl-s,w1000,kret'
        await_marker 'new="UNTITLED" -> 0'
        inject w500
    )
    DESKTOP_SERIAL=$s/run.serial build/factory/qemu_harness \
        --disk "blkdebug:$s/blk.conf:$s/boot.img" --disk2 "$s/data.img" --mouse "${trace%,}" \
        --boot-rw --keys-after SHELL-READY --timeout-ms 90000 --expect 'new="UNTITLED" -> 0' \
        --quit-after 'new="UNTITLED" -> 0' --name run --out "$s" \
        > "$s/stdout" 2> "$s/report" || fail "no save after Abort ($s/report)"
    dd if="$s/boot.img" of="$s/volume.img" bs=32256 skip=1 2>/dev/null
    python3 kernel/tests/disk/check_conservation.py "$s/volume.img" || fail 'the aborted save damaged C:'
    [ "$(mtype -i "$s/volume.img" ::UNTITLED)" = abc ] || fail 'the second save is not whole'
    echo 'ok critical-desktop: Abort in an application fails its save; the desktop and the next save go on'
}
( abort_save ) & save=$!

trace=$(
    start_flair
    open_volume
    # From the INITECH icon (600,44) to the third icon of the C: window,
    # dragged onto the DATA icon (600,108).
    move_by -512 91
    inject l1; move_by 512 -27; inject l0
    await_marker "$message"
    inject w500; capture prompt
    inject kf
    await_marker 'FINDER-ALERT reason='
    capture alert
    inject kret
    inject kctrl-w
)
trace=${trace%,}
export DESKTOP_SERIAL="$out/run.serial"
build/factory/qemu_harness --disk "$out/boot.img" \
    --disk2 "blkdebug:$out/blk.conf:$out/data.img" --mouse "$trace" --boot-rw \
    --keys-after SHELL-READY --timeout-ms 90000 --expect 'FINDER-CLOSE-WINDOW win=0' \
    --quit-after 'FINDER-CLOSE-WINDOW win=0' --name run --out "$out" \
    > "$out/stdout" 2> "$out/report" || fail "desktop did not come back ($out/report)"
grep -F 'triple_fault=0' "$out/report" >/dev/null || fail 'CPU fault'
sort "$markers" | uniq -c | while read -r count marker; do
    seen=$(grep -Fc "$marker" "$out/run.serial" || :)
    [ "$seen" -ge "$count" ] || fail "missing $marker"
done
cmp "$out/data-before.img" "$out/data.img" || fail 'DATA changed under a refused write'
echo 'ok critical-desktop: Abort, Retry, Fail? names A:, takes F, the Finder reports it, the desktop takes keys'
wait "$save" || fail 'Abort in an application'
