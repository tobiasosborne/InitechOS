#!/bin/sh
# GOLDEN-MASTER item 3, "The frame, alive": the frame scene smoke. One journey
# on the shipped image, from outside: ordinary keys and mouse, serial markers,
# screens and the disk read back. Drive A is opened, InitechCalc's ledger and
# chart are put in front of it, a menu is pulled down, the chart is dragged,
# the tables are saved through FILE COPY, a second save over them is cancelled,
# and InitechPaint comes to the front.
#   sh factory/smoke-frame.sh [OUT]          FRAME_EMULATORS="qemu bochs"
#   FRAME_BOOT=disk boots another C: disk, to see the smoke red.
# The places are goldens/frame's (geometry.tsv, colours.tsv, transcription.tsv:
# the still, transcribed by hand), through InitechCalc's tests/frame-pixels.sh;
# everything else compares one booted screen with another
# (apps/initechcalc/tests/frame-scene.c). QEMU runs all of it. Bochs runs the
# arrangement and the first save, on its own lossless snapshots (step S).
# Not repeated here: what InitechCalc writes and refuses (its own smoke), every
# way of cancelling (flair/tests/smoke-filecopy.sh) and every Photoshop title
# (flair/tests/smoke-empty-menu.sh); that last one's reader is called for one.
set -eu
cd "$(dirname "$0")/.."
root=$PWD
mkdir -p build/smoke-frame
out=${1:-$(mktemp -d "$root/build/smoke-frame/run.XXXXXX")}
mkdir -p "$out"; out=$(cd "$out" && pwd)
echo "Frame scene evidence: $out"
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
fail() { echo "FAIL frame scene: $*" >&2; exit 1; }
. factory/desktop-trace.sh
host=$out
# Built here, not in build/apps: the desktop leg builds there at the same time.
for tool in pixels scene; do
 ${HOSTCC:-cc} -std=c11 -O1 -Wall -Wextra -Werror "apps/initechcalc/tests/frame-$tool.c" -o "$out/frame_$tool" -lm
done
[ -x build/factory/desktop-bochs ] || make -s -f factory/desktop-tools.mk desktop-bochs > /dev/null
${HOSTCC:-cc} -std=c11 -O1 -Wall -Wextra -Werror -Iflair/tests/goldens flair/tests/menu_empty_pixels.c -o "$out/menu-pixels"
app_entries=$(mdir -b -i build/image/boot.img@@32256 ::APPS/)
ledger=apps/initechcalc/data/LEDGER.TXT
box() { awk -F'\t' -v id="$1" '$1==id { print $11, $12, $13, $14 }' goldens/frame/geometry.tsv; }
drivea=$(box DRIVEA) chart=$(box CHARTWIN)
# The hourglass's middle: the busy cursor's hotspot is its waist.
glass=$(box COPYHOURGLASS | awk '{ printf "%d %d", ($1+$3)/2, ($2+$4)/2 }')
# The last Photoshop title stands where it does only behind the other seven.
last_title=$("$out/menu-pixels" positions | tail -n 1)
[ -n "$drivea" ] && [ -n "$chart" ] && [ -n "$glass" ] && [ -n "$last_title" ] || fail 'reference package incomplete'
drag_x=-60 drag_y=40

# Go to a place; the pointer starts at (320,240).
at_x=320 at_y=240
go() { move_by "$(($1-at_x))" "$(($2-at_y))"; at_x=$1 at_y=$2; }
click() { inject 'l1,l0'; }
shot() { if [ "$emulator" = bochs ]; then inject "S$1"; else capture "$1"; fi; }
open_programs() { # the INITECH disk, then APPS; open_apps parks the pointer
 go 600 44; click; await_marker 'FINDER-ICON-SELECT name=INITECH'
 inject kctrl-o; await_marker 'FINDER-OPEN-VOLUME win='
 inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
 at_x=90 at_y=82
}
arrange() {
 start_flair
 go 600 108; click; await_marker 'FINDER-ICON-SELECT name=DATA'
 inject kctrl-o; await_marker FINDER-OPEN-VOLUME
 inject w800; shot drivea
 open_programs
 launch_app CALC.EXE
 # The Finder's two windows are closed again and InitechCalc comes forward.
 inject w1500; go 112 102; click; await_marker 'FLAIR-DISPATCH app=FINDER'
 inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win='
 inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win='
 go 470 83; click; await_marker 'FLAIR-DISPATCH app=CALC'
 inject w1500; shot arranged
}
save() { # FILE COPY, with the pointer where the still has the hourglass
 # shellcheck disable=SC2086
 go $glass; inject w500; shot before
 inject kctrl-s; await_marker 'TENANT-FILECOPY-MID v='
 shot copy
 if [ "$emulator" = qemu ]; then for k in 1 2 3 4 5 6; do inject w60; capture "glass-$k"; done; fi
 await_marker 'TENANT-FILECOPY-DONE rc='
 await_marker 'TENANT-EVT what=145' # InitechCalc hears of it: the box is gone
 inject w1500; shot after
}
play() {
 go 52 10; inject w300; capture menu-idle
 inject l1; await_marker 'FLAIR-MENU-DROP menu='; inject w200; capture menu-held
 inject l0; await_marker 'FLAIR-MENU menu='; inject w300; capture menu-released
 go 470 83; inject w300; capture drag-idle
 inject l1; move_by "$drag_x" "$drag_y"; inject l0,w1500; capture dragged
 inject l1; move_by "$((-drag_x))" "$((-drag_y))"; inject l0,w1500; capture drag-back
}
cancel_second() { # other bytes than the first save's, cancelled half way
 inject 'k7,k3,kret,kctrl-s'; await_marker 'TENANT-ALERT up lines=3 buttons=2'
 inject kret; await_marker 'TENANT-FILECOPY-MID v='
 inject kesc; await_marker 'TENANT-FILECOPY-DONE rc=-9' # TBX_ERR_CANCELLED
 await_marker 'TENANT-EVT what=145'
 inject w1000; capture cancelled
}
paint_in_front() { # one program from a disk at a time: InitechCalc quits first
 inject kctrl-q; await_marker 'TENANT-ALERT up lines=3 buttons=3'
 inject w300; go 252 167; click # Don't Save
 await_marker 'TENANT-EXIT rc=0 via=exit'
 open_programs
 launch_app PAINT.EXE
 # shellcheck disable=SC2086
 set -- $last_title
 go "$3" 10; inject w1000; capture paint-idle
 inject l1; await_marker "FLAIR-MENU-DROP menu=$1"; inject w200; capture paint-held
 inject l0; await_marker "FLAIR-MENU menu=$1 item=0"; inject w200; capture paint-released
 inject kctrl-q; await_marker 'TENANT-EXIT rc=0 via=exit'
}
pixels() { sh apps/initechcalc/tests/frame-pixels.sh "$host/frame_pixels" "$out/$1.ppm" goldens/frame "$2" || fail "$emulator $1 against the still ($2)"; checks=$((checks+1)); }
scene() { "$host/frame_scene" "$@" || fail "$emulator $1"; checks=$((checks+1)); }

run_emulator() (
 emulator=$1 checks=0
 run=$out; [ "$emulator" = qemu ] || run=$out/bochs
 mkdir -p "$run"
 markers=$run/markers; : > "$markers"
 boot=$run/boot.img
 cp "${FRAME_BOOT:-build/image/boot.img}" "$boot"; cp build/image/data.img "$run/data.img"
 trace=$(arrange
  if [ "$emulator" = qemu ]; then play; save; cancel_second; paint_in_front
  else save; inject kctrl-q; expect_marker 'TENANT-EXIT rc=0 via=exit'; fi)
 trace=${trace%,}
 printf '%s\n' "$trace" > "$run/trace"
 set -- --disk "$boot" --disk2 "$run/data.img" --keys-after SHELL-READY --expect 'TENANT-EXIT rc=0 via=exit' \
  --quit-after 'TENANT-EXIT rc=0 via=exit' --timeout-ms "${FRAME_SMOKE_TIMEOUT_MS:-180000}" --name "$emulator" --out "$run"
 if [ "$emulator" = qemu ]; then
  build/factory/qemu_harness --boot-rw --quit-after-count 2 --mouse "$trace" "$@" > "$run/stdout" 2> "$run/report" || { cat "$run/report"; fail 'QEMU session'; }
 else
  DESKTOP_SERIAL=$run/bochs.serial build/factory/desktop-bochs --rtc-time0 699440400 --keys "$trace" "$@" \
   > "$run/stdout" 2> "$run/report" || { cat "$run/report"; fail 'Bochs session'; }
  boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$run/report")
  [ -f "$boot" ] || fail 'Bochs left no written disk'
 fi
 grep -F 'triple_fault=0' "$run/report" > /dev/null || fail "$emulator CPU fault verdict"
 sort "$markers" | uniq -c | while read -r count marker; do
  seen=$(MARKER=$marker awk -f factory/testlib/marker-count.awk "$run/$emulator.serial")
  [ "$seen" -ge "$count" ] || fail "$emulator missing $marker ($seen/$count)"
 done
 out=$run

 # The arrangement at the still's places. Drive A is graded while it is in
 # front: behind InitechCalc its outline is an inactive window's grey.
 # shellcheck disable=SC2086
 "$host/frame_pixels" "$out/drivea.ppm" FRAME $drivea || fail "$emulator Drive A is not at DRIVEA"
 # shellcheck disable=SC2046
 set -- $(box LEDWIN); led_x=$1 led_y=$2
 scene corner "$out/arranged.ppm" "$led_x" "$led_y"
 pixels arranged chart
 # Canon, 116%: the still's five labels, read off the slices; they sum to it.
 # The transcription lists them clockwise from 12 o'clock.
 labels=$(awk -F'\t' '$2=="chart" && $4 ~ /^[0-9]+%$/ { sub(/%/,"",$4); print $4 }' goldens/frame/transcription.tsv)
 [ "$(printf '%s\n' "$labels" | awk '{ n+=$1 } END { print n }')" -eq 116 ] || fail 'the still no longer sums to 116%'
 # shellcheck disable=SC2046,SC2086
 scene labels "$out/arranged.ppm" $(box PIE | awk '{ print $0, int(($1+$3)/2), int(($2+$4)/2) }') $labels
 # Canon, 570-: Matte Cutters C8 and Canister removals C6. InitechCalc's
 # cells are 46 by 12 from the ledger's origin (goldens/frame README question
 # 16), text 2 in and 2 down. The digits are read by likeness to other cells of the
 # transcription: the 5 of 567.00 (Fiml Strippers C4), the 70 of 70.00 (C2).
 cell_x() { echo $((led_x+106+46*($1-1)+2)); }
 cell_y() { echo $((led_y+166+12*($1-4)+2)); }
 for negative in '7 8' '10 6'; do
  # shellcheck disable=SC2086
  set -- $negative; x=$(cell_x "$2") y=$(cell_y "$1")
  scene ink "$out/arranged.ppm" "$x" "$y" 6 8 "$(cell_x 4)" "$(cell_y 8)"
  scene ink "$out/arranged.ppm" $((x+6)) "$y" 11 8 "$(cell_x 2)" "$(cell_y 8)"
  scene minus "$out/arranged.ppm" $((x+18)) "$y" $((x+30)) $((y+8))
 done
 # LEDRULE: two rules under the total, across C6 to C8.
 scene rules "$out/arranged.ppm" "$(cell_x 6)" $(($(cell_y 17)-2)) $(($(cell_x 9)-4)) $(($(cell_y 17)+10)) 4

 # The copy, then the desktop put back.
 pixels copy copy
 if [ "$emulator" = qemu ]; then
  # The cursor is shielded while the bar is drawn, so one frame may lack it.
  seen=0
  for k in copy glass-1 glass-2 glass-3 glass-4 glass-5 glass-6; do
   if sh apps/initechcalc/tests/frame-pixels.sh "$host/frame_pixels" "$out/$k.ppm" goldens/frame hourglass > "$out/$k.glass"; then seen=1; break; fi
  done
  [ "$seen" -eq 1 ] || { cat "$out/copy.glass"; fail 'no hourglass at COPYHOURGLASS during the copy'; }
  checks=$((checks+1))
 fi
 scene same "$out/before.ppm" "$out/after.ppm" 0 0 640 480
 grep -a "TENANT-FILECOPY-DONE rc=$(wc -c < "$ledger" | tr -d ' ') " "$out/$emulator.serial" > /dev/null || fail "$emulator copy's byte count"

 if [ "$emulator" = qemu ]; then
  # A menu: a panel under its title and nothing else; then all put back.
  scene panel "$out/menu-idle.ppm" "$out/menu-held.ppm" 30 0 160 70
  scene same "$out/menu-idle.ppm" "$out/menu-released.ppm" 0 0 640 480
  # A drag: the whole window, pointer and all, at its new place; and back.
  # shellcheck disable=SC2086
  scene same "$out/drag-idle.ppm" "$out/dragged.ppm" $chart $drag_x $drag_y
  scene same "$out/drag-idle.ppm" "$out/drag-back.ppm" 0 0 640 480
  # InitechPaint in front: the eighth title at its place behind the others.
  # shellcheck disable=SC2086
  set -- $last_title
  "$out/menu-pixels" "$2" "$out/paint-idle.ppm" "$out/paint-held.ppm" "$out/paint-released.ppm" || fail 'the Photoshop menus'
  # InitechCalc's own bar has no such title.
  scene blank "$out/menu-idle.ppm" 100 3 500 17
  checks=$((checks+1))
 fi

 # The disk: the save is the ledger as shipped (nothing was edited before it),
 # and on QEMU it is still that after the edited one was cancelled over it.
 mcopy -o -i "$boot@@32256" ::APPS/TABLES.TXT "$out/TABLES.TXT" || fail "$emulator wrote no TABLES.TXT"
 cmp "$ledger" "$out/TABLES.TXT" || fail "$emulator TABLES.TXT is not the saved ledger"
 if mdir -b -i "$boot@@32256" ::APPS/ | grep -E 'TABLE.*\.TMP$'; then fail "$emulator left a stage behind"; fi
 dd if="$boot" of="$out/system.fat" bs=512 skip=63 count=16384 status=none
 fsck.fat -n "$out/system.fat" > "$out/fsck" || { cat "$out/fsck"; fail "$emulator disk C:"; }
 rm -f "$out/system.fat"
 echo "ok $emulator: the frame scene, $checks picture checks; TABLES.TXT read back whole"
)
start=$(date +%s)
pids=
for emulator in ${FRAME_EMULATORS:-qemu bochs}; do
 case $emulator in qemu|bochs) ;; *) fail "unknown emulator $emulator";; esac
 run_emulator "$emulator" > "$out/$emulator.log" 2>&1 &
 pids="$pids $!:$emulator"
done
[ -n "$pids" ] || fail 'no emulator selected'
rc=0
for job in $pids; do
 one=0; wait "${job%:*}" || one=$?
 cat "$out/${job#*:}.log"
 [ "$one" -eq 0 ] || { rc=1; echo "FAIL frame scene: ${job#*:} (exit $one)" >&2; }
done
[ "$rc" -eq 0 ] || exit 1
echo "FRAME SCENE SMOKE: ${FRAME_EMULATORS:-qemu bochs}, 0 failures ($(($(date +%s)-start))s)"
