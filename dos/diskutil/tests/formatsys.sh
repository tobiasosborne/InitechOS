#!/bin/sh
# Authored before diskutil.c. the repository contract: MS-DOS UG pp74-76,119; IBM TR
# pp1-7,5-4..11. mformat/mcopy/fsck examine the identical resulting images.
set -eu
export LC_ALL=C TZ=UTC SOURCE_DATE_EPOCH=315532800
b=$1; boot=$2; exe=$3; only=${4:-all}; w=$b/formatsys
mkdir -p "$w"
red(){ red_rc=$?; if [ "$red_rc" -gt 1 ]; then echo "ERROR formatsys $*: tool exit $red_rc" >&2; exit 2; fi; echo "FAIL formatsys $*"; echo "INITECH_CHECKS 1 failures=1"; exit 1; }
prep(){
 cp -f "$boot" "$w/master.img"; truncate -s $((8064*512)) "$w/master.img"
 mcopy -o -i "$w/master.img@@32256" "$b/transient_flairtenants.bin" ::COMMAND.COM
 printf 'label: dos\nunit: sectors\nstart=63,size=2880,type=1,bootable\nstart=4032,size=2880,type=1\n' | sfdisk --no-reread --no-tell-kernel "$w/master.img" > "$w/sfdisk.log" 2>&1
 truncate -s $((2880*512)) "$w/a.img"
 mformat -i "$w/a.img" -f 1440 -N 0x494e4954 ::
}
run(){
 producer_rc=0
 "$exe" "$w/master.img" "$w/a.img" "$1" "$2" "$3" "$4" > "$w/console" 2> "$w/exit" || producer_rc=$?
 if [ "$producer_rc" -gt 1 ] || ! grep -E '^diskutil exit=-?[0-9]+ swaps=[0-9]+ writes=[0-9]+$' "$w/exit" >/dev/null; then
  cat "$w/console" "$w/exit" 2>/dev/null || :; echo 'ERROR formatsys: host producer did not complete' >&2; exit 2
 fi
 if [ "$producer_rc" -ne 0 ]; then cat "$w/console" "$w/exit"; red "command $2"; fi
}
extract(){ dd if="$w/master.img" of="$w/ours.img" bs=512 skip=4032 count=2880 status=none; }
clean(){ fsck.fat -n "$w/ours.img" > "$w/fsck" 2>&1 || { cat "$w/fsck"; red filesystem; }; }
prep
# Hard-volume media F8, FAT12 by cluster count, SPC=1. Independent mformat.
run 0 'D:' 'y
' 0
extract
truncate -s $((2880*512)) "$w/ref.img"
mformat -i "$w/ref.img" -T 2880 -h 16 -s 63 -c 1 -r 14 -H 4032 -N 0x4b4f4433 ::
# mformat selects F0 for this arbitrary small geometry; fixed disk F8 is the
# IBM TR p5-6 literal, independently asserted rather than copied from ours.
printf '\370' | dd of="$w/ref.img" bs=1 seek=21 conv=notrunc status=none
for off in 512 5120; do printf '\370' | dd of="$w/ref.img" bs=1 seek=$off conv=notrunc status=none; done
"$b/formatsys_check" "$w/ours.img" "$w/ref.img" empty "$boot" || red 'format BPB/FAT differential'
clean
# Volume label must be a root label, readable identically through mtools.
prep; run 0 'D: /V /S' 'y
OFFICE
' 0; extract
"$b/formatsys_check" "$w/ours.img" "$w/ref.img" system "$boot" || red 'system order attributes COMMAND'
for f in IO.SYS INITDOS.SYS COMMAND.COM; do
 mcopy -i "$w/master.img@@32256" "::$f" - > "$w/ref-$f"
 mcopy -i "$w/ours.img" "::$f" - > "$w/ours-$f" 2>/dev/null || red 'system order attributes COMMAND'
 cmp "$w/ref-$f" "$w/ours-$f" || red 'system file bytes'
done
mdir -i "$w/ours.img" :: > "$w/mdir"; grep -q OFFICE "$w/mdir" || red label
mattrib -i "$w/ours.img" ::IO.SYS ::INITDOS.SYS > "$w/attrs"
grep -q 'SHR.*IO.SYS\|RSH.*IO.SYS\|SH.*R.*IO.SYS' "$w/attrs" || red attributes
clean
# SYS transfers COMMAND.COM along with both system files and refuses occupied slots.
prep; run 0 'D:' 'y
' 0; run 1 'D:' '' 0; extract
"$b/formatsys_check" "$w/ours.img" "$w/ref.img" sys "$boot" || red 'SYS root or COMMAND'
clean
prep; run 0 'D:' 'y
' 0
printf occupied > "$w/occupied"; mcopy -i "$w/master.img@@2064384" "$w/occupied" ::FIRST.TXT
cp -f "$w/master.img" "$w/before.img"; run 1 'D:' '' 1
grep -qFx 'No room for system on destination disk' "$w/console" || red 'SYS occupied message'
cmp "$w/master.img" "$w/before.img" || red 'SYS occupied writes'
# Every unassigned letter must use the catalogue row, with no writes.
for kind in 0 1 2 3; do run "$kind" 'B:' '' 4; grep -qFx 'Invalid drive specification' "$w/console" || red 'invalid drive'; done
# Real running-volume identity = mounted disk + partition, never just letter.
cp -f "$w/a.img" "$w/a-before.img"
"$exe" "$w/master.img" "$w/a.img" 0 'A:' '
N' 4 > "$w/console" 2> "$w/exit" || red 'running volume not refused'
cmp "$w/a-before.img" "$w/a.img" || red 'running volume not refused'
grep -q 'Format not supported on drive A:' "$w/console" || red 'running volume not refused'
# All source/target sectors, including last sector, pass through single A:.
printf marker | dd of="$w/a.img" bs=1 seek=$((2879*512+37)) conv=notrunc status=none
cp -f "$w/a.img" "$w/source.img"; dd if=/dev/zero bs=512 count=2880 status=none | tr '\000' '\245' > "$w/target.img"
"$exe" "$w/master.img" "$w/a.img" 2 'A: A:' N 0 "$w/source.img" "$w/target.img" > "$w/copy.console" 2> "$w/copy.exit" || red diskcopy
cmp "$w/source.img" "$w/target.img" || red 'DISKCOPY every sector'
"$exe" "$w/master.img" "$w/a.img" 3 'A: A:' N 0 "$w/source.img" "$w/target.img" > "$w/compare.console" 2> "$w/compare.exit" || red diskcomp
grep -q 'Compare OK' "$w/compare.console" || red 'compare OK'
printf X | dd of="$w/target.img" bs=1 seek=$((2879*512+38)) conv=notrunc status=none
"$exe" "$w/master.img" "$w/a.img" 3 'A: A:' N 1 "$w/source.img" "$w/target.img" > "$w/compare.console" 2> "$w/compare.exit" || red 'DISKCOMP missing differing sector'
grep -q 'side 1, track 79' "$w/compare.console" || red 'DISKCOMP missing differing sector'
# DOS 3.30 DISKC1, COMP1 and DISKCM8 select which sectors are touched.
# Mtools supplies a 40-track, 2-head, 9-sector medium. Compare whole
# copies and inject exactly one difference outside the selected geometry.
dd if=/dev/zero of="$w/geometry-source.img" bs=512 count=720 status=none
mformat -i "$w/geometry-source.img" -f 360 ::
dd if=/dev/zero bs=512 count=720 status=none | tr '\000' '\245' > "$w/geometry-target.img"
cp "$w/geometry-target.img" "$w/geometry-expected.img"
track=0
while [ "$track" -lt 40 ]; do
 lba=$((track*18))
 dd if="$w/geometry-source.img" of="$w/geometry-expected.img" bs=512 skip="$lba" seek="$lba" count=9 conv=notrunc status=none
 track=$((track+1))
done
for mode in '2|/1|0' '3|/1|9' '3|/8|8'; do
 kind=${mode%%|*}; rest=${mode#*|}; switch=${rest%%|*}; lba=${rest##*|}
 if [ "$kind" = 3 ]; then
  cp "$w/geometry-source.img" "$w/geometry-target.img"
  printf DIFFERENT | dd of="$w/geometry-target.img" bs=1 seek=$((lba*512)) conv=notrunc status=none
 fi
 "$exe" "$w/master.img" "$w/a.img" "$kind" "A: A: $switch" N 0 \
  "$w/geometry-source.img" "$w/geometry-target.img" > "$w/geometry.console" 2> "$w/geometry.exit" ||
  red "geometry selection $kind $switch"
 if [ "$kind" = 2 ]; then
  cmp "$w/geometry-expected.img" "$w/geometry-target.img" || red 'DISKCOPY /1 wrote second side'
 else
  grep -qFx 'Compare OK' "$w/geometry.console" || red "DISKCOMP $switch compared outside geometry"
 fi
done
# Genuine DOS 3.30 (dos33/reference/diskcopy-break): Ctrl-C at the first
# TARGET prompt cancels before any target write. Keys: X at SOURCE, ^C at TARGET.
dd if=/dev/zero bs=512 count=2880 status=none | tr '\000' '\245' > "$w/target.img"
cp -f "$w/target.img" "$w/target-before.img"
"$exe" "$w/master.img" "$w/a.img" 2 'A: A:' "$(printf 'X\003')" 3 "$w/source.img" "$w/target.img" > "$w/copybreak.console" 2> "$w/copybreak.exit" || { cat "$w/copybreak.console" "$w/copybreak.exit"; red 'DISKCOPY Ctrl-C at TARGET prompt'; }
cmp "$w/target-before.img" "$w/target.img" || red 'DISKCOPY Ctrl-C wrote target sectors'
"$exe" "$w/master.img" "$w/a.img" 3 'A: A:' "$(printf 'X\003')" 3 "$w/source.img" "$w/target.img" > "$w/compbreak.console" 2> "$w/compbreak.exit" || { cat "$w/compbreak.console" "$w/compbreak.exit"; red 'DISKCOMP Ctrl-C at SECOND prompt'; }
grep -qFx 'Insert SOURCE volume in drive A:' "$w/copybreak.console" || red 'ATA A DISKCOPY source volume prompt'
grep -qFx 'Insert TARGET volume into drive A:' "$w/copybreak.console" || red 'ATA A DISKCOPY target volume prompt'
grep -qFx 'Insert FIRST volume into drive A:' "$w/compbreak.console" || red 'ATA A DISKCOMP first volume prompt'
grep -qFx 'Insert SECOND volume into drive A:' "$w/compbreak.console" || red 'ATA A DISKCOMP second volume prompt'
for console in "$w/copybreak.console" "$w/compbreak.console"; do
 if grep -qi diskette "$console"; then red 'ATA A copy/compare diskette wording'; fi
done
echo 'GREEN test-formatsys: Ctrl-C at the DISKCOPY TARGET prompt writes nothing; DISKCOMP cancels the same way'
echo 'GREEN test-formatsys: mformat BPB/FAT, /S bytes/HSR/order/label, SYS transfer/occupied, invalid/running, single-drive copy/compare all sectors; fsck.fat'
# Removable geometries and DOS switch spellings, with current=C in this host
# fixture. Actual shipped current=A still refuses its own volume above.
for desc in '2880||1440' '720|/4|360' '640|/4 /8|320' '320|/1 /8 /T:40 /N:8|160' '1440|/T:80 /N:9|720'; do
 sectors=${desc%%|*}; rest=${desc#*|}; switches=${rest%%|*}; kib=${rest##*|}
 dd if=/dev/zero of="$w/a.img" bs=512 count="$sectors" status=none
 mformat -i "$w/a.img" -f "$kib" -c 1 -N 0x4b4f4433 ::
 dd if=/dev/zero of="$w/ref-floppy.img" bs=512 count="$sectors" status=none
 mformat -i "$w/ref-floppy.img" -f "$kib" -c 1 -N 0x4b4f4433 ::
 # -c1 makes mformat call the small nonstandard cluster geometry F0.
 # IBM TR p5-6 fixes the DOS media code by diskette geometry, independently.
 case $kib in 160) media='\376';; 320) media='\377';; 360) media='\375';; 720) media='\371';; *) media='\360';; esac
 printf "$media" | dd of="$w/ref-floppy.img" bs=1 seek=21 conv=notrunc status=none
 spf=$(od -An -tu2 -j22 -N2 "$w/ref-floppy.img" | tr -d ' ')
 for off in 512 $(((1+spf)*512)); do printf "$media" | dd of="$w/ref-floppy.img" bs=1 seek=$off conv=notrunc status=none; done
 DU_CURRENT_C=1 "$exe" "$w/master.img" "$w/a.img" 0 "A: $switches" '
N' 0 > "$w/floppy.console" 2> "$w/floppy.exit" || red 'floppy switches'
 # Operator ATA A: ruling: legacy geometry/removable ABI is retained,
 # but the mounted data volume must not be described as a diskette.
 grep -qFx 'Insert new volume for drive A:' "$w/floppy.console" || red 'ATA A FORMAT volume prompt'
 if grep -qi diskette "$w/floppy.console"; then red 'ATA A FORMAT diskette wording'; fi
 "$b/formatsys_check" "$w/a.img" "$w/ref-floppy.img" floppy "$boot" || red 'floppy geometry'
 fsck.fat -n "$w/a.img" > "$w/floppy-fsck" 2>&1 || red 'floppy fsck'
done
echo 'GREEN test-formatsys: /1 /4 /8 /T /N geometry and media match mformat; every volume SPC1 and fsck.fat clean'
# DOS 3.30 NATIVE4T/NATIVE8N refuse before any prompt or disk write.
for switches in '/4 /T:7 /N:7' '/8 /N:9'; do
 prep
 mcopy -i "$w/a.img" "$b/transient_flairtenants.bin" ::KEEP.TXT
 cp "$w/a.img" "$w/conflict-before.img"
 DU_CURRENT_C=1 run 0 "A: $switches" '
N' 4
 printf 'Parameters not compatible\nFormat failure\n' > "$w/conflict.want"
 cmp "$w/conflict.want" "$w/console" || red 'conflicting geometry diagnostic'
 cmp "$w/conflict-before.img" "$w/a.img" || red 'conflicting geometry wrote the disk'
done
# DOS 3.30 NATIVE1 refuses single-sided formatting of the 1.44 MB drive
# before asking for media. The low-capacity /1 geometry above still works.
prep
mcopy -i "$w/a.img" "$b/transient_flairtenants.bin" ::KEEP.TXT
cp "$w/a.img" "$w/one-before.img"
DU_CURRENT_C=1 run 0 'A: /1' '
N' 4
printf 'Parameters not Supported by Drive\nFormat failure\n' > "$w/one.want"
cmp "$w/one.want" "$w/console" || red '/1 high-capacity drive refusal'
cmp "$w/one-before.img" "$w/a.img" || red '/1 high-capacity drive wrote the disk'
# /B protects room for the two SYS files in root slots 0/1. Independent
# mtools reads must see HSR reservations with the source sizes and zero bytes;
# a later SYS fills them without consuming any additional free clusters.
prep
DU_CURRENT_C=1 "$exe" "$w/master.img" "$w/a.img" 0 'A: /B' '
N' 0 > "$w/reserve.console" 2> "$w/reserve.exit" || red '/B reserve'
for f in IO.SYS INITDOS.SYS; do
 mcopy -i "$w/master.img@@32256" "::$f" - > "$w/source-$f"
 mcopy -i "$w/a.img" "::$f" - > "$w/reserved-$f" 2>/dev/null || red '/B reserve'
 bytes=$(wc -c < "$w/source-$f")
 head -c "$bytes" /dev/zero > "$w/zeros"
 cmp "$w/reserved-$f" "$w/zeros" || red '/B reserve bytes'
done
fsck.fat -n "$w/a.img" > "$w/reserve-fsck" 2>&1 || red '/B fsck'
run 1 'A:' '' 0
for f in IO.SYS INITDOS.SYS; do
 mcopy -i "$w/a.img" "::$f" - > "$w/transferred-$f"
 cmp "$w/source-$f" "$w/transferred-$f" || red '/B then SYS'
done
fsck.fat -n "$w/a.img" > "$w/reserve-sys-fsck" 2>&1 || red '/B then SYS fsck'
echo 'GREEN test-formatsys: /B reserves system slots and clusters, SYS fills reservations; fsck.fat clean'
# FORMAT C: /S streams the existing contiguous shipped system in place,
# preserving the bootstrap prefix, with no host-memory-only implementation.
prep
for f in IO.SYS INITDOS.SYS COMMAND.COM; do mcopy -i "$w/master.img@@32256" "::$f" - > "$w/before-$f"; done
run 0 'C: /S' 'BOOT
y
' 0
for f in IO.SYS INITDOS.SYS COMMAND.COM; do
 mcopy -i "$w/master.img@@32256" "::$f" - > "$w/after-$f"
 cmp "$w/before-$f" "$w/after-$f" || red 'FORMAT C /S self transfer'
done
dd if="$w/master.img" of="$w/ours.img" bs=512 skip=63 count=2880 status=none
clean
echo 'GREEN test-formatsys: FORMAT C: /S preserves source bytes in place; original bootstrap prefix retained'
# SYS uses free holes without disturbing an existing third root entry.
prep; run 0 'D:' 'y
' 0
printf 'keep this file' > "$w/keep"
for f in FIRST.TXT SECOND.TXT KEEP.TXT; do mcopy -i "$w/master.img@@2064384" "$w/keep" "::$f"; done
mdel -i "$w/master.img@@2064384" ::FIRST.TXT ::SECOND.TXT
run 1 'D:' '' 0
mcopy -i "$w/master.img@@2064384" ::KEEP.TXT - > "$w/keep-after"
cmp "$w/keep" "$w/keep-after" || red 'SYS unrelated file'
for f in IO.SYS INITDOS.SYS COMMAND.COM; do
 mcopy -i "$w/master.img@@32256" "::$f" - > "$w/ref-$f"
 mcopy -i "$w/master.img@@2064384" "::$f" - > "$w/ours-$f"
 cmp "$w/ref-$f" "$w/ours-$f" || red 'SYS fragmented destination'
done
extract; clean
echo 'GREEN test-formatsys: SYS fills deleted first slots, preserves KEEP.TXT, writes fragmented chains mcopy/fsck.fat accept'
# Repeating /V must not carry the first medium's label to an unlabeled second.
prep
DU_CURRENT_C=1 "$exe" "$w/master.img" "$w/a.img" 0 'A: /V' '
ONE
Y

N' 0 > "$w/repeat.console" 2> "$w/repeat.exit" || red '/V repeat'
fsck.fat -n "$w/a.img" > "$w/repeat-fsck" 2>&1 || red '/V repeat label fsck'
mdir -i "$w/a.img" :: > "$w/repeat-mdir"
grep -q 'has no label' "$w/repeat-mdir" || red '/V repeat label'
echo 'GREEN test-formatsys: Format another Y repeats; an empty second /V clears the first label'
# The report as genuine DOS 3.30 lays it out (format-report-dos33), read as
# the screen shows it: CR returns to column 1, trailing blanks dropped.
g=dos/diskutil/tests/format-report-dos33
screen(){ sed 's/\r$//; s/.*\r//; s/ *$//' "$1" | sed -n '/^Format complete$/,/^Format another (Y\/N)?/p' | sed '$ s/?.$/?/'; }
prep
DISKUTIL_RAW_OUTPUT=1 DU_CURRENT_C=1 "$exe" "$w/master.img" "$w/a.img" 0 'A:' '
N' 0 > "$w/report.console" 2> "$w/report.exit" || red 'FORMAT A: report run'
screen "$w/report.console" > "$w/report.got"
sed '$ s/?.$/?/' "$g/PLAIN.TXT" > "$w/report.want"
cmp "$w/report.want" "$w/report.got" || red 'FORMAT report differs from the DOS 3.30 screen'
prep
DISKUTIL_RAW_OUTPUT=1 DU_CURRENT_C=1 "$exe" "$w/master.img" "$w/a.img" 0 'A: /S /V' '
BUDGET
N' 0 > "$w/sysrep.console" 2> "$w/sysrep.exit" || red 'FORMAT A: /S /V report run'
total=$(sed -n 's/^ *\([0-9]*\) bytes total disk space$/\1/p' "$g/PLAIN.TXT")
free=$(mdir -i "$w/a.img" :: | sed -n '/bytes free/s/[^0-9]//gp')
printf 'Format complete\nSystem transferred\n\nVolume label (11 characters, ENTER for none)? BUDGET\n\n\n%10u bytes total disk space\n%10u bytes used by system\n%10u bytes available on disk\n\nFormat another (Y/N)?\n' \
  "$total" $((total-free)) "$free" > "$w/sysrep.want"
screen "$w/sysrep.console" > "$w/sysrep.got"
cmp "$w/sysrep.want" "$w/sysrep.got" || red 'FORMAT /S /V report differs from the DOS 3.30 layout'
echo 'GREEN test-formatsys: FORMAT report matches the DOS 3.30 screen and layout'
# Audit L041; MS-DOS 3.3 UG p336 (PDF421), DEC-18 source C:. Each missing
# /S file must prompt/retry/cancel before ANY destination writes.
for f in COMMAND.COM IO.SYS INITDOS.SYS; do
 prep
 cp -f "$w/master.img" "$w/retry.img"
 mattrib -i "$w/master.img@@32256" -r -s -h "::$f"
 mdel -i "$w/master.img@@32256" "::$f"
 cp -f "$w/master.img" "$w/missing-before.img"
 "$exe" "$w/master.img" "$w/a.img" 0 'D: /S' "$(printf '\n\003')" 3 > "$w/console" 2> "$w/exit" || red 'missing source message'
 printf 'Insert DOS volume in drive C:\nand strike ENTER when ready\n\nInsert DOS volume in drive C:\nand strike ENTER when ready\n' > "$w/missing.want"
 cmp -s "$w/missing.want" "$w/console" || red 'missing source message'
 cmp -s "$w/missing-before.img" "$w/master.img" || red 'missing source wrote disk'
 # Supply an independently copied complete medium on ENTER. Prove the
 # lookup is repeated and all three files are transferred, not just refused.
 DU_RETRY_SOURCE="$w/retry.img" run 0 'D: /S' '
y
' 0
 grep -qFx 'System transferred' "$w/console" || red 'source retry transfer'
 dd if="$w/retry.img" of="$w/retried.img" bs=512 skip=4032 count=2880 status=none
 fsck.fat -n "$w/retried.img" > "$w/retry-fsck" 2>&1 || red 'source retry filesystem'
 for file in IO.SYS INITDOS.SYS COMMAND.COM; do
  mcopy -i "$w/retry.img@@32256" "::$file" - > "$w/retry-ref"
  mcopy -i "$w/retried.img" "::$file" - > "$w/retry-got"
  cmp -s "$w/retry-ref" "$w/retry-got" || red 'source retry bytes'
 done
done
echo 'GREEN test-formatsys: each missing /S file prompts/retries/cancels without writes; restored source transfers all bytes'
# /B needs only the two system files: missing COMMAND is allowed, while
# a missing system file gets the same source prompt without formatting A:.
prep
mdel -i "$w/master.img@@32256" ::COMMAND.COM
DU_CURRENT_C=1 run 0 'A: /B' '
N' 0
for f in IO.SYS INITDOS.SYS; do
 prep
 mattrib -i "$w/master.img@@32256" -r -s -h "::$f"
 mdel -i "$w/master.img@@32256" "::$f"
 cp -f "$w/a.img" "$w/missing-a-before.img"
 DU_CURRENT_C=1 run 0 'A: /B' "$(printf '\003')" 3
 printf 'Insert DOS volume in drive C:\nand strike ENTER when ready\n' > "$w/missing.want"
 cmp -s "$w/missing.want" "$w/console" || red '/B missing source message'
 cmp -s "$w/missing-a-before.img" "$w/a.img" || red '/B missing source wrote disk'
done
echo 'GREEN test-formatsys: /B needs two system files and uses missing-source prompt'
# Genuine DOS 3.30 (dos33/reference/sys-elsewheresys): system-named files
# beyond slots 0/1 are replaced in slots 0/1, never duplicated.
prep; run 0 'D:' 'y
' 0
for f in FIRST.TXT SECOND.TXT; do mcopy -i "$w/master.img@@2064384" "$w/keep" "::$f"; done
printf 'user io content' > "$w/userio"; printf 'user kernel content' > "$w/userkernel"
mcopy -i "$w/master.img@@2064384" "$w/userio" ::IO.SYS
mcopy -i "$w/master.img@@2064384" "$w/userkernel" ::INITDOS.SYS
mdel -i "$w/master.img@@2064384" ::FIRST.TXT ::SECOND.TXT
run 1 'D:' '' 0
grep -qFx 'System transferred' "$w/console" || red 'SYS elsewhere message'
extract; clean
mdir -a -i "$w/ours.img" :: > "$w/elsewhere-mdir"
[ "$(grep -c '^IO ' "$w/elsewhere-mdir")" -eq 1 ] || { cat "$w/elsewhere-mdir"; red 'SYS duplicated IO.SYS'; }
[ "$(grep -c '^INITDOS ' "$w/elsewhere-mdir")" -eq 1 ] || { cat "$w/elsewhere-mdir"; red 'SYS duplicated INITDOS.SYS'; }
for f in IO.SYS INITDOS.SYS; do
 mcopy -i "$w/master.img@@32256" "::$f" - > "$w/ref-$f"
 mcopy -i "$w/master.img@@2064384" "::$f" - > "$w/ours-$f"
 cmp "$w/ref-$f" "$w/ours-$f" || red 'SYS elsewhere bytes'
done
echo 'GREEN test-formatsys: SYS replaces system files found beyond slots 0/1 without duplicates; fsck.fat clean'
# Genuine DOS 3.30 (dos33/reference/sys-self): SYS refuses its source
# volume with Invalid drive specification and writes nothing. In this
# fixture the source is C: and the current volume is a different disk,
# so the refusal proves source identity, not the current letter.
prep
cp -f "$w/master.img" "$w/master-before.img"
run 1 'C:' '' 4
grep -qFx 'Invalid drive specification' "$w/console" || red 'SYS source volume message'
cmp "$w/master.img" "$w/master-before.img" || red 'SYS source volume writes'
echo 'GREEN test-formatsys: SYS refuses the source volume with no writes'
# During C: activation the legacy boot pair has its forwarder only on
# the running A:. Check SYS on D: and reject the A: source as a target.
prep; run 0 'D:' 'y
' 0
mmove -i "$w/master.img@@32256" ::COMMAND.COM ::FORWARD.COM
mcopy -i "$w/master.img@@32256" ::FORWARD.COM "$w/COMMAND.COM"
mcopy -i "$w/a.img" "$w/COMMAND.COM" ::
run 1 'D:' '' 0
mcopy -i "$w/master.img@@2064384" ::COMMAND.COM - > "$w/transferred-command"
cmp "$w/COMMAND.COM" "$w/transferred-command" || red 'SYS legacy shell bytes'
cp -f "$w/a.img" "$w/a-before.img"
run 1 'A:' '' 4
cmp "$w/a.img" "$w/a-before.img" || red 'SYS legacy shell source writes'
echo 'INITECH_CHECKS 1 failures=0'
