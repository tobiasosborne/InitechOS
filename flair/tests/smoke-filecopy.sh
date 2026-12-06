#!/bin/sh
# GM3: actual INT 81h tenant, cooked input, modal completion and mtools bytes.
# Derived from phase-2 review-landed-toolbox-evidence/live-copytest.sh; no
# scenario or fault hook is compiled into the kernel or product desktop.
set -eu
repo=${FILECOPY_REPO:-$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)}
cd "$repo"
out=${FILECOPY_SMOKE_OUT:-build/flair/smoke-filecopy}
mkdir -p "$out"
make -s -C "${FILECOPY_TENANT_SRC:-flair/tests/copy_tenant}" TOP="$repo" OUT="$repo/$out/tenant" all
${HOSTCC:-cc} -std=c11 -O1 -Wall -Wextra -Werror flair/tests/copy_pixels.c -o "$out/copy-pixels"
# Every screen sample is taken by copy_capture through the harness's
# capture hook: it stops the guest, and dumps only when the CPU is in the
# idle yield with the cursor drawn and unshielded (initech-gqgrb). A
# serial marker or a wait cannot promise that under host load.
${HOSTCC:-cc} -std=c11 -O1 -Wall -Wextra -Werror flair/tests/copy_capture.c -o "$out/copy-capture"
export INITECH_TEXT_SCREEN_ELF="$repo/build/system/system.elf"
export INITECH_TEXT_SCREEN_TOOL="$repo/$out/copy-capture"
case_list=${FILECOPY_CASES:-'escape empty control button close success readonly missing bad-rate'}
for mode in $case_list; do
 d=$out/$mode
 mkdir -p "$d"
 cp build/image/boot.img "$d/boot.img"
 volume=$d/boot.img@@32256
 # Reuse a visible entry on this disposable disk; the product does not ship
 # CTENANT.EXE, and appending it would put it beyond the first icon page.
 mcopy -o -i "$volume" "$out/tenant/COPYTEST.EXE" ::APPS/CALC.EXE
 printf 'Previous saved document.\r\n' > "$d/before.txt"
 printf 'Replacement document.\r\n' > "$d/source.txt"
 [ "$mode" != empty ] || : > "$d/source.txt"
 # One percent per 20 ticks leaves a stable painted frame between updates;
 # a snapshot inside ShieldCursor is not a cursor oracle.
 printf 'PROGRESS_BAR_RATE=5\r\n' > "$d/rate.cfg"
 [ "$mode" != bad-rate ] || printf 'PROGRESS_BAR_RATE=0\r\n' > "$d/rate.cfg"
 mcopy -o -i "$volume" "$d/before.txt" ::TARGET.DAT
 mcopy -o -i "$volume" "$d/source.txt" ::SOURCE.DAT
 mcopy -o -i "$volume" "$d/rate.cfg" ::APPS/MICHAEL.CFG
 [ "$mode" != readonly ] || mattrib -i "$volume" +r ::TARGET.DAT
 [ "$mode" != missing ] || mdel -i "$volume" ::SOURCE.DAT
 markers=$d/markers; : > "$markers"
 emulator=qemu
 . factory/desktop-trace.sh
 app_entries=$(mdir -b -i "$volume" ::APPS/)
 # Clamp to (0,0) before each absolute position using ordinary mouse packets.
 point() {
  inject 'm-100:-100,m-100:-100,m-100:-100,m-100:-100,m-100:-100,m-100:-100,m-100:-100'
  move_by "$1" "$2"
 }
 trace=$(
  start_flair
  await_marker 'FLAIR-CLOCK 9:00 am'
  inject "$open_disk"; await_marker FINDER-OPEN-VOLUME
  inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
  inject m22:20; launch_app CALC.EXE COPYTEST
  point 520 350; inject "w100,D$d/idle.ppm,ks"
  case $mode in missing|bad-rate) :;; *)
   await_marker 'TENANT-FILECOPY-MID v='
   inject "D$d/copy.ppm"
  esac
  case $mode in
   escape|empty) inject kesc;;
   control) inject kctrl-dot;;
   # Cancel (383,211)-(451,231) and the close box, 10 px inside the live
   # box's top-left (150,171): flair/dialog.c FileCopyCancelableDialog.
   button) point 417 221; inject 'l1,l0';;
   close) point 160 181; inject 'l1,l0';;
  esac
  await_marker 'TENANT-EVT what=145'
  point 520 350; inject "w100,D$d/after.ppm,kq"
 )
 trace=${trace%,}
 printf '%s\n' "$trace" > "$d/trace"
 INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 build/factory/qemu_harness \
  --disk "$d/boot.img" --boot-rw --mouse "$trace" \
  --keys-after SHELL-READY --expect 'TENANT-EXIT rc=0 via=exit' \
  --quit-after 'TENANT-EXIT rc=0 via=exit' --timeout-ms 45000 \
  --name copy --out "$d" > "$d/stdout" 2> "$d/report" || { cat "$d/report"; exit 1; }
 [ "$(grep -c 'TENANT-EVT what=145' "$d/copy.serial")" -eq 1 ]
 case $mode in
  escape|empty|control|button|close) expected=-9;;  # TBX_ERR_CANCELLED
  success) expected=$(wc -c < "$d/source.txt");;
  readonly) expected=-261;;
  missing) expected=-258;;
  bad-rate) expected=-3;;
 esac
 # The delivered event carries the result in hexadecimal; the modal/refusal
 # serial line independently records it in decimal.
 grep -E "TENANT-FILECOPY-(DONE|REFUSED) rc=$expected( |$)" "$d/copy.serial" >/dev/null
 mcopy -o -i "$volume" ::TARGET.DAT "$d/after.txt"
 if [ "$mode" = success ]; then cmp "$d/source.txt" "$d/after.txt"; else cmp "$d/before.txt" "$d/after.txt"; fi
 if [ "$mode" != missing ]; then
  mcopy -o -i "$volume" ::SOURCE.DAT "$d/source-after.txt"
  cmp "$d/source.txt" "$d/source-after.txt"
 fi
 copy_frame=$d/copy.ppm.screen
 case $mode in missing|bad-rate) copy_frame=-;; esac
 "$out/copy-pixels" "$d/idle.ppm.screen" "$copy_frame" "$d/after.ppm.screen"
 echo "ok FILE COPY $mode: one completion rc=$expected; independent disk bytes"
done
