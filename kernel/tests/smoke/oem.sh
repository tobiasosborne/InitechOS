#!/bin/sh
# Genuine disk client checks the OEM gate and restarts through its public call.
set -eu
root=$(cd "$1" && pwd)
mkdir -p "$2"
parent=$(cd "$2" && pwd)
out=$(mktemp -d "$parent/run.XXXXXX")
echo "OEM smoke evidence: $out"
cd "$root"
. factory/image/test-media.sh
export LC_ALL=C TZ=UTC SOURCE_DATE_EPOCH=315532800 INITECH_QMP_STDIO=1 INITECH_TEST_RAM_MB=8
nasm -f bin kernel/tests/programs/oem_program.asm -o "$out/OEM.COM"
awk 'BEGIN {for(i=0;i<2000;i++)printf "%c%c",90,46;printf "%c%c",3,11}' > "$out/expected.bin"
awk 'BEGIN {for(i=0;i<4002;i++)printf "%c",165}' > "$out/retired.bin"
for emu in qemu bochs; do
 dir=$out/$emu
 mkdir -p "$dir"
 media_prepare alone "$dir"
 mcopy -o -i "$media_work" "$out/OEM.COM" ::OEM.COM
 printf '@ECHO OFF\r\nOEM\r\n' > "$dir/AUTOEXEC.BAT"
 mcopy -o -i "$media_work" "$dir/AUTOEXEC.BAT" ::AUTOEXEC.BAT
 media_run "$emu" "build/factory/${emu}_harness" \
  --out "$dir" --name result --allow-reboot --expect OEM-END \
  --quit-after OEM-END --timeout-ms 60000 > "$dir/driver.log" 2>&1
 tr -d '\r' < "$dir/result.serial" > "$dir/transcript"
 grep -Fx CLOSE3-OK "$dir/transcript"
 grep -Fx OEM-CHECKS-OK "$dir/transcript"
 grep -Fx OEM-RESTART-OK "$dir/transcript"
 if grep -E 'OEM-FAIL|PANIC|RESTART-FAILED' "$dir/transcript"; then exit 1; fi
 test "$(grep -c '^SHELL-READY' "$dir/transcript")" -ge 2
 grep -F triple_fault=0 "$dir/driver.log"
 media_readback "$emu" "$dir/driver.log"
 mcopy -o -i "$media_volume" ::PAGE.BIN "$dir/page.bin"
 cmp "$out/expected.bin" "$dir/page.bin"
 mcopy -o -i "$media_volume" ::RETIRED.BIN "$dir/retired.bin"
 cmp "$out/retired.bin" "$dir/retired.bin" || { echo "FAIL $emu: INT 39h still serves the console page"; exit 1; }
 echo "ok $emu OEM: summary, exact page payload, restore/update, INT 39h retired, actual restart"
done
