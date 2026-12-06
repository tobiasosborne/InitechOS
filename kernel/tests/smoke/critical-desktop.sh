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
