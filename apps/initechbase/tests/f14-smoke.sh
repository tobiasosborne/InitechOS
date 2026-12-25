#!/bin/sh
# F14's saved values are a genuine III+ capture. The speaker check grades
# InitechBase's BEL through its installed PAL, as in factory/image/tests/speaker.sh.
set -eu
cd "$(dirname "$0")/../../.."
root=$PWD
case_dir=$root/apps/initechbase/tests/xbase_prog_diff/screen-mint/forms-f14-bell
mkdir -p build/apps/initechbase/smoke
out=$(mktemp -d "$root/build/apps/initechbase/smoke/bell.XXXXXX")
export MTOOLS_SKIP_CHECK=1 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
. factory/image/test-media.sh

fail() { echo "FAIL F14 on $emulator: $* ($dir)" >&2; exit 1; }

# The genuine fixture supplies the keys and their order. The host replay
# checks its two pages. This run reads the program's values and the speaker.
trace=$(awk '
 function emit(key) {printf "%s%s", sep, key; sep=","}
 /^WAIT / {emit("w" ($2 * 55)); next}
 /^DUMP / {next}
 /^KEY ENTER$/ {emit("ret"); next}
 /^TEXT / {
    for(i=6;i<=length($0);i++) {
      key=substr($0,i,1)
      if(key==" ")emit("spc")
      else if(key ~ /[A-Z]/)emit("shift-" tolower(key))
      else if(key ~ /[0-9]/)emit(key)
      else exit 2
    }
    next
 }
 {exit 2}
 END {print ""}
' "$case_dir/KEYS")
intro=$(printf 'cd apps\nf14run\n' | build/factory/keys | paste -sd ',' -)
setup=$(printf 'do setup\n' | build/factory/keys)
keys=$intro,w2500,$setup,$trace
cpus=${IBASE_SMOKE_CPUS-qemu bochs}
sh factory/smoke-selection.sh InitechBase-emulators "$cpus" 'qemu bochs'
for emulator in $cpus; do
 dir=$out/$emulator
 mkdir "$dir"
 media_prepare alone "$dir"
 mcopy -o -i "$media_work" "$case_dir/SETUP/F14.PRG" "$case_dir/SETUP/SETUP.PRG" ::APPS/
 printf 'initbase\r\necho f14complete\r\n' > "$dir/F14RUN.BAT"
 mcopy -o -i "$media_work" "$dir/F14RUN.BAT" ::APPS/
 if [ "$emulator" = qemu ]; then
  qemu_trace=$(printf '%s' "$keys" | awk -v RS=, '
      BEGIN {printf "WSHELL-READY"}
      {printf ",%s%s", (/^w[0-9]+$/ ? "" : "k"), $0}
      END {print ""}
  ')
  marker=$(printf '\r\nf14complete\r\n')
  set -- --speaker-wav "$dir/speaker.wav" --mouse "$qemu_trace"
 else
  marker=f14complete
  set -- --speaker-log --keys-after SHELL-READY --keys "$keys"
 fi
 media_run "$emulator" "$root/build/factory/${emulator}_harness" "$@" \
  --expect "$marker" --quit-after "$marker" --name run --out "$dir" --timeout-ms 90000 \
  > "$dir/stdout" 2> "$dir/report" || { cat "$dir/report"; fail 'guest session incomplete'; }
 media_readback "$emulator" "$dir/report" || fail 'written system volume unavailable'
 mcopy -o -i "$media_volume" ::APPS/RESULT.TXT "$dir/RESULT.TXT" || fail 'missing RESULT.TXT'
 cmp "$case_dir/exports/RESULT.TXT" "$dir/RESULT.TXT" || fail 'values or READKEY differ from III+'
 if [ "$emulator" = qemu ]; then
  result=$(build/factory/speaker-events wav "$dir/speaker.wav") || fail 'speaker recording unreadable'
  set -- $result
  [ "$#" -eq 5 ] && [ "$1 $3 $5" = 'sound ms Hz' ] && [ "$2" -ge 50 ] &&
   [ "$2" -le 700 ] && [ "$4" -ge 893 ] && [ "$4" -le 899 ] || fail "speaker recording: $result"
 else
  result=$(build/factory/speaker-events bochs "$dir/run.bochs.log") || fail 'speaker log unreadable'
  [ "$result" = "$(printf 'beep 896 Hz\nbeeps 1')" ] || fail "speaker log: $result"
 fi
 echo "ok $emulator: F14 matches III+ values and sounds the InitechBase bell"
done
