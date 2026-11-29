#!/bin/sh
# Plan step 12. Real Finder drags in both directions, with unlike
# predecessors, then the real Calc save with the seeded A: window open.
set -eu
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
out=${FINDER_VOLUME_COPY_OUT:-$(mktemp -d "$PWD/build/finder-copy.XXXXXX")}
mkdir -p "$out"
fail() { echo "FAIL Finder volume copy: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh

for v in c a; do
 printf 'Source from %s\r\n' "$v" > "$out/$v-source.txt"
 printf 'Previous bytes on %s\r\n' "$v" > "$out/$v-previous.txt"
done

run() {
 if [ "$emulator" = bochs ]; then
  driver=build/factory/desktop-bochs
  set -- --keys "$trace" --rtc-time0 699440400
 else
  driver=build/factory/qemu_harness
  set -- --mouse "$trace" --boot-rw
 fi
 export DESKTOP_SERIAL="$out/$name.serial"
 "$driver" --disk "$boot" --disk2 "$data" "$@" --keys-after SHELL-READY --timeout-ms 90000 \
  --expect FLAIR-EXIT-TO-DOS --quit-after FLAIR-EXIT-TO-DOS --name "$name" --out "$out" \
  > "$out/$name.stdout" 2> "$out/$name.report" || fail "$name journey"
 grep -F 'triple_fault=0' "$out/$name.report" >/dev/null || fail "$name CPU fault verdict"
 sort "$markers" | uniq -c | while read -r count marker; do
  seen=$(grep -Fc "$marker" "$out/$name.serial" || :)
  [ "$seen" -ge "$count" ] || fail "$name missing $marker ($seen/$count)"
 done
 if [ "$emulator" = bochs ]; then
  boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/$name.report")
  [ -f "$boot" ] || fail "$name missing retained boot clone"
 fi
}
read_back() {
 mcopy -o -i "$1" "::$2" "$out/readback" || fail "$name missing $2"
 cmp "$3" "$out/readback" || fail "$name wrong bytes in $2"
}
seed() {
 mmd -i "$1" ::ZZZCOPY
 mcopy -i "$1" "$out/$2-source.txt" ::ZZZCOPY/SAME.TXT
 mcopy -i "$1" "$out/$2-previous.txt" ::SAME.TXT
}
enter_flair() {
 inject 'kf,kl,ka,ki,kr,kret'
 await_marker FLAIR-LIVE-READY
}
finish_copy() {
 await_marker 'FINDER-ALERT reason=replace'
 inject kret
 await_marker 'FINDER-FILECOPY up bytes='
 if [ "$mode" = cancel ]; then
  inject kesc; await_marker 'FINDER-FILECOPY-DONE rc=-4'
 else
  await_marker 'FINDER-COPY name=SAME.TXT'
 fi
}
open_folder() {
 inject 'kup,kz,kctrl-o'
 await_marker 'FINDER-OPEN-FOLDER name=ZZZCOPY'
}
exit_flair() {
 inject "$exit_desktop"; await_marker FINDER-EXIT-DOS-ALERT; inject kret
}

for emulator in qemu bochs; do
 for mode in cancel copy; do
  name=$emulator-$mode; markers=$out/$name.markers; : > "$markers"
  boot=$out/$name-boot.img; data=$out/$name-data.img
  cp build/image/boot.img "$boot"; cp build/image/data.img "$data"
  seed "$boot@@32256" c; seed "$data" a
  trace=$(
   enter_flair
   open_volume; open_folder
   # Slot 1 first document center (110,102) to A: (600,108).
   move_by -490 58
   inject l1; move_by 490 6; inject l0
   finish_copy
   inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win=1'
   inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win=0'
   inject 'l1,l0,kctrl-o'; await_marker 'drive=A'
   open_folder
   move_by -490 -6
   inject l1; move_by 490 -58; inject l0
   finish_copy
   move_by -488 58
   exit_flair
  )
  trace=${trace%,}
  run
  read_back "$boot@@32256" ZZZCOPY/SAME.TXT "$out/c-source.txt"
  read_back "$data" ZZZCOPY/SAME.TXT "$out/a-source.txt"
  if [ "$mode" = cancel ]; then
   read_back "$boot@@32256" SAME.TXT "$out/c-previous.txt"
   read_back "$data" SAME.TXT "$out/a-previous.txt"
  else
   read_back "$boot@@32256" SAME.TXT "$out/a-source.txt"
   read_back "$data" SAME.TXT "$out/c-source.txt"
  fi
  if { mdir -b -a -i "$boot@@32256" ::; mdir -b -a -i "$data" ::; } | grep -F 'FLCOPY.'; then
   fail "$name left a stage"
  fi
  echo "ok Finder $name: both directions preserve the source and read back correctly"
 done

 name=$emulator-frame; markers=$out/$name.markers; : > "$markers"
 boot=$out/$name-boot.img; data=$out/$name-data.img
 cp build/image/boot.img "$boot"; cp build/image/data.img "$data"
 read_back "$data" DESKTOP.DB flair/desktop/data/DESKTOP.DB
 cp "$data" "$out/$name-before.img"
 app_entries=$(mdir -b -i "$boot@@32256" ::APPS)
 trace=$(
  enter_flair
  move_by 280 -132
  inject 'l1,l0,kctrl-o'; await_marker 'drive=A'
  # Take the title bar without moving it. The real drag tracker reports
  # its frame, and A: retains its exact original Desktop DB bytes.
  move_by -400 14
  inject 'l1,l0'; await_marker 'FLAIR-DRAG win 0'
  expect_marker 'FLAIR-DRAG win 0 (46,115)->(46,115)'
  move_by 400 -78
  inject 'l1,l0,l1,l0'; await_marker 'FINDER-OPEN-VOLUME win=1'
  inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
  inject m22:20
  launch_app CALC.EXE
  # APPS has an exposed title strip above Calc's ledger. Activate Finder,
  # close APPS and C:, then activate the ledger below the A: window.
  move_by -12 -14
  inject 'l1,l0'; await_marker 'FLAIR-DISPATCH app=FINDER'
  inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win=2'
  inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win=1'
  move_by 400 267
  inject 'l1,l0'; await_marker 'FLAIR-DISPATCH app=CALC'
  move_by -130 -135
  inject 'k7,k3,kret,kctrl-q,w1000,kret'
  await_marker 'TENANT-FILECOPY-MID v='; capture "$name-copy"
  await_marker 'TENANT-FILECOPY-DONE rc='
  await_marker 'TENANT-EXIT rc=0 via=exit'
  inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win=0'
  move_by 230 -112
  inject 'l1,l0,kctrl-o'; await_marker 'drive=A'
  move_by -400 14
  inject 'l1,l0'; await_marker 'FLAIR-DRAG win 0'
  expect_marker 'FLAIR-DRAG win 0 (46,115)->(46,115)'
  move_by -88 -20
  exit_flair
 )
 trace=${trace%,}
 run
 awk '{ print } index($0,"ROWS\t")==1 { printf "1\t(G) 73\r\n" }' \
  apps/initechcalc/data/LEDGER.TXT > "$out/tables.expected"
 read_back "$boot@@32256" APPS/TABLES.TXT "$out/tables.expected"
 cmp "$data" "$out/$name-before.img" || fail "$name changed the frame data disk"
 echo "ok Finder $name: seeded A: window, real Calc save to C:, A: bytes preserved"
done
