#!/bin/sh
# Real-capture transcript/foreign-file oracles; no emulator in tier 0.
set -eu
mode=$1 root=$2 out=$3
shift 3
src=$PWD
mkdir -p "$out"
export MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
fail() { echo "ERROR native $mode: $*" >&2;exit 2; }
red() { echo "RED native $mode: $*" >&2;exit 1; }
copy() { mcopy -o -i "$media_work" "$1" "::APPS/$2"; }
. tests/native/media.sh
native_media_prepare "$@"
case $mode in
 io)
  (cd tests/conformance && awk '$2=="cases/C21/BASE.DBF"' INPUTS.sha256 | sha256sum --quiet -c -) || fail 'input capture checksum'
  (cd tests/conformance/reference && awk '$2=="./C21/SAVED.DBF"' SHA256SUMS | sha256sum --quiet -c -) || fail 'result capture checksum'
  copy tests/conformance/cases/C21/BASE.DBF CHECK.DBF
  cat > "$out/PROBE.PRG" <<'PRG'
SET TALK OFF
SET SAFETY OFF
SET STATUS OFF
STORE .T. TO OPENED
ON ERROR STORE .F. TO OPENED
? "[NATIVE-BEGIN]"
USE CHECK
IF OPENED
ON ERROR ? "NATIVE-ERROR",ERROR()
GO 2
REPLACE VALUE WITH 9
USE
ENDIF
? "[NATIVE-END]"
QUIT
PRG
  copy "$out/PROBE.PRG" PROBE.PRG
  program=probe ;;
 missing-spec)
  cat > "$out/PROBE.PRG" <<'PRG'
SET TALK OFF
SET STATUS OFF
ON ERROR ? "[BASE-RUN-ERROR]",ERROR()
? "[BASE-COMSPEC "+GETENV("COMSPEC")+"]"
RUN ECHO BASE-FALLBACK>FALLBACK.OUT
? "[NATIVE-END]"
QUIT
PRG
  copy "$out/PROBE.PRG" PROBE.PRG
  program=probe ;;
 capacity)
  # initech-2cebk, -1jt1y, -in703: genuine III+ 1.1 ran CAP.PRG on these
  # files and wrote CAP.REF and BYNAME.REF (tests/native/capacity/README.md).
  (cd tests/native/capacity && sha256sum --quiet -c SHA256SUMS) || fail 'capacity capture checksums'
  for file in CAP.PRG CLIENTS.DBF PARTS.DBF TRAVEL.DBF TRAVEL.DBT C100.DBF C150.DBF; do
   copy "tests/native/capacity/$file" "$file"
  done
  program='cap
quit' ;;
 wide)
  # 400 records of 255 bytes use more than the low word of EAX in both
  # writable USE and DBF flush. The fixture has a known fill in every row.
  "$root/build/apps/initechbase/host/test_ibase_dbsafe" native-wide-fixture "$out/wide.input"
  copy "$out/wide.input" WIDE.DBF
  cat > "$out/PROBE.PRG" <<'PRG'
SET TALK OFF
SET STATUS OFF
STORE .T. TO WIDE_OK
ON ERROR STORE .F. TO WIDE_OK
USE WIDE
IF WIDE_OK
GO 400
IF RECCOUNT() = 400 .AND. LEFT(SENTINEL,1) = "J"
REPLACE SENTINEL WITH "WRITTEN"
IF WIDE_OK
? "[NATIVE-WIDE]"
ENDIF
ENDIF
ENDIF
QUIT
PRG
  copy "$out/PROBE.PRG" PROBE.PRG
  program=probe ;;
 stream|stack)
  (cd tests/xbase_prog_diff/do-file-mint/depth-with && sha256sum --quiet -c sha256.txt) || fail 'DO capture checksums'
  for file in tests/xbase_prog_diff/do-file-mint/depth-with/*.PRG; do copy "$file" "$(basename "$file")";done
  program=mint ;;
 *) fail 'unknown oracle';;
esac
# COMMAND.COM executes the ECHO only after INITBASE returns. Neither probe
# needs a key after its final print, which leaves the serial line open.
{
 if [ "$mode" = missing-spec ]; then printf 'set comspec=\r\n'; fi
 printf 'initbase\r\necho InitechBase returned\r\necho nativefilecomplete\r\n'
} > "$out/RUNPROBE.BAT"
copy "$out/RUNPROBE.BAT" RUNPROBE.BAT
printf 'cd apps\nrunprobe\ndo %s\n' "$program" > "$out/session"
"$root/build/factory/keys" < "$out/session" > "$out/keys"
timeout=20000
if [ "$mode" = capacity ]; then timeout=120000; fi
# Require the executed ECHO line, not its text in the shell's input echo.
done_marker=$(printf '\r\nnativefilecomplete\r\n')
rc=0
media_run qemu "$root/build/factory/qemu_harness" \
  --keys-after SHELL-READY --keys "$(cat "$out/keys")" --expect "$done_marker" --quit-after "$done_marker" \
  --name run --out "$out" --timeout-ms "$timeout" > "$out/stdout" 2> "$out/report" || rc=$?
stack_fault=0
if [ "$mode" = stack ] && grep -F 'PANIC vec=06 err=00000000' "$out/run.serial" >/dev/null && grep -Fx HALTED "$out/run.serial" >/dev/null; then
 # A normal return is part of executing QUIT. Still require the complete,
 # correct captured DO transcript before grading this specific exit failure.
 stack_fault=1
elif grep -E 'PANIC|HALTED|STACK OVERFLOW' "$out/run.serial" >/dev/null; then fail 'unexpected guest fault';fi
if [ "$stack_fault" -eq 0 ] && { [ "$rc" -ne 0 ] || ! grep -Fx '[harness] OK=1' "$out/report" >/dev/null; }; then cat "$out/report";fail 'incomplete guest';fi
grep -F 'triple_fault=0 cpu_reset=2 guest_errors=0' "$out/report" >/dev/null || fail 'emulator fault'
if [ "$mode" = io ]; then
 grep -F '[NATIVE-END]' "$out/run.serial" >/dev/null || fail 'program did not complete'
 media_readback qemu "$out/report" || fail 'written C: unavailable'
 mcopy -o -i "$media_volume" ::APPS/CHECK.DBF "$out/CHECK.DBF" || red 'completed guest lost C: table'
 python3 tests/conformance/read_dbf.py tests/conformance/reference/C21/SAVED.DBF > "$out/expected"
 python3 tests/conformance/read_dbf.py "$out/CHECK.DBF" > "$out/actual" 2> "$out/read-error" || red 'completed guest saved an unreadable DBF'
 cmp -s "$out/expected" "$out/actual" || red 'completed guest failed to persist physical row B/9'
elif [ "$mode" = capacity ]; then
 media_readback qemu "$out/report" || fail 'written C: unavailable'
 mcopy -o -i "$media_volume" ::APPS/CAP.TXT "$out/CAP.TXT" || red 'no CAP.TXT transcript'
 cmp tests/native/capacity/CAP.REF "$out/CAP.TXT" || { diff -a tests/native/capacity/CAP.REF "$out/CAP.TXT" >&2; red 'transcript differs from genuine III+'; }
 mcopy -o -i "$media_volume" ::APPS/BYNAME.DBF "$out/BYNAME.DBF" || red 'SORT wrote no BYNAME.DBF'
 python3 -I tests/dbf_ref.py --records tests/native/capacity/BYNAME.REF > "$out/byname.want"
 python3 -I tests/dbf_ref.py --records "$out/BYNAME.DBF" > "$out/byname.txt" || red 'unreadable BYNAME.DBF'
 cmp "$out/byname.want" "$out/byname.txt" || red 'BYNAME.DBF rows or their order differ from genuine III+'
elif [ "$mode" = wide ]; then
 grep -F '[NATIVE-WIDE]' "$out/run.serial" >/dev/null || red 'large read or write was refused'
 media_readback qemu "$out/report" || fail 'written C: unavailable'
 mcopy -o -i "$media_volume" ::APPS/WIDE.DBF "$out/wide.actual" || red 'completed guest lost wide table'
 cp "$out/wide.input" "$out/wide.expected"
 printf '%-254s' WRITTEN | dd of="$out/wide.expected" bs=1 seek=$((65 + 399 * 255 + 1)) conv=notrunc status=none
 python3 -I tests/dbf_ref.py --records "$out/wide.expected" > "$out/expected"
 python3 -I tests/dbf_ref.py --records "$out/wide.actual" > "$out/actual" || red 'unreadable wide table'
 cmp "$out/expected" "$out/actual" || red 'wide write changed the wrong record or lost data'
 echo 'GREEN native wide: large write preserves every row except the edited record'
 exit 0
elif [ "$mode" = missing-spec ]; then
 grep -F '[BASE-COMSPEC ]' "$out/run.serial" >/dev/null || fail 'COMSPEC was not empty'
 grep -F '[NATIVE-END]' "$out/run.serial" >/dev/null || fail 'program did not complete'
 media_readback qemu "$out/report" || fail 'written C: unavailable'
 mcopy -o -i "$media_volume" ::APPS/FALLBACK.OUT "$out/FALLBACK.OUT" || red 'RUN did not find COMMAND.COM on C:'
 printf '%s\r\n' 'BASE-FALLBACK' | cmp - "$out/FALLBACK.OUT" || red 'RUN did not write the expected output'
else
 # Preserve every internal CR/LF; trim only bytes outside the captured markers.
 for input in expected actual; do
  file=$out/run.serial
  if [ "$input" = expected ]; then file=tests/xbase_prog_diff/do-file-mint/depth-with/GOLD.OUT;fi
  awk 'index($0,"[DO-BEGIN]"){live=1;$0=substr($0,index($0,"[DO-BEGIN]"))}
       live {p=index($0,"[DO-END]");if(p){print substr($0,1,p+7);done=1;exit}print}
       END {if(!done)exit 2}' "$file" > "$out/$input" || fail 'missing completed DO transcript'
 done
 if [ "$stack_fault" -eq 1 ]; then
  cmp -s "$out/expected" "$out/actual" || fail 'exception before correct captured program completion'
  grep -F nativefilecomplete "$out/run.serial" >/dev/null && fail 'inconsistent DOS return and exception'
  red 'captured DO transcript completed, but normal DOS return was replaced by UD6 and HALTED'
 fi
 cmp -s "$out/expected" "$out/actual" || red 'native stream differs from captured complete DO transcript'
fi
echo "GREEN native $mode: completed guest matches independent capture"
