#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../.."
root=$PWD
mkdir -p "$root/build/apps/initechbase/smoke"
out=${IBASE_SMOKE_OUT:-$(mktemp -d "$root/build/apps/initechbase/smoke/run.XXXXXX")}
src=$root/apps/initechbase
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd)
echo "InitechBase smoke evidence: $out"
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 MTOOLS_SKIP_CHECK=1
checks=0
fail() { echo "FAIL $*" >&2; echo "InitechBase SMOKE: $checks checks completed, 1 failure" >&2; exit 1; }
line() { grep -Fx -- "$2" "$1" >/dev/null || fail "missing [$2] in $1"; echo "ok $emulator: $2"; checks=$((checks+1)); }
cpus=${IBASE_SMOKE_CPUS-qemu bochs}
sh factory/smoke-selection.sh InitechBase-emulators "$cpus" 'qemu bochs'
. factory/smoke-emulators.sh
. factory/image/test-media.sh
. "$src/tests/forms-smoke.sh"
. "$src/tests/struct-smoke.sh"
run_emulator() {
 emulator=$1
 dir=$out/$emulator
 mkdir -p "$dir"
 media_prepare with-data "$dir"
 # Keep the installed application, overlay and startup files intact.
 build/apps/initechbase/host/prog_diff --mint-parts "$dir/PARTS.DBF"
 build/apps/initechbase/host/mint_clients_dbf "$dir/BASE.DBF"
 build/apps/initechbase/smoke/fixtures "$dir/INVOICE.DBF"
 cp "$src/tests/xbase_prog_diff/corpus/dml/index.prg" "$dir/IDXTEST.PRG"
 cp "$src/tests/canon/y2kacct_driver.prg" "$dir/Y2KACCT.PRG"
 cp "$src/tests/smoke/values.prg" "$dir/VALUES.PRG"
 cp "$src/tests/smoke/runcheck.prg" "$dir/RUNCHECK.PRG"
 # initech-3r928: every record's memo, against genuine III+ (memo/README.md).
 cp "$src/tests/smoke/memo/STAFF.DBF" "$src/tests/smoke/memo/STAFF.DBT" \
    "$src/tests/smoke/memo/MEMOLOOP.PRG" "$dir/"
 printf '%s\r\n' 'do c:\apps\runcheck' 'quit' > "$dir/RUNCHECK.IN"
 # After the first QUIT, launch the installed pair with A: still selected.
 # The second ECHO has an entire DOS output line after the redirected session.
 printf '%s\r\n' '@ECHO OFF' 'A:' 'C:\APPS\INITBASE.EXE <C:\APPS\RUNCHECK.IN' \
  'ECHO BASE-RUN-SHELL' 'ECHO initechbasesmokecomplete' > "$dir/BASERET.BAT"
 # C21 is the independent real-III+ stale-index repair capture. Only fixture
 # names change to coexist with this journey's existing BASE/NAMES pair.
 cp "$src/tests/conformance/cases/C21/BASE.DBF" "$dir/SHORT.DBF"
 cp "$src/tests/conformance/cases/C21/OLD.NDX" "$dir/STALE.NDX"
 tr -d '\r' < "$src/tests/conformance/cases/C21/MINT.PRG" |
  sed 's/USE BASE INDEX OLD/USE SHORT INDEX STALE/; s/COPY FILE BASE.DBF TO SAVED.DBF/COPY FILE SHORT.DBF TO REPAIRED.DBF/; s/RESULT.OUT/C21.OUT/; /^QUIT$/d' > "$dir/C21TEST.PRG"
 # DIR and LIST FILES (dir/README.md) run here: one more typed command
 # would overrun the type-ahead buffer while MEMOLOOP runs.
 printf '%s\r\n' 'DO DIRCHK' >> "$dir/C21TEST.PRG"
 # Close the serial line after C21 has closed its captured output.
 printf '%s\r\n' '?? CHR(13)+CHR(10)+"FORMS-READY"+CHR(13)+CHR(10)' >> "$dir/C21TEST.PRG"
 for file in PARTS.DBF BASE.DBF INVOICE.DBF IDXTEST.PRG Y2KACCT.PRG VALUES.PRG \
             SHORT.DBF STALE.NDX C21TEST.PRG BASERET.BAT RUNCHECK.PRG RUNCHECK.IN \
             STAFF.DBF STAFF.DBT MEMOLOOP.PRG; do
  mcopy -o -i "$media_work" "$dir/$file" ::APPS/
 done
 # DIR and LIST/DISPLAY FILES against genuine III+ (dir/README.md).
 cp "$src/tests/smoke/dir/DIRCHK.PRG" "$dir/DIRCHK.PRG"
 mcopy -o -i "$media_work" "$dir/DIRCHK.PRG" ::APPS/
 mmd -i "$media_work" ::APPS/DIRT
 for file in "$src"/tests/smoke/dir/DIRT/*; do mcopy -o -i "$media_work" "$file" ::APPS/DIRT/; done
 forms_prepare
 struct_prepare
 forms_keys=$(forms_trace) || fail "invalid forms key script"
 struct_keys=$(struct_trace) || fail "invalid structure editor key script"
 forms_keys=$forms_keys,$struct_keys
 session=$src/tests/smoke/session.txt
 if [ "$emulator" = qemu ]; then
  # PROMPT $p$g$_ ends the visible DOS prompt with CRLF for QEMU's
  # line-based trace wait. The forms trace starts after C21 closes its output.
  {
   sed '/^initbase$/,$d' "$session" | build/factory/keys
   printf '%s\n' 'p,r,o,m,p,t,spc,shift-4,p,shift-4,g,shift-4,shift-minus,ret'
   sed -n '/^quit$/q; /^initbase$/,$p' "$session" | build/factory/keys
  } > "$dir/key-stages"
  paste -sd , "$dir/key-stages" > "$dir/keys"
  sed '1,/^quit$/d' "$session" | build/factory/keys > "$dir/return-keys"
  return_trace=$(sed 's/^/k/; s/,/,k/g' "$dir/return-keys")
  printf '%s,%s,%s\n' 'WFORMS-READY' "$forms_keys" "kq,ku,ki,kt,kret,WC:\APPS>,$return_trace" > "$dir/trace"
  set -- --mouse "$(cat "$dir/trace")"
 else
  sed '/^quit$/,$d' "$session" | build/factory/keys > "$dir/pre-forms"
  set -- --rtc-time0 699440400
  # Pace commands, but leave the final completion command terminal. The
  # driver correctly rejects any trace step after its quit marker is seen.
  pause=${IBASE_SMOKE_WAIT_MS:-1000}
  sed -i "s/ret/ret,w$pause/g" "$dir/pre-forms"
  # MEMOLOOP outlasts the pause on Bochs; type on once it has finished.
  sed -i "s/m,e,m,o,l,o,o,p,ret,w$pause/m,e,m,o,l,o,o,p,ret,WCAP-END/" "$dir/pre-forms"
  grep -q 'WCAP-END' "$dir/pre-forms" || fail 'no MEMOLOOP wait in the Bochs keys'
  # Child teardown can outlast the ordinary command gap on Bochs.
  exit_pause=5000
  if [ "$pause" -gt "$exit_pause" ]; then exit_pause=$pause; fi
  sed -n '1,/^quit$/d;p' "$session" | build/factory/keys > "$dir/return-keys"
  # Under load the guest falls behind the fixed pauses above, and a dump
  # taken on a timer showed the dot prompt instead of the form (initech-
  # qk2ip, initech-fo85t). As on QEMU, the forms keys wait for C21's
  # FORMS-READY line (the journey frontend's W wait), and each T dump waits
  # until READ has taken its keys and the page holds (emu/bochs.c settle).
  printf '%s,WFORMS-READY,%s,kq,ku,ki,kt,kret,w%s,%s\n' "$(cat "$dir/pre-forms")" "$forms_keys" "$exit_pause" "$(cat "$dir/return-keys")" > "$dir/keys"
  export DESKTOP_SERIAL="$dir/run.serial" DESKTOP_WAIT_MS=${IBASE_SMOKE_TIMEOUT_MS:-420000}
  export INITECH_TEXT_SCREEN_SETTLE_MS=10000
 fi
 # The structure editor legs (tests/struct-smoke.sh) settle eleven more
 # pages on Bochs; 90 s no longer held the whole journey, and the CREATE
 # leg alone took it to about 110 s. ASSIST and the three designers came
 # later, and on a busy machine 180 s ended QEMU's session in the last leg.
 driver=build/factory/${emulator}_harness
 [ "$emulator" = qemu ] || driver=build/factory/desktop-bochs
 marker=initechbasesmokecomplete
 if [ "$emulator" = qemu ]; then marker=$(printf '\ninitechbasesmokecomplete\r'); fi
 if ! media_run "$emulator" "$driver" \
    "$@" --keys-after SHELL-READY --keys "$(cat "$dir/keys")" \
    --expect "$marker" --quit-after "$marker" \
    --timeout-ms "${IBASE_SMOKE_TIMEOUT_MS:-420000}" --name run --out "$dir" > "$dir/stdout" 2> "$dir/report"; then
  cat "$dir/report"; fail "$emulator session incomplete";
 fi
 tr -d "\r" < "$dir/run.serial" | sed "s/\[DML-BEGIN\]//g; s/\[DML-END\].*//; s/\. [a-z?].*//; s/\. $//" > "$dir/serial.txt"
 if [ "$emulator" = qemu ]; then
  grep -F 'triple_fault=0 cpu_reset=2 guest_errors=0' "$dir/report" || fail 'QEMU faults'
  test "$(grep -c 'CPU Reset' "$dir/run.qemu.log")" -eq 2 || fail 'QEMU resets'
  if grep -Ei 'triple fault|check_exception old:' "$dir/run.qemu.log"; then fail 'QEMU fault trace'; fi
 else
  grep -Fx '[bochs] triple_fault=0' "$dir/report" || fail 'Bochs fault'
 fi
 # Literal lines come from real III+ captures; remove only transport CR/EOF.
 checks=$((checks+1)) # the emulator fault verdict above
 tr -d '\r\032' < "$src/tests/xbase_prog_diff/mint/prog-mint/query/REAL.OUT" |
  sed -n '/^Record#/,/^      4/p' > "$dir/list.expected"
 while IFS= read -r expected; do line "$dir/serial.txt" "$expected"; done < "$dir/list.expected"
 tr -d '\r\032' < "$src/tests/xbase_prog_diff/mint/golden/index/GOLD.OUT" |
  sed 's/\[DML-BEGIN\]//; s/\[DML-END\]//' | sed '/^$/d' > "$dir/index.expected"
 printf "\n" >> "$dir/index.expected"
 while IFS= read -r expected; do test -z "$expected" || line "$dir/serial.txt" "$expected"; done < "$dir/index.expected"
 while IFS= read -r expected; do
  test -z "$expected" || line "$dir/serial.txt" "$expected"
 done < "$src/tests/canon/y2k_accounting.out"
 line "$dir/serial.txt" 'BASE-COMSPEC [C:\COMMAND.COM]'
 line "$dir/serial.txt" 'initechbasesmokecomplete'
 # Read back AFTER exit; both parsers are independent of the product codecs.
 media_readback "$emulator" "$dir/report" || fail "$emulator written C: unavailable"
 cmp -s build/image/data.img "$media_data" || fail "$emulator changed A:"
 checks=$((checks+1))
 mcopy -o -i "$media_volume" ::APPS/RUN.OUT "$dir/RUN.OUT"
 mcopy -o -i "$media_volume" ::APPS/BANG.OUT "$dir/BANG.OUT"
 printf '%s\r\n' 'A:\' | cmp - "$dir/RUN.OUT" || fail 'RUN lost DOS drive A:'
 printf '%s\r\n' 'BASE-BANG' | cmp - "$dir/BANG.OUT" || fail '! did not redirect to C:'
 checks=$((checks+2))
 mcopy -o -i "$media_volume" ::APPS/PARTS.DBF "$dir/RESULT.DBF"
 python3 "$src/tests/dbf_ref.py" --records "$dir/RESULT.DBF" > "$dir/records.txt"
 diff -u "$src/tests/xbase_prog_diff/mint/prog-mint/mutate/PARTS.records" "$dir/records.txt" || fail 'persisted REPLACE/APPEND/DELETE'
 echo "ok $emulator: mtools + independent DBF reader: all five records (REPLACE/APPEND/DELETE)"
 checks=$((checks+1))
 mcopy -o -i "$media_volume" ::APPS/BASE.DBF "$dir/BASE.DBF"
 mcopy -o -i "$media_volume" ::APPS/NAMES.NDX "$dir/NAMES.NDX"
 python3 "$src/tests/ndx_ref.py" --index-dump "$dir/NAMES.NDX" > "$dir/index.txt"
 python3 "$src/tests/ndx_ref.py" --index-dump "$src/tests/xbase_prog_diff/mint/golden/index/NAMES.NDX" > "$dir/index.want"
 diff -u "$dir/index.want" "$dir/index.txt" || fail 'persisted INDEX'
 echo "ok $emulator: mtools + independent NDX reader: index matches real III+"
 checks=$((checks+1))
 mcopy -o -i "$media_volume" ::APPS/C21.OUT "$dir/C21.OUT"
 cmp "$src/tests/conformance/reference/C21/RESULT.OUT" "$dir/C21.OUT" || fail 'C21 real III+ transcript'
 mcopy -o -i "$media_volume" ::APPS/REPAIRED.DBF "$dir/REPAIRED.DBF"
 python3 "$src/tests/conformance/read_dbf.py" "$dir/REPAIRED.DBF" > "$dir/repaired.txt"
 python3 "$src/tests/conformance/read_dbf.py" "$src/tests/conformance/reference/C21/SAVED.DBF" > "$dir/repaired.want"
 cmp "$dir/repaired.want" "$dir/repaired.txt" || fail 'C21 wrong-record write'
 mcopy -o -i "$media_volume" ::APPS/STALE.NDX "$dir/STALE.NDX"
 python3 "$src/tests/ndx_ref.py" --index-dump "$dir/STALE.NDX" > "$dir/stale.txt"
 python3 "$src/tests/ndx_ref.py" --index-dump "$src/tests/conformance/reference/C21/OLD.NDX" > "$dir/stale.want"
 cmp "$dir/stale.want" "$dir/stale.txt" || fail 'C21 stale index entries after REINDEX'
 checks=$((checks+3))
 echo "ok $emulator: C21 transcript, repaired DBF and rebuilt NDX match real III+"
 mcopy -o -i "$media_volume" ::APPS/MEMO.TXT "$dir/MEMO.TXT" || fail 'no MEMO.TXT'
 cmp "$src/tests/smoke/memo/MEMO.REF" "$dir/MEMO.TXT" || fail 'memo text per record (initech-3r928)'
 checks=$((checks+1))
 echo "ok $emulator: every record's memo matches real III+"
 mcopy -o -i "$media_volume" ::APPS/DIRCHK.TXT "$dir/DIRCHK.TXT" || fail 'no DIRCHK.TXT'
 sed 's/^[0-9]* bytes remaining on drive\./N bytes remaining on drive./' "$src/tests/smoke/dir/DIRCHK.REF" > "$dir/dirchk.want"
 sed 's/^[0-9]* bytes remaining on drive\./N bytes remaining on drive./' "$dir/DIRCHK.TXT" > "$dir/dirchk.got"
 cmp "$dir/dirchk.want" "$dir/dirchk.got" || fail 'DIR and LIST FILES against real III+'
 checks=$((checks+1))
 echo "ok $emulator: DIR and LIST/DISPLAY FILES match real III+"
 forms_readback
 struct_readback
 echo "$emulator: InitechBase smoke GREEN (8 MiB)"
}
smoke_emulators $cpus
# GM5: a fresh genuine III+ session must open serialized target output.
core=$out/real-reopen/core
mkdir -p "$core/build"
(cd "$core" && "$root/build/apps/initechbase/host/test_ibase_core" "$core") > "$out/real-core.log" 2>&1
mkdir -p "$core/build/dbsafe"
(cd "$core" && "$root/build/apps/initechbase/host/test_ibase_dbsafe" flush) > "$out/real-flush.log" 2>&1
for cpu in $cpus; do
 sh "$src/tests/write-safety/reopen.sh" "$out/real-reopen/$cpu" "$out/$cpu" "$core" ||
  fail "$cpu real III+ reopen"
 checks=$((checks+1))
done
echo "InitechBase SMOKE: $checks checks, 0 failures (emulators: $cpus at 8 MiB)"
