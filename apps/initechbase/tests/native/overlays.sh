#!/bin/sh
# Overlay format/lifetime properties; the oracle runs outside the target.
set -eu
mode=$1 root=$2 out=$3
shift 3
mkdir -p "$out"
export MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
fail() { echo "ERROR native $mode: $*" >&2;exit 2; }
red() { echo "RED native $mode: $*" >&2;exit 1; }
. tests/native/media.sh
native_media_prepare "$@"
case $mode in
 ovl-crc)
  ovl=$out/BAD.OVL
  mcopy -o -i "$media_work" ::APPS/INITBASE.OVL "$ovl"
  # Own on-disk format: header 32, first 16-byte directory entry starts
  # with the little-endian payload offset. Change only payload byte 64.
  set -- $(od -An -tu1 -j 32 -N 4 "$ovl")
  [ "$#" -eq 4 ] || fail 'overlay directory absent'
  offset=$(($1+256*$2+65536*$3+16777216*$4+64))
  byte=$(od -An -tu1 -j "$offset" -N 1 "$ovl")
  [ -n "$byte" ] || fail 'overlay payload absent'
  octal=$(printf '%03o' "$((byte ^ 1))")
  printf '%b' "\0$octal" | dd of="$ovl" bs=1 seek="$offset" conv=notrunc 2>/dev/null
  mcopy -o -i "$media_work" "$ovl" ::APPS/INITBASE.OVL ;;
 ovl-missing) mdel -i "$media_work" ::APPS/INITBASE.OVL ;;
 ovl-callback|ovl-hook|ovl-raw|ovl-live) ;;
 *) fail 'unknown overlay oracle';;
esac
# A SET command runs the SET overlay's full entry, not only its start-up
# defaults. ON ERROR names a command in a second overlay (STATUS), so an
# overlay that runs the trap itself would swap out its own code. In the
# product no error occurs and the trap never runs. The legacy tree graded
# both faults with this probe (harness/diff/dbf_diff, overlay guard).
case $mode in
 ovl-raw) printf 'SET TALK OFF\n?? "[OVL-ACCEPTED]"\nRETURN\n' ;;
 ovl-live) printf 'ON ERROR LIST STATUS\nSET TALK OFF\n?? "[OVL-ACCEPTED]"\nRETURN\n' ;;
 *) printf '?? "[OVL-ACCEPTED]"\nRETURN\n' ;;
esac > "$out/PROBE.PRG"
mcopy -o -i "$media_work" "$out/PROBE.PRG" ::APPS/PROBE.PRG
printf 'cd apps\ninitbase\n' | "$root/build/factory/keys" | sed 's/\(^\|,\)/\1k/g' > "$out/launch"
printf 'do probe\n' | "$root/build/factory/keys" | sed 's/\(^\|,\)/\1k/g' > "$out/probe"
rc=0
media_run qemu "$root/build/factory/qemu_harness" --name run --out "$out" \
 --keys-after SHELL-READY --mouse "$(cat "$out/launch"),w300,$(cat "$out/probe"),w600,D$out/page.ppm" \
 --legacy-quit --timeout-ms 15000 > "$out/stdout" 2> "$out/report" || rc=$?
grep -F 'triple_fault=0 cpu_reset=2 guest_errors=0' "$out/report" >/dev/null || fail 'emulator fault'
case $mode in
 ovl-callback|ovl-hook|ovl-raw|ovl-live)
  # The guard names the retained field, or the swap a live overlay asked
  # for, with the overlay in the slot (SET = 3), the one requested (STATUS
  # = 2 for the swap) and the activation depth.
  case $mode in
   ovl-callback) why=fn requested=00000003 pointer='[0-9A-F]{8}';;
   ovl-hook) why=hook requested=00000003 pointer='[0-9A-F]{8}';;
   ovl-raw) why='c->mirror_user' requested=00000003 pointer='[0-9A-F]{8}';;
   ovl-live) why='live swap' requested=00000002 pointer=00000000;;
  esac
  what="SET retained a slot $why"
  [ "$mode" != ovl-live ] || what='SET ran another overlay while active'
  if grep -E "IBASE OVERLAY PANIC: $why loaded=00000003 requested=$requested depth=00000001 pointer=$pointer" "$out/run.serial" >/dev/null; then
   grep -F 'PANIC vec=06 err=00000000' "$out/run.serial" >/dev/null || fail 'missing invariant exception'
   grep -Fx HALTED "$out/run.serial" >/dev/null || fail 'missing invariant stop'
   grep -F '[OVL-ACCEPTED]' "$out/run.serial" >/dev/null && fail 'program continued past the overlay panic'
   red "$what; explicit lifetime guard rejected it"
  fi ;;
esac
if [ "$rc" -ne 0 ] || ! grep -Fx '[harness] OK=1' "$out/report" >/dev/null; then cat "$out/report";fail 'incomplete guest';fi
if grep -E 'PANIC|HALTED' "$out/run.serial" >/dev/null; then fail 'unexpected guest fault';fi
case $mode in
 ovl-crc|ovl-missing)
  if grep -F '[OVL-ACCEPTED]' "$out/run.serial" >/dev/null; then red 'executed a program with corrupt or missing overlay media';fi
  grep -F 'Insert System Disk and press ENTER' "$out/run.serial" >/dev/null || fail 'neither refusal nor acceptance observed' ;;
 *) grep -F '[OVL-ACCEPTED]' "$out/run.serial" >/dev/null || fail 'valid-media program did not execute';;
esac
echo "GREEN native $mode: overlay property holds"
