#!/bin/sh
# GM2 immutable FAT16 volume, reached through the shipped DOS programs.
# All fixtures are disk data, never a kernel scenario. mtools is the oracle.
set -eu
root=$(realpath "${1:?root}")
out=${2:-$root/build/dos/smoke-fat16}
mkdir -p "$out"
out=$(realpath "$out")
cd "$root"
. factory/image/test-media.sh
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 SOURCE_DATE_EPOCH=315532800 TZ=UTC LC_ALL=C
fail(){ echo "FAIL FAT16 smoke: $*" >&2;exit 1; }
truncate -s $((16384*512)) "$out/import.img"
mformat -i "$out/import.img" -T 16384 -c 1 -h 16 -s 63 -H 20160 -N 0x494e4954 -v IMPORT ::
printf 'Imported accounts\r\n' > "$out/expected"
mcopy -i "$out/import.img" "$out/expected" ::KEEP.TXT
mmd -i "$out/import.img" ::SUB
mcopy -i "$out/import.img" "$out/expected" ::SUB/NESTED.TXT
mdir -a -b -i "$out/import.img" :: > "$out/before.list"
cat > "$out/session.bat" <<'BAT'
@ECHO OFF
PATH C:\
ECHO FAT16-BEGIN
DIR D:
TYPE D:\KEEP.TXT
TYPE D:\SUB\NESTED.TXT
CHKDSK D:
ECHO REFUSE-FORMAT
FORMAT D:
ECHO REFUSE-SYS
SYS D:
ECHO REFUSE-LABEL
LABEL D:CHANGED
ECHO REFUSE-CHKDSK
CHKDSK D: /F
ECHO REFUSE-DISKCOPY
DISKCOPY D: D:
ECHO REFUSE-DISKCOMP
DISKCOMP D: D:
ECHO REFUSE-COPY
COPY D:\KEEP.TXT D:\NEW.TXT
ECHO REFUSE-ATTRIB
ATTRIB +R D:\KEEP.TXT
ECHO REFUSE-DEL
DEL D:\KEEP.TXT
ECHO REFUSE-REN
REN D:\KEEP.TXT LOST.TXT
ECHO REFUSE-MD
MD D:\NEW
ECHO REFUSE-FDISK
FDISK <C:\FDKEYS.TXT
IF ERRORLEVEL 1 ECHO FAT16-BAD-FDISK-STATUS
BAT
for cpu in ${DOS_POLICY_EMULATORS:-qemu bochs}; do
 for attachment in alone with-data; do
 run=$out/$cpu-$attachment
 mkdir -p "$run"
 media_prepare "$attachment" "$run"
 truncate -s $((40320*512)) "$media_boot"
 printf 'label: dos\nunit: sectors\nstart=63,size=16384,type=1,bootable\nstart=20160,size=16384,type=4\n' | sfdisk --no-reread --no-tell-kernel "$media_boot" > "$run/sfdisk.log" 2>&1
 dd if="$out/import.img" of="$media_boot" bs=512 seek=20160 conv=notrunc status=none
 {
  cat "$out/session.bat"
  if [ "$attachment" = with-data ]; then printf 'COPY D:\\KEEP.TXT A:\\OUT.TXT\n'; fi
  if [ "${DOS_POLICY_WRITE_CONTROL:-0}" = 1 ]; then printf 'ECHO changed>C:\\CONTROL.TXT\n'; fi
  printf 'ECHO FAT16-DONE\n'
 } | sed 's/$/\r/' > "$run/AUTOEXEC.BAT"
 mcopy -o -i "$media_work" "$run/AUTOEXEC.BAT" ::AUTOEXEC.BAT
 # FDISK's keys: Display, Delete (refused on the system disk), ESC to DOS.
 printf '4\r\0333\r\033\033' > "$run/FDKEYS.TXT"
 mcopy -o -i "$media_work" "$run/FDKEYS.TXT" ::FDKEYS.TXT
 cp "$media_boot" "$run/before.img"
 if ! media_run "$cpu" "build/factory/${cpu}_harness" \
  --expect FAT16-DONE --quit-after FAT16-DONE --timeout-ms "${DOS_POLICY_TIMEOUT_MS:-90000}" \
  --out "$run" --name policy > "$run/stdout" 2> "$run/report";then cat "$run/report";fail "$cpu transport";fi
 tr -d '\r' < "$run/policy.serial" > "$run/text"
 grep -Fx "[$cpu] OK=1" "$run/report" >/dev/null || grep -Fx '[harness] OK=1' "$run/report" >/dev/null || fail "$cpu incomplete transport"
 grep -F 'bytes total disk space' "$run/text" >/dev/null || fail "$cpu plain CHKDSK report"
 grep -Fx 'Imported accounts' "$run/text" >/dev/null || fail "$cpu TYPE"
 # Each maintenance command has its own delimited refusal, so one diagnostic
 # cannot hide a skipped utility.
 for command in FORMAT SYS LABEL CHKDSK DISKCOPY DISKCOMP;do
  awk -v mark="REFUSE-$command" '$0==mark{p=1;next} p&&/^REFUSE-|^FAT16-/{exit} p{print}' "$run/text" > "$run/$command.txt"
  grep -Fx 'Write protect error writing drive D:' "$run/$command.txt" >/dev/null || fail "$cpu $command refusal"
 done
 # FDISK shows the running physical disk and refuses to change it (operator
 # 2026-12-06, initech-q0kg7). The separate test-fat16-utilities host case
 # reaches the MBR write guard.
 grep -Fx 'Display Partition Information' "$run/text" >/dev/null || fail "$cpu FDISK partition data"
 grep -Fx 'Cannot use FDISK on the system disk' "$run/text" >/dev/null || fail "$cpu FDISK refusal"
 if grep -E 'FAT16-BAD-FDISK-STATUS' "$run/text"; then fail "$cpu FDISK running-disk guard"; fi
 for command in ATTRIB DEL;do
  awk -v mark="REFUSE-$command" '$0==mark{p=1;next} p&&/^REFUSE-|^FAT16-/{exit} p{print}' "$run/text" > "$run/$command.txt"
  grep -F 'Access denied' "$run/$command.txt" >/dev/null || fail "$cpu $command file refusal"
 done
 # Existing command diagnostics use their captured rows. COPY reports a
 # refused CREAT as DOS 3.30 does (dos33/reference/copy-messages s08).
 for spec in "COPY|File creation error" "REN|Duplicate file name" "MD|Unable to create directory";do
  command=${spec%%|*};message=${spec#*|}
  awk -v mark="REFUSE-$command" '$0==mark{p=1;next} p&&/^REFUSE-|^FAT16-/{exit} p{print}' "$run/text" > "$run/$command.txt"
  grep -F "$message" "$run/$command.txt" >/dev/null || fail "$cpu $command refusal"
 done
 media_readback "$cpu" "$run/report"
 cmp "$run/before.img" "$media_written" || fail "$cpu whole physical image changed"
 dd if="$media_written" of="$run/after.img" bs=512 skip=20160 count=16384 status=none
 cmp "$out/import.img" "$run/after.img" || fail "$cpu volume changed"
 mdir -a -b -i "$run/after.img" :: > "$run/after.list"
 cmp "$out/before.list" "$run/after.list" || fail "$cpu inventory changed"
 mtype -i "$run/after.img" ::KEEP.TXT > "$run/keep"
 mtype -i "$run/after.img" ::SUB/NESTED.TXT > "$run/nested"
 for file in keep nested;do cmp "$out/expected" "$run/$file" || fail "$cpu $file bytes";done
 if [ "$attachment" = with-data ]; then
  mtype -i "$media_data" ::OUT.TXT > "$run/copied"
  cmp "$out/expected" "$run/copied" || fail "$cpu copy-out bytes"
 fi
 echo "GREEN FAT16 $cpu $attachment: DOS access, six write refusals, FDISK guard, five file refusals and whole-image identity"
 done
done
