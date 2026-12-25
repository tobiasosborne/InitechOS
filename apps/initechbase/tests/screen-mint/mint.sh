#!/bin/sh
# Real dBASE III PLUS 1.1 screen mint on QEMU with genuine DOS 3.30 boot
# media (the tests/conformance route) plus the SCREEN.COM key/dump TSR
# claimed from attic. No InitechOS code runs here. Usage:
#   sh mint.sh CASE_DIR DEST_DIR SCREEN_TOOL SCREEN.COM
# CASE_DIR holds SETUP/ (CONFIG.DB, SETUP.PRG, data files), KEYS, DUMPS and
# optionally EXPORTS (one DOS file name per line, read back after the run) and
# MEDIA (files the case needs from the genuine diskettes, such as HELP.DBS) and
# MASK (lines "DUMP A-B": rows blanked before the capture is written, because
# they show text of the genuine product that this repository does not publish)
# and MONITOR (any text): the keys are typed and the pages read through QEMU's
# monitor, with no TSR. CREATE and MODIFY QUERY, SCREEN and VIEW hang genuine
# III+ while SCREEN.COM is resident. The clock runs then, so such a case masks
# the rows that show it.
set -eu
export LC_ALL=C TZ=UTC
src=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
repo=$(CDPATH= cd -- "$src/../../../.." && pwd)
case_dir=$(CDPATH= cd -- "${1:?case directory}" && pwd)
dest=${2:?output directory}
tool=${3:?screen_tool path}
screen_com=${4:?SCREEN.COM path}
mkdir -p "$dest"
dest=$(CDPATH= cd -- "$dest" && pwd)
corpus=${DBASE3_DECOMP:-"$HOME/Projects/dbase3-decomp"}
media=${DOS33_BOOT:-"$HOME/Projects/initech-manuals-ref/sidekick/dosboot/PB_MSDOS33_Sys_and_Util.img"}
"$tool" check-setup "$case_dir/SETUP"
work=$(mktemp -d "${TMPDIR:-/tmp}/forms-mint.XXXXXX")
trap 'if [ "${SCREEN_MINT_KEEP:-0}" = 1 ]; then echo "work: $work"; else rm -rf "$work"; fi' EXIT HUP INT TERM
cc -std=c11 -O2 -Wall -Wextra -Werror "$repo/goldens/dataloss/drive.c" -o "$work/drive"
mkdir "$work/output" "$work/exports"
cp "$media" "$work/boot.img"
printf 'FILES=40\r\nBUFFERS=20\r\n' > "$work/CONFIG.SYS"
if [ -f "$case_dir/MEMORY" ]; then early='SCREEN\r\n'; run=''; else early=''; run='RUN SCREEN\r\n'; fi
printf "@ECHO OFF\r\nC:\r\n${early}DBASE MINT\r\nSCREEN /S\r\nECHO CAPTURE-DONE\r\n" > "$work/AUTOEXEC.BAT"
mcopy -o -i "$work/boot.img" "$work/CONFIG.SYS" "$work/AUTOEXEC.BAT" ::
truncate -s 33554432 "$work/data.img"
# One active FAT16 partition, sectors 63 to 65519, label-id 0x19920302: the
# bytes sfdisk writes. sfdisk itself ends with a sync of the whole machine,
# which waits for every other program's writes.
printf '\002\003\222\031\000\000\200\001\001\000\004\023\077\004\077\000\000\000\261\377' |
 dd of="$work/data.img" bs=1 seek=440 conv=notrunc 2>/dev/null
printf '\125\252' | dd of="$work/data.img" bs=1 seek=510 conv=notrunc 2>/dev/null
mformat -i "$work/data.img@@32256" -T 65457 -h 16 -s 63 -c 4 -r 32 -H 63 -N 19920302 ::
"$tool" compile "$case_dir/KEYS" "$case_dir/DUMPS" "$work/EVENTS.BIN"
printf "DO SETUP\r\n${run}RETURN\r\n" > "$work/MINT.PRG"
cp "$screen_com" "$work/SCREEN.COM"
mcopy -i "$work/data.img@@32256" "$corpus"/mint/work/DBASE.EXE "$corpus"/mint/work/DBASE.OVL \
 "$corpus"/mint/work/DBASE.MSG "$corpus"/mint/work/DBASEINL.OVL \
 "$work/SCREEN.COM" "$work/EVENTS.BIN" "$work/MINT.PRG" ::
mcopy -s -i "$work/data.img@@32256" "$case_dir"/SETUP/* ::
media_files=$(cat "$case_dir/MEDIA" 2>/dev/null || :)
# DBASE.*, HELP.DBS stand in mint/work; ASSIST.HLP only with the pristine disks.
media_path() {
 for p in "$corpus/mint/work/$1" "$corpus/goldens/dbase-iii-plus-1.1-pristine/files"/*/"$1"; do
  if [ -f "$p" ]; then printf '%s\n' "$p"; return; fi
 done
 echo "RED: no genuine $1" >&2; return 1
}
for f in $media_files; do p=$(media_path "$f"); mcopy -i "$work/data.img@@32256" "$p" ::; done
# drive.c's wait polls a bounded number of times and fails the run when it
# expires. The TSR types one key per BIOS tick (18.2/s), so sleep for the
# script's tick budget (plus boot/processing margin) before waiting.
ticks=$(awk '/^WAIT /{t+=$2} /^TEXT /{t+=length($0)-5} /^KEY /{t+=1} END{print t+0}' "$case_dir/KEYS")
# SCREEN_MINT_PROBE=1 waits less, for looking at III+ before a case is pinned.
if [ "${SCREEN_MINT_PROBE:-0}" = 1 ]; then sleep_s=$(( ticks * 10 / 182 + 8 )); else sleep_s=$(( ticks * 3 / 36 + 25 )); fi
printf 'sleep %s\nwait CAPTURE-DONE\nshot result\nend\n' "$sleep_s" > "$work/steps"
if [ -f "$case_dir/MONITOR" ]; then
 printf '@ECHO OFF\r\nC:\r\nDBASE SETUP\r\n' > "$work/AUTOEXEC.BAT"
 mcopy -o -i "$work/boot.img" "$work/AUTOEXEC.BAT" ::
 # The first WAIT is the TSR's; the machine boots in its place.
 awk -v work="$work" '
  BEGIN { print "sleep 14"; split("ENTER ret ESC esc UP up DOWN down LEFT left RIGHT right SPACE spc CTRL-END ctrl-end F1 f1 F10 f10 TAB tab BACKSPACE backspace PGUP pgup PGDN pgdn HOME home END end", k); for (i = 1; i in k; i += 2) key[k[i]] = k[i+1] }
  $1 == "WAIT" { if (waited++) printf "sleep %.2f\n", $2 / 18.2 + 0.05 }
  $1 == "TEXT" { print "type " substr($0, 6) }
  $1 == "KEY" { if (!($2 in key)) { print "MONITOR: no key " $2 > "/dev/stderr"; exit 1 } print "key " key[$2] }
  $1 == "DUMP" { printf "sleep 0.7\nshot %s\nhmp pmemsave 0x450 2 \"%s/%s.cur\"\n", $2, work, $2 }
  END { print "shot result\nend" }' "$case_dir/KEYS" > "$work/steps"
fi
if [ -f "$case_dir/MEMORY" ]; then
 # Genuine CREATE SCREEN writes past its own memory: DOS halts as III+ ends,
 # and a TSR above III+ loses its pages. SCREEN.COM loads below it and the
 # pages come out of the guest's memory.
 printf 'sleep %s\nwait END RUN\nsleep 2\nhmp pmemsave 0 0xa0000 "%s"\nshot result\nend\n' "$sleep_s" "$work/memory.bin" > "$work/steps"
fi
rc=0
timeout -k 2 "${SCREEN_MINT_TIMEOUT:-$(( sleep_s + 60 ))}" "$work/drive" "$work" "$work/boot.img" - "$work/data.img" "$work/steps" > "$dest/mint.log" 2>&1 || rc=$?
printf '%s\n' "$rc" > "$dest/exit-status"
if [ "$rc" != 0 ]; then
 cp "$work/wait.txt" "$dest/last-screen.txt" 2>/dev/null || :
 printf 'RED: forms mint driver exit=%s; see %s/mint.log\n' "$rc" "$dest" >&2
 exit 1
fi
img="$work/data.img@@32256"
if [ -f "$case_dir/MEMORY" ]; then
 "$tool" memory "$screen_com" "$work/memory.bin" "$work"
elif [ ! -f "$case_dir/MONITOR" ]; then
 mdir -i "$img" "::CAPTURE.OK" > /dev/null 2>&1 || { echo 'RED: no fresh CAPTURE.OK' >&2; exit 1; }
 mcopy -o -i "$img" "::CAPTURE.OK" "$work/CAPTURE.OK"
fi
test -f "$case_dir/MONITOR" || "$tool" check-save "$case_dir/DUMPS" "$work/CAPTURE.OK"
i=0
while IFS= read -r name || [ -n "$name" ]; do
 case $name in ''|'#'*) continue ;; esac
 if [ -f "$case_dir/MONITOR" ]; then
  # The page, then the cursor's row and column (the BIOS keeps the column first).
  { cat "$work/$name.vga"; tail -c 1 "$work/$name.cur"; head -c 1 "$work/$name.cur"; } > "$work/DUMP$i.BIN"
 elif [ ! -f "$case_dir/MEMORY" ]; then
  mcopy -o -i "$img" "::DUMP$i.BIN" "$work/DUMP$i.BIN"
 fi
 "$tool" encode "$work/DUMP$i.BIN" "$work/output/$name.screen"
 i=$((i + 1))
done < "$case_dir/DUMPS"
if [ -f "$case_dir/MASK" ]; then
 while read -r name rows; do "$tool" mask "$work/output/$name.screen" "$rows"; done < "$case_dir/MASK"
fi
if [ -f "$case_dir/EXPORTS" ]; then
 while IFS= read -r f || [ -n "$f" ]; do
  case $f in ''|'#'*) continue ;; esac
  if mdir -i "$img" "::$f" > /dev/null 2>&1; then
   mcopy -o -i "$img" "::$f" "$work/exports/$f"
  else
   : > "$work/exports/$f.MISSING"
  fi
 done < "$case_dir/EXPORTS"
fi
cp -f "$work/output/"* "$dest/"
test -d "$work/exports" && cp -rf "$work/exports" "$dest/exports"
cp -f "$work/result.txt" "$work/result.vga" "$dest/" 2>/dev/null || :
(cd "$dest" && find . -name '*.screen' -o -path './exports/*' | LC_ALL=C sort | xargs sha256sum) > "$dest/SHA256SUMS"
(
 cd "$case_dir"
 find SETUP -type f -print | LC_ALL=C sort | xargs sha256sum
 sha256sum KEYS DUMPS
 test ! -f EXPORTS || sha256sum EXPORTS
 test ! -f MEDIA || sha256sum MEDIA
 test ! -f MASK || sha256sum MASK
 test ! -f MONITOR || sha256sum MONITOR
 test ! -f MEMORY || sha256sum MEMORY
) > "$dest/INPUTS.sha256"
(
 for f in DBASE.EXE DBASEINL.OVL DBASE.MSG DBASE.OVL $media_files; do
  p=$(media_path "$f"); sha256sum < "$p" | sed "s/  -\$/  $f/"
 done
 sha256sum < "$media" | sed 's/  -$/  DOS33-BOOT.img/'
 sha256sum < "$screen_com" | sed 's/  -$/  SCREEN.COM/'
 (cd "$work" && sha256sum EVENTS.BIN)
 sha256sum < "$(command -v qemu-system-i386)" | sed 's/  -$/  qemu-system-i386/'
 sha256sum < "$tool" | sed 's/  -$/  screen_tool/'
 sha256sum < "$repo/goldens/dataloss/drive.c" | sed 's/  -$/  drive.c/'
 sha256sum < "$src/mint.sh" | sed 's/  -$/  mint.sh/'
 sha256sum < "$src/screen_tsr.asm" | sed 's/  -$/  screen_tsr.asm/'
) > "$dest/ORACLE.sha256"
printf 'GREEN: real III+ forms mint %s (%s dump points)\n' "$(basename "$case_dir")" "$i"
