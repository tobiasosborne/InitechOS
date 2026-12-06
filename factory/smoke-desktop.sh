#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
start=$(date +%s)
mkdir -p build/smoke-desktop
out=${DESKTOP_SMOKE_OUT:-$(mktemp -d "$PWD/build/smoke-desktop/run.XXXXXX")}
mkdir -p "$out"
echo "Desktop smoke evidence: $out"
fail() { echo "FAIL desktop: $*" >&2; exit 1; }
. factory/desktop-trace.sh
. factory/image/test-media.sh
make -s -f factory/desktop-tools.mk test
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C
list=${DESKTOP_JOURNEYS:-factory/desktop-journeys.list}
# Reject missing/empty entries; list ordering is also the journey ordering.
journeys=$(sed '/^[[:space:]]*#/d; /^[[:space:]]*$/d' "$list")
[ -n "$journeys" ] || fail 'empty journey list'
registered=$(sed '/^[[:space:]]*#/d; /^[[:space:]]*$/d' factory/desktop-journeys.list)
sh factory/smoke-selection.sh desktop-journeys "$journeys" "$registered"
exits=0
for dir in $journeys; do
 [ -f "$dir/journey.sh" ] && [ -f "$dir/verify.sh" ] || fail "incomplete journey $dir"
 count=$(journey_exits=1; . "./$dir/journey.sh"; printf '%s' "$journey_exits")
 exits=$((exits+count))
done
app_entries=$(mdir -b -i build/image/boot.img@@32256 ::APPS/)
checks=0
. factory/smoke-emulators.sh
run_emulator() {
 emulator=$1
 markers=$out/$emulator.markers
 : > "$markers"
 if [ "$emulator" = bochs ]; then
  sh factory/desktop-bochs-sessions.sh build/image/boot.img build/image/data.img "$out" $journeys || fail 'Bochs session'
 else
 trace=$(
  start_flair
  if [ "$emulator" = qemu ]; then await_marker 'FLAIR-CLOCK 9:00 am'; fi
  capture desktop
  open_volume
  # Park off the independently graded volume icon, then restore trace anchor.
  # The capture waits for FLAIR to report the parked cursor (it prints the
  # line after redrawing it, flair/desktop/input.c): under load a dump right
  # after the move caught the arrow still over the icon (2026-12-06 landing,
  # 97 of 1578 masked pixels at (599,43)).
  inject m-100:0; await_marker 'FLAIR-CURSOR x=500 y=44'; capture disk; inject m100:0
  inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'; capture apps
  inject "m22:20" # common pointer anchor (112,102): first APPS icon
  for dir in $journeys; do
   # A subshell isolates per-app variables and helper names.
   ( . "./$dir/journey.sh"; journey )
  done
  if [ "$emulator" = qemu ]; then
   inject "$exit_desktop"; await_marker 'FINDER-EXIT-DOS-ALERT'
   inject kret; await_marker FLAIR-EXIT-TO-DOS
   inject w300; capture dos; inject 'kf,kl,ka,ki,kr,kret'
  fi
 )
 trace=${trace%,}
 media_prepare with-data "$out"
 media_run qemu build/factory/qemu_harness \
  --keys-after SHELL-READY --mouse "$trace" --expect FLAIR-EXIT-TO-DOS \
  --quit-after FLAIR-LIVE-READY --quit-after-count 2 --screendump \
  --screendump-after FLAIR-LIVE-READY --screendump-after-count 2 \
  --timeout-ms "${DESKTOP_SMOKE_TIMEOUT_MS:-180000}" --name qemu --out "$out" \
  > "$out/qemu.stdout" 2> "$out/qemu.report" || { cat "$out/qemu.report"; fail 'QEMU session'; }
 cp "$media_data" "$out/qemu-data.img"
 media_extract "$media_boot" "$out/qemu-system.fat"
 fi
 if [ "${INITECH_FULL_SMOKE:-0}" != 1 ]; then verify_emulator "$emulator"; fi
}
verify_emulator() {
 emulator=$1
 markers=$out/$emulator.markers
 sort "$markers" | uniq -c | while read -r count marker; do
  # Whole names, as the QEMU waits match: app=CALC is not app=CALCULAT.
  seen=$(MARKER=$marker awk -f factory/testlib/marker-count.awk "$out/$emulator.serial")
  [ "$seen" -ge "$count" ] || fail "$emulator missing $marker ($seen/$count)"
 done
 if [ "$emulator" = qemu ]; then
  [ "$(grep -c FLAIR-LIVE-READY "$out/qemu.serial")" -eq 2 ] || fail 'QEMU FLAIR restart'
  grep -F 'C:\>' "$out/qemu.serial" >/dev/null || fail 'QEMU DOS prompt'
 fi
 echo "ok $emulator: Finder disk/APPS, all journeys exited cleanly; desktop lifecycle"
 checks=$((checks+1))
 for dir in $journeys; do
  app=$(basename "$(dirname "$(dirname "$dir")")")
  # Keep the original worksheet failure diagnostic for red-desktop.sh.
  label="$app saved content"
  [ "$app" != initech123 ] || label='worksheet content'
  fat=$out/$emulator-system.fat
  if [ "$emulator" = bochs ]; then
   fat=$(awk -v d="$dir" '$1==d {print $2}' "$out/journey-fat.list")
   [ -n "$fat" ] || fail "Bochs has no session disk for $dir"
  fi
  sh "$dir/verify.sh" "$fat" "$out/$emulator-$app" || case $emulator in qemu) fail "QEMU $label";; bochs) fail "Bochs $label";; esac
  echo "ok $emulator: $app independent saved-file verifier"
  checks=$((checks+1))
 done
 if [ "$emulator" = qemu ]; then
  grep -F 'triple_fault=0 cpu_reset=2 guest_errors=0' "$out/qemu.report" >/dev/null || fail 'QEMU fault verdict'
  [ "$(grep -c 'CPU Reset' "$out/qemu.qemu.log")" -eq 2 ] || fail 'QEMU extra reset'
  if grep -Ei 'triple fault|check_exception' "$out/qemu.qemu.log" >/dev/null; then fail 'QEMU fault log'; fi
 else
  grep -F 'triple_fault=0' "$out/bochs.report" >/dev/null || fail 'Bochs fault verdict'
  grep -Fx VBE-MODE=0101 "$out/bochs.serial" >/dev/null || fail 'Bochs indexed VBE'
 fi
 echo "ok $emulator: video and CPU fault checks"
 checks=$((checks+1))
}
SMOKE_EMULATORS_DEFER=1
smoke_emulators qemu bochs
# The app verifiers can build the same host reader. Run them in order after
# both disks have been released. Mutation probes still stop at the first red.
# A finished emulator's disks are graded even when the other one failed, so
# its own verdict is not lost (review of 522a6186, initech-yz8y7 row 4).
if [ "${INITECH_FULL_SMOKE:-0}" = 1 ]; then
 for emulator in qemu bochs; do
  [ ! -f "$out/$emulator.checks" ] || verify_emulator "$emulator"
 done
fi
[ "${smoke_rc:-0}" -eq 0 ] || exit "$smoke_rc"
sh factory/pixels-check.sh "$out" > "$out/pixels.txt" || { cat "$out/pixels.txt"; fail 'independent desktop pixels'; }
cat "$out/pixels.txt"
checks=$((checks+1))
elapsed=$(($(date +%s)-start))
printf '%s\n' "$elapsed" > "$out/elapsed-seconds"
echo "DESKTOP SMOKE: $checks checks, 0 failures (QEMU + Bochs, 8 MiB; ${elapsed}s)"
