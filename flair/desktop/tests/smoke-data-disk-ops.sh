#!/bin/sh
# Finder writes to the DATA disk (A:) read back with mtools, an independent
# FAT reader. Both emulators pin the clock at 1992-03-01 09:00
# (factory/emu/qemu_main.c rtc_base; desktop-bochs --rtc-time0 699440400),
# and DOS 3.30 MD on the same image stamps that date (audit-apps control
# qemu-R2d, `3-01-92 9:00a`).
#  - newfolder: New Folder on A: carries that date, as MD does
#    (initech-peo39).
#  - folder: a folder dragged from C: onto the A: disk is copied whole,
#    subfolders, files and an empty folder, byte for byte, with no stage
#    left behind (Apple Macintosh Manual, Finder; initech-gxrz9).
# Usage: [FINDER_DISK_OPS=scenario...] smoke-data-disk-ops.sh [qemu|bochs ...]
# (default: both scenarios on both emulators)
set -eu
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
out=${FINDER_DISK_OPS_OUT:-$(mktemp -d "$PWD/build/finder-disk-ops.XXXXXX")}
mkdir -p "$out"
fail() { echo "FAIL Finder data disk ops: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
for f in build/image/boot.img build/image/data.img; do
 [ -f "$f" ] || fail "missing $f (make image)"
done
# mdir's date for ENTRY in DIR of IMAGE: YYYY-MM-DD.
entry_date() {
 mdir -i "$1" "::$2" | awk -v n="$3" '$1==n && $2=="<DIR>" {print $3; exit}'
}
# (320,240) -> system disk (600,44) -> A: disk 64 lower (600,108); open it.
open_a='m100:-98,m100:-98,m80:0,m0:64,l1,l0,l1,l0'
# From (600,108) to (112,102), where exit_desktop's Special menu path starts.
park='m-100:-6,m-100:0,m-100:0,m-100:0,m-88:0'
journey() {
 trace=${trace%,}
 if [ "$emulator" = bochs ]; then
  driver=build/factory/desktop-bochs; set -- --keys "$trace" --rtc-time0 699440400
 else
  driver=build/factory/qemu_harness; set -- --mouse "$trace" --boot-rw
 fi
 export DESKTOP_SERIAL="$out/$name.serial"
 "$driver" --disk "$boot" --disk2 "$data" "$@" --keys-after SHELL-READY --timeout-ms 120000 \
  --expect FLAIR-EXIT-TO-DOS --quit-after FLAIR-EXIT-TO-DOS --name "$name" --out "$out" \
  > "$out/$name.stdout" 2> "$out/$name.report" || fail "$name journey"
 grep -F 'triple_fault=0' "$out/$name.report" >/dev/null || fail "$name CPU fault verdict"
 if [ "$emulator" = bochs ]; then
  boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/$name.report")
  [ -f "$boot" ] || fail "$name missing retained boot clone"
 fi
 while IFS= read -r marker; do
  grep -F "$marker" "$out/$name.serial" >/dev/null || fail "$name missing $marker"
 done < "$markers"
}
setup() {
 name=$emulator-$1
 boot=$out/$name-boot.img data=$out/$name-data.img
 cp build/image/boot.img "$boot"; cp build/image/data.img "$data"
 markers=$out/$name.markers; : > "$markers"
}
# The folder scenario's tree, seeded into C:\ZZZCOPY (smoke-volume-copy's
# opening path selects that folder by name).
tree=$out/ZZZTREE
rm -rf "$tree"; mkdir -p "$tree/SUB/DEEP"
printf 'Saving tables to disk.\r\n' > "$tree/ONE.TXT"
awk 'BEGIN { for (i = 0; i < 1200; i++) printf "%07d\r\n", i * 7919 }' > "$tree/SUB/TWO.DAT"
: > "$tree/SUB/EMPTY.TXT"

newfolder() {
 setup newfolder
 trace=$(
  printf '%s' 'kf,kl,ka,ki,kr,kret,WFLAIR-LIVE-READY,'
  inject "$open_a"; await_marker FINDER-OPEN-VOLUME
  inject kctrl-n; await_marker 'FINDER-NEW-FOLDER name=NEWFOLD'
  inject "$park"
  inject "$exit_desktop"; await_marker FINDER-EXIT-DOS-ALERT; inject kret
 )
 journey
 day=$(entry_date "$data" "" NEWFOLD)
 [ "$day" = 1992-03-01 ] || fail "$name NEWFOLD on A: is dated '$day', MD writes 1992-03-01"
 echo "ok Finder $name: New Folder on A: dated $day like MD"
}
folder() {
 setup folder
 mmd -i "$boot@@32256" ::ZZZCOPY
 mcopy -s -i "$boot@@32256" "$tree" ::ZZZCOPY/
 trace=$(
  printf '%s' 'kf,kl,ka,ki,kr,kret,WFLAIR-LIVE-READY,'
  open_volume
  inject 'kup,kz,kctrl-o'; await_marker 'FINDER-OPEN-FOLDER name=ZZZCOPY'
  # ZZZTREE, the folder's only item (110,102), onto the A: disk (600,108).
  move_by -490 58
  inject l1; move_by 490 6; inject l0
  await_marker 'FINDER-FILECOPY up bytes='
  await_marker 'FINDER-COPY name=ZZZTREE'
  inject "$park"
  inject "$exit_desktop"; await_marker FINDER-EXIT-DOS-ALERT; inject kret
 )
 journey
 rm -rf "$out/$name-got"; mkdir -p "$out/$name-got"
 mcopy -s -i "$data" ::ZZZTREE "$out/$name-got/" || fail "$name no ZZZTREE on A:"
 diff -r "$tree" "$out/$name-got/ZZZTREE" || fail "$name copied tree differs"
 mdir -i "$boot@@32256" ::ZZZCOPY/ZZZTREE/SUB/DEEP >/dev/null || fail "$name source tree changed"
 if mdir -b -a -s -i "$data" :: | grep -F 'FLCOPY.'; then fail "$name left a stage"; fi
 day=$(entry_date "$data" "" ZZZTREE)
 [ "$day" = 1992-03-01 ] || fail "$name copied folder dated '$day'"
 echo "ok Finder $name: folder copied to A: whole and byte for byte"
}
for emulator in ${*:-qemu bochs}; do
 for scenario in ${FINDER_DISK_OPS:-newfolder folder}; do "$scenario"; done
done
