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
  boot=$out/$name-boot.img; cp build/image/c.img "$boot"
  set --
  if [ "$layout" = ca ]; then
   data=$out/$name-data.img; cp build/image/a-data.img "$data"
   mcopy -i "$data" "$original" ::WTEST
   set -- --disk2 "$data"
  fi
  app_entries=$(mdir -b -i "$boot@@32256" ::APPS)
  trace=$(
   inject 'kf,kl,ka,ki,kr,kret'; await_marker FLAIR-LIVE-READY
   open_volume; inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
   launch_app WORD.EXE
   word_keys kf5; await_marker 'C:\*.*'
   word_keys kret; await_marker 'Directory C:\*.*'
   word_keys kf1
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
   readback "$data" WTEST 'first revised'
   mcopy -i "$data" '::WTEST.BK!' - | cmp "$original" -
   if mdir -i "$data" ::RECOVER >/dev/null 2>&1; then fail "$name wrote RECOVER to A:"; fi
  fi
  echo "ok InitechWord $name: session drive, explicit paths and WP5 readback ($out)"
 done
done
