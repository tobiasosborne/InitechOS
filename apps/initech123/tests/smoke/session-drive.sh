#!/bin/sh
# Real R2.2 File Directory/Save/Retrieve prompts, fixtures/files/default-path.
# The captured LOTUS directory is provisioned on the disposable C: clone.
set -eu
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
out=${I123_SESSION_DRIVE_OUT:-$(mktemp -d "$PWD/build/123-drive.XXXXXX")}
mkdir -p "$out"
fail() { echo "FAIL Initech 123 session drive: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
reader=${LOTUS123_DECOMP:-${INITECH_CORPUS:-$HOME/Projects}/lotus123-decomp}/tools/wk1_ref.py
fixture=apps/initech123/tests/fixtures/zero/left/BEFORE.WK1
readback() {
 mcopy -o -i "$1" "::$2" "$out/$name-$3.WK1"
 python3 "$reader" "$out/$name-$3.WK1" > "$out/$name-$3.ref"
 grep -E "$4" "$out/$name-$3.ref" >/dev/null || fail "$name wrong cell in $2"
}
absent() {
 if mdir -i "$1" "::$2" >/dev/null 2>&1; then fail "$name unexpected $2 on $1"; fi
}
for emulator in qemu bochs; do
 for layout in ca c; do
  name=$emulator-$layout; markers=$out/$name.markers; : > "$markers"
  boot=$out/$name-boot.img
  cp build/image/boot.img "$boot"
  set --
  if [ "$layout" = ca ]; then
   data=$out/$name-data.img; cp build/image/data.img "$data"
   mmd -i "$boot@@32256" ::LOTUS ::LOTUS/FILES
   mcopy -i "$data" "$fixture" ::CURRENT.WK1
   set -- --disk2 "$data"
  fi
  app_entries=$(mdir -b -i "$boot@@32256" ::APPS)
  trace=$(
   inject 'kf,kl,ka,ki,kr,kret'; await_marker FLAIR-LIVE-READY
   open_volume; inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
   launch_app 123.EXE
   inject 'k3,k2,k1,kret,kslash,kf,ks,kc,ku,kr,kr,ke,kn,kt,kret'
   if [ "$layout" = ca ]; then
    await_marker 'Saved C:\LOTUS\current.wk1'
    inject 'kslash,kf,kd,kf,ki,kl,ke,ks,kret,kslash,kf,ks'
    await_marker 'Enter name of file to save: C:\LOTUS\current.wk1'
    inject 'kesc,kesc,kesc,kslash,kf,kr'
    await_marker 'Name of file to retrieve: C:\LOTUS\FILES\*.wk?'
    inject 'ka,kshift-semicolon,kbackslash,kc,ku,kr,kr,ke,kn,kt,kret'
    await_marker 'Retrieved A:\current.wk1'
    inject 'kslash,kf,ks,kf,kr,ko,km,ka,kret'
    await_marker 'Saved C:\LOTUS\FILES\froma.wk1'
    inject 'kslash,kf,kr,kc,kshift-semicolon,kbackslash,kl,ko,kt,ku,ks,kbackslash,kc,ku,kr,kr,ke,kn,kt,kret'
    await_marker 'Retrieved C:\lotus\current.wk1'
    inject 'kslash,kf,ks,ka,kshift-semicolon,kbackslash,kt,ko,ka,kret'
    await_marker 'Saved A:\toa.wk1'
   else
    await_marker 'Saved C:\current.wk1'
    inject 'kslash,kf,kr,ka,kshift-semicolon,kbackslash,kc,ku,kr,kr,ke,kn,kt,kret'
    await_marker 'path="A:\current.wk1" mode=0 -> -271'
    await_marker 'File I/O error'
    inject kesc
   fi
   inject kctrl-q; expect_marker 'TENANT-EXIT rc=0 via=exit'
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
  if [ "$layout" = ca ]; then
   readback "$boot@@32256" LOTUS/CURRENT.WK1 current 'c0 r0 int=321$'
   readback "$boot@@32256" LOTUS/FILES/FROMA.WK1 from-a 'c0 r0 int=0$'
   readback "$data" TOA.WK1 to-a 'c0 r0 int=321$'
   mcopy -i "$data" ::CURRENT.WK1 - | cmp "$fixture" -
   absent "$boot@@32256" LOTUS/FILES/TOA.WK1
   absent "$data" FROMA.WK1
  else
   readback "$boot@@32256" CURRENT.WK1 current 'c0 r0 int=321$'
  fi
  echo "ok Initech 123 $name: mounted drive prompts and independent WK1 readback ($out)"
 done
done
