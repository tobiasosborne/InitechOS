#!/bin/sh
# initech-5beoa: the PC speaker evidence both harnesses give. A C: whose
# AUTOEXEC.BAT ends with ECHO and a BEL (07h) must sound exactly one beep at
# the AT BIOS bell pitch, 1193182 / 0533h = 896 Hz; the same C: without the
# BEL must stay silent. QEMU renders the speaker to a wav; Bochs logs the
# PIT and port 61h writes. speaker-events reads both.
set -eu
cd "$(dirname "$0")/../../.."
images=${1:-build/image}
export INITECH_TEST_RAM_MB=8 MTOOLS_SKIP_CHECK=1
make -s -C factory "$PWD/build/factory/qemu_harness" "$PWD/build/factory/bochs_harness" "$PWD/build/factory/speaker-events"
events=build/factory/speaker-events
mkdir -p build/first-start
out=$(mktemp -d "$PWD/build/first-start/speaker.XXXXXX")
echo "Speaker evidence: $out"
fail() { echo "FAIL speaker: $* ($out)" >&2; exit 1; }
mtype -i "$images/boot.img@@32256" ::AUTOEXEC.BAT | tr -d '\r' > "$out/autoexec"
for case in bell silent; do
 cp "$images/boot.img" "$out/$case.img"
 { cat "$out/autoexec"
   if [ "$case" = bell ]; then printf 'ECHO \007\n'; fi
   echo 'ECHO speaker-done'; } | sed 's/$/\r/' > "$out/$case.bat"
 mcopy -o -i "$out/$case.img@@32256" "$out/$case.bat" ::AUTOEXEC.BAT
 for emulator in qemu bochs; do
  run=$out/$emulator-$case
  mkdir "$run"
  if [ "$emulator" = qemu ]; then
   cp "$out/$case.img" "$run/boot.img"
   build/factory/qemu_harness --disk "$run/boot.img" --speaker-wav "$run/speaker.wav" \
    --expect speaker-done --quit-after speaker-done --timeout-ms 60000 --name run --out "$run" > "$run/report" 2>&1 ||
    { cat "$run/report"; fail "$emulator $case did not finish AUTOEXEC.BAT"; }
   "$events" wav "$run/speaker.wav" > "$run/events"
  else
   build/factory/bochs_harness --disk "$out/$case.img" --speaker-log --rtc-time0 699440400 \
    --expect speaker-done --quit-after speaker-done --timeout-ms 90000 --name run --out "$run" > "$run/report" 2>&1 ||
    { cat "$run/report"; fail "$emulator $case did not finish AUTOEXEC.BAT"; }
   "$events" bochs "$run/run.bochs.log" > "$run/events"
  fi
  got=$(cat "$run/events")
  case $emulator-$case in
   qemu-bell)
    set -- $got
    # The bell (about half a second) still sounds at the marker; the
    # harness waits for its samples to stop before quitting. Some sound,
    # never more than one bell. Bochs below counts the gate edges exactly.
    [ "$1 $3 $5" = 'sound ms Hz' ] && [ "$2" -ge 50 ] && [ "$2" -le 700 ] &&
     [ "$4" -ge 893 ] && [ "$4" -le 899 ] || fail "qemu bell: $got";;
   qemu-silent) [ "$got" = 'sound 0 ms 0 Hz' ] || fail "qemu silent: $got";;
   bochs-bell) [ "$got" = "$(printf 'beep 896 Hz\nbeeps 1')" ] || fail "bochs bell: $got";;
   bochs-silent) [ "$got" = 'beeps 0' ] || fail "bochs silent: $got";;
  esac
  echo "ok speaker $emulator $case: $(echo $got)"
 done
done
