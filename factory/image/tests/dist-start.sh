#!/bin/sh
# GM item 8: start the real disks from an unpacked distribution with the
# shipped start.sh, outside the source tree, under QEMU, then Bochs, then
# QEMU again. Between starts, with the system stopped, the working C:
# AUTOEXEC.BAT is given two lines, as a user would, so that every cold
# boot appends a line to C:\STARTS.TXT and A:\STARTS.TXT. mtools reads them
# back: each guest saw and extended the previous guest's writes, and the
# distribution disks never change.
set -eu
cd "$(dirname "$0")/../../.."
images=${1:-build/image}
mkdir -p build/first-start
out=$(mktemp -d "$PWD/build/first-start/dist.XXXXXX")
echo "Distribution start evidence: $out"
fail() { echo "FAIL dist start: $* ($out)" >&2; exit 1; }
export MTOOLS_SKIP_CHECK=1
make -s -C factory "$PWD/build/factory/bochs-rfb.so"
rfb=$PWD/build/factory/bochs-rfb.so
sh factory/image/dist.sh "$images" "$out/dist" - > /dev/null
mkdir "$out/u"
tar -C "$out/u" -xf "$out/dist/InitechOS.tar"
dir=$out/u/InitechOS
(cd "$dir" && sha256sum boot.img data.img) > "$out/masters.sha256"

# Start one emulator with start.sh in its own process group, wait for the
# number of C:\> prompts the boot leaves, then stop it.
boot_once() {
 name=$1; emulator=$2; serial=$out/$name.serial
 : > "$serial"
 case $emulator in
  qemu) set -- qemu -display none;;
  # Headless Bochs: the RFB display on a free loopback port (the factory's
  # bind adapter), not waiting for a viewer.
  bochs) set -- bochs 'display_library: rfb, options="timeout=0"' "com1: enabled=1, mode=file, dev=$serial";;
 esac
 if [ "$emulator" = qemu ]; then
  (cd "$dir" && INITECH_SERIAL=stdio exec setsid sh start.sh "$@" > "$serial" 2> "$out/$name.err" < /dev/null) &
 else
  (cd "$dir" && LD_PRELOAD=$rfb exec setsid sh start.sh "$@" > "$out/$name.out" 2> "$out/$name.err" < /dev/null) &
 fi
 pid=$!
 waited=0
 until grep -aF 'C:\>' "$serial" > /dev/null; do
  if ! kill -0 "$pid" 2>/dev/null; then cat "$out/$name.err" >&2; fail "$name: the emulator stopped before the C: prompt"; fi
  [ "$waited" -lt "${DIST_START_TIMEOUT_S:-180}" ] || { /bin/kill -TERM -- "-$pid" 2>/dev/null; fail "$name: no C: prompt"; }
  sleep 1; waited=$((waited+1))
 done
 # The prompt follows AUTOEXEC.BAT; give the guest a moment, then stop it.
 sleep 2
 /bin/kill -TERM -- "-$pid" 2>/dev/null || true
 wait "$pid" 2>/dev/null || true
 # The emulator may outlive start.sh by a moment and holds the session lock.
 gone=0
 while /bin/kill -0 -- "-$pid" 2>/dev/null; do
  [ "$gone" -lt 150 ] || fail "$name: the emulator did not stop"
  sleep 0.2; gone=$((gone+1))
 done
 echo "ok dist start: $name reached C:\\> in ${waited}s"
}

boot_once qemu-1 qemu
c="$dir/user-disks/boot.img@@32256"
a="$dir/user-disks/data.img"
[ -f "$a" ] || fail 'the first start made no working pair'
mtype -i "$c" ::AUTOEXEC.BAT | tr -d '\r' > "$out/autoexec"
printf '%s\n' 'ECHO cold start>>C:\STARTS.TXT' 'ECHO cold start>>A:\STARTS.TXT' >> "$out/autoexec"
sed 's/$/\r/' "$out/autoexec" > "$out/AUTOEXEC.BAT"
mcopy -o -i "$c" "$out/AUTOEXEC.BAT" ::AUTOEXEC.BAT
boot_once bochs-2 bochs
# The guest clock runs at wall speed under Bochs (initech-ijtrq): the boot
# began at 09:00 on 1 March 1992, so the file the boot just wrote carries
# a time within the boot's wall-clock minutes of it.
stamp=$(mdir -i "$c" ::STARTS.TXT | awk '$1 == "STARTS" { print $4, $5 }')
case $stamp in 1992-03-01\ 9:*) ;; *) fail "bochs-2: C:\\STARTS.TXT is stamped $stamp";; esac
minutes=${stamp#* 9:}; minutes=${minutes#0}
[ "$minutes" -le $((waited / 60 + 1)) ] || fail "bochs-2: the guest clock ran $minutes minutes in a ${waited}s boot"
echo "ok dist start: bochs-2 wrote C:\\STARTS.TXT at $stamp after ${waited}s"
boot_once qemu-3 qemu
printf 'cold start\r\ncold start\r\n' > "$out/want"
for drive in c a; do
 eval image=\$$drive
 mcopy -i "$image" ::STARTS.TXT "$out/$drive.txt" || fail "$drive: no STARTS.TXT"
 cmp "$out/want" "$out/$drive.txt" || fail "$drive: STARTS.TXT is not one line from each of Bochs and QEMU"
done
(cd "$dir" && sha256sum -c --quiet "$out/masters.sha256") || fail 'a distribution disk was written'
echo 'ok dist start: unpacked distribution started QEMU, Bochs, QEMU on one working pair; both drives carry each boot; masters unchanged'
