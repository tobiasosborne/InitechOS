#!/bin/sh
# WP5.1 List Files/Save/Replace: start from an installed C: session and
# keep an unrelated predecessor under the same name on the DATA disk.
set -eu
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
out=${IWORD_SESSION_DRIVE_OUT:-$(mktemp -d "$PWD/build/word-drive.XXXXXX")}
mkdir -p "$out"
fail() { echo "FAIL InitechWord session drive: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
. apps/initechword/tests/smoke/journey.sh
reader=${WORDPERFECT51_DECOMP:-${INITECH_CORPUS:-$HOME/Projects}/wordperfect51-decomp}/tools/wp5_ref.py
original=goldens/dataloss/wordperfect/collision/before.NAME.WP5
seed_large_directory() {
 mmd -i "$1" "::$2"
 i=0
 count=$3
 volume=$1
 folder=$2
 set --
 while [ "$i" -lt "$count" ]; do
  file=$out/f$(printf '%03d' "$i").txt
  [ -f "$file" ] || ln "$out/payload.txt" "$file"
  set -- "$@" "$file"
  i=$((i+1))
 done
 mcopy -m -i "$volume" "$@" "::$folder/"
}
dd if=/dev/zero of="$out/payload.txt" bs=342 count=1 status=none
touch -t 199203010900 "$out/payload.txt"
readback() {
 mcopy -o -i "$1" "::$2" "$out/$name-$2.wp5"
 python3 -I "$reader" "$out/$name-$2.wp5" > "$out/$name-$2.ref"
 grep -Fx "  TEXT: '$3'" "$out/$name-$2.ref" >/dev/null || fail "$name wrong text in $2"
 grep -q 'END offset=\([0-9]*\) filesize=\1 trailer-errors=0$' "$out/$name-$2.ref" ||
  fail "$name invalid WP5 stream in $2"
}
for emulator in qemu bochs; do
 for layout in ca c; do
  name=$emulator-$layout; markers=$out/$name.markers; : > "$markers"
  boot=$out/$name-boot.img; cp build/image/boot.img "$boot"
  set --
  if [ "$layout" = ca ]; then
   data=$out/$name-data.img; cp build/image/data.img "$data"
   mcopy -i "$data" "$original" ::WTEST
   seed_large_directory "$boot@@32256" ZZBULK 270
   seed_large_directory "$boot@@32256" ZZFULL 510
   LC_ALL=C mdir -i "$boot@@32256" ::ZZBULK > "$out/$name-bulk.mdir"
   grep -Eq '^[[:space:]]*272 files[[:space:]]+92 340 bytes$' "$out/$name-bulk.mdir" ||
    fail "$name incorrect bulk fixture (270 files, plus two dot entries)"
   set -- --disk2 "$data"
  fi
  app_entries=$(mdir -b -i "$boot@@32256" ::APPS)
  trace=$(
   inject 'kf,kl,ka,ki,kr,kret'; await_marker FLAIR-LIVE-READY
   open_volume; inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
   launch_app WORD.EXE
   word_keys kf5; await_marker 'C:\*.*'
   word_keys kret; await_marker 'Directory C:\*.*'
   if [ "$layout" = ca ]; then
    word_keys 'kn,kbackslash,kz,kz,kb,ku,kl,kk,kret,kret,kret'
    await_marker 'Directory C:\ZZBULK\*.*'
    word_keys 'kn,kf,k2,k6,k9,kret,k6'
    await_marker 'File: C:\ZZBULK\F269.TXT'
    word_keys 'kesc,kf1,kf5,kret,kn,kbackslash,kz,kz,kf,ku,kl,kl,kret,kret,kret'
    await_marker 'ERROR: Too many directory entries'
    word_keys kesc
   else
    word_keys kf1
   fi
   word_keys 'kf,ki,kr,ks,kt,kf10,kw,kt,ke,ks,kt,kret'
   await_marker 's="C:\WTEST'
   if [ "$layout" = ca ]; then
    word_keys 'kshift-f1,k3,k1,k2'; await_marker 's="Original Document Backup?'
    word_keys ky; await_marker 's="2 Original Document Backup  Yes'
    word_keys 'kf7,kf7,kf7'
   fi
   word_keys 'kspc,kr,ke,kv,ki,ks,ke,kd,kf10,ka,kshift-semicolon,kbackslash,kw,kt,ke,ks,kt,kret'
   if [ "$layout" = ca ]; then
    await_marker 's="Replace A:\WTEST? No (Yes)'
    word_keys ky; await_marker 's="A:\WTEST'
    word_keys 'kf7,kn,kn,kshift-f10,ka,kshift-semicolon,kbackslash,kw,kt,ke,ks,kt,kret'
    await_marker 's="A:\WTEST'
   else
    await_marker 'ERROR: File I/O error'
    word_keys 'kesc,kesc'
   fi
   word_keys 'khome,khome,kdown,kz,kf7'; await_marker 's="Save Document? Yes (No)'
   word_keys 'kesc,kf10,kr,ke,kc,ko,kv,ke,kr,kret'
   await_marker 's="C:\RECOVER'
   word_keys 'kf7,kn'
   inject ky; expect_marker 'TENANT-EXIT rc=0 via=exit'
  )
  trace=${trace%,}
  if [ "$emulator" = bochs ]; then
   driver=build/factory/desktop-bochs
   set -- "$@" --keys "$trace" --rtc-time0 699440400
  else
   driver=build/factory/qemu_harness
   set -- "$@" --mouse "$trace" --boot-rw
  fi
  export DESKTOP_SERIAL="$out/$name.serial"
  "$driver" --disk "$boot" "$@" --keys-after SHELL-READY --timeout-ms 90000 \
   --expect 'TENANT-EXIT rc=0 via=exit' --quit-after 'TENANT-EXIT rc=0 via=exit' \
   --name "$name" --out "$out" > "$out/$name.stdout" 2> "$out/$name.report" ||
   fail "$name journey"
  grep -F 'triple_fault=0' "$out/$name.report" >/dev/null || fail "$name CPU fault verdict"
  while IFS= read -r marker; do
   grep -F "$marker" "$out/$name.serial" >/dev/null || fail "$name missing $marker"
  done < "$markers"
  if [ "$emulator" = bochs ]; then
   boot=$(sed -n 's/^\[bochs\] private_boot=//p' "$out/$name.report")
   [ -f "$boot" ] || fail "$name missing boot clone"
  fi
  readback "$boot@@32256" WTEST first
  readback "$boot@@32256" RECOVER 'first revisedz'
  if [ "$layout" = ca ]; then
   grep -Eq 'Used: +92,340 +Files: +270' "$out/$name.serial" ||
    fail "$name incomplete List Files totals (see the mtools readback)"
   readback "$data" WTEST 'first revised'
   mcopy -i "$data" '::WTEST.BK!' - | cmp "$original" -
   if mdir -i "$data" ::RECOVER >/dev/null 2>&1; then fail "$name wrote RECOVER to A:"; fi
  fi
  echo "ok InitechWord $name: session drive, explicit paths and WP5 readback ($out)"
 done
done
