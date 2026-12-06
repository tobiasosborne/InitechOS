#!/bin/sh
# GM1/8 and the accepted delivery design: cold boot the ordinary C: media,
# type FLAIR, save in Note Pad, and reopen the saved page on a new boot.
set -eu
cd "$(dirname "$0")/../../.."
. factory/image/test-media.sh
. factory/desktop-trace.sh
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C
images=${1:-build/image}
mkdir -p build/first-start
out=$(mktemp -d "$PWD/build/first-start/run.XXXXXX")
echo "First-start evidence: $out"
fail() { echo "FAIL first start: $* ($out)" >&2; exit 1; }
sha256sum "$images/boot.img" "$images/data.img" > "$out/masters.sha256"

# The four emulator/attachment chains share nothing but the read-only masters;
# run them at once. Within a chain, reopen follows save on the written disk.
chain() {
 emulator=$1 attachment=$2
  mkdir "$out/$emulator-$attachment"
  media_prepare "$attachment" "$out/$emulator-$attachment" "$images"
  for pass in save reopen; do
   run=$out/$emulator-$attachment/$pass
   mkdir "$run"
   if [ -n "$media_data" ]; then
    cp "$media_data" "$run/data.img"
    media_data=$run/data.img
   fi
   markers=$run/markers
   : > "$markers"
   # Note Pad puts the caret at the start of an opened page. Prefixing one
   # character distinguishes an actual reload from a new empty page.
   case $pass in
    save) edit='ka,kl,kp,kh,ka'; expected=alpha; done=first-save-ok;;
    reopen) edit=kx; expected=xalpha; done=first-reopen-ok;;
   esac
   app_entries='::/APPS/NOTEPAD.EXE'
   trace=$(
    # An empty command leaves a complete C: prompt line for both frontends.
    inject kret
    await_marker 'C:\>'
    start_flair
    open_volume
    inject "$open_apps"
    await_marker 'FINDER-OPEN-FOLDER name=APPS'
    inject m22:20
    launch_app NOTEPAD.EXE
    inject "$edit,kctrl-w"
    await_marker 'TENANT-EXIT rc=0 via=exit'
    inject "$exit_desktop"
    await_marker FINDER-EXIT-DOS-ALERT
    inject kret
    await_marker FLAIR-EXIT-TO-DOS
    if [ "$attachment" = with-data ]; then
     case $pass in
      save) commands='echo data-start-ok>a:\FIRST.TXT';;
      reopen) commands='type a:\FIRST.TXT';;
     esac
     keys=$(printf '%s\n' "$commands" | build/factory/keys | sed 's/^/k/; s/,/,k/g')
     inject "$keys"
    fi
    printf 'echo %s\n' "$done" | build/factory/keys | sed 's/^/k/; s/,/,k/g'
   )
   printf '%s\n' "$trace" > "$run/trace"
   case $emulator in
    qemu) driver=build/factory/qemu_harness; set -- --mouse "$trace"
     finish=$(printf '\n%s\r' "$done");;
    bochs) driver=build/factory/desktop-bochs; set -- --keys "$trace" --rtc-time0 699440400
     export DESKTOP_SERIAL="$run/run.serial"; finish=$done;;
   esac
   if ! media_run "$emulator" "$driver" "$@" --keys-after SHELL-READY --expect "$finish" \
    --quit-after "$finish" --timeout-ms "${FIRST_START_TIMEOUT_MS:-90000}" --name run --out "$run" \
    > "$run/stdout" 2> "$run/report"; then
    cat "$run/report"
    fail "$emulator $attachment did not reach the DOS prompt, type FLAIR and complete $pass"
   fi
   tr -d '\r' < "$run/run.serial" > "$run/serial"
   awk -v done="$done" '
    $0 == "C:\\>" && stage==0 {stage=1}
    $0 == "C:\\>flair" && stage==1 {stage=2}
    /^FLAIR-LIVE-READY$/ {if (stage!=2) exit 1; stage=3}
    /^FLAIR-EXIT-TO-DOS$/ && stage==3 {stage=4}
    $0 == "C:\\>echo " done && stage==4 {stage=5}
    $0 == done && stage==5 {stage=6}
    END {if (stage!=6) exit 1}
   ' "$run/serial" || fail "$emulator $attachment $pass prompt and FLAIR lifecycle"
   while IFS= read -r marker; do
    grep -F "$marker" "$run/serial" >/dev/null || fail "$emulator $attachment $pass missing $marker"
   done < "$markers"
   grep -F 'triple_fault=0' "$run/report" >/dev/null || fail "$emulator $attachment $pass CPU fault"
   if [ "$emulator" = qemu ]; then
    grep -F 'triple_fault=0 cpu_reset=2 guest_errors=0' "$run/report" >/dev/null || fail "$attachment $pass QEMU fault or reset"
   fi
   media_readback "$emulator" "$run/report"
   fsck.fat -n "$media_volume" > "$run/fsck.c"
   mcopy -i "$media_volume" ::NOTEPAD.DAT "$run/notepad.dat"
   build/apps/notepad/host/readback "$run/notepad.dat" NPAD "$expected"
   if [ "$attachment" = with-data ]; then
    fsck.fat -n "$media_data" > "$run/fsck.a"
    printf 'data-start-ok\r\n' > "$run/data.want"
    mcopy -i "$media_data" ::FIRST.TXT "$run/data.txt"
    cmp "$run/data.want" "$run/data.txt"
    [ "$pass" != reopen ] || grep -Fx data-start-ok "$run/serial" >/dev/null
   fi
   # QEMU wrote the disposable master. Bochs reports its own writable clone.
   media_boot=$media_written
  done
  echo "ok $emulator $attachment: ordinary C: start, typed FLAIR, Note Pad save, DOS return and cold reload"
}
chains=
for emulator in qemu bochs; do
 for attachment in alone with-data; do
  ( chain "$emulator" "$attachment" ) > "$out/$emulator-$attachment.log" 2>&1 &
  chains="$chains $!:$emulator-$attachment"
 done
done
status=0
for job in $chains; do
 wait "${job%%:*}" || status=1
 cat "$out/${job#*:}.log"
done
[ "$status" -eq 0 ] || exit 1
sha256sum -c "$out/masters.sha256"
