#!/bin/sh
# A program's divide fault ends the program, not the machine (initech-ui9gw).
# AUTOEXEC runs DIVZ (no INT 0 handler of its own), HOOK (its own handler)
# and DIVZ again. The console lines must match the real DOS 3.30 capture
# kernel/tests/fixtures/divide33/prompt.txt lines 2-4 for each DIVZ, and the
# batch goes on after each, with no Terminate batch job question
# (batch.txt), on QEMU and Bochs. A line typed at the prompt
# afterwards must still run: the keyboard and timer are live. Red before:
# PANIC vec=00. XPROBE then runs DIVP (DIVZ built for a nested EXEC) by
# AH=4Bh and prints AH=4Dh; its lines must match exec.txt lines 2-6, type 1
# (initech-gct80; red before: 4D=0000).
set -eu
top=$1
out=$2
cd "$top"
. factory/image/test-media.sh
mkdir -p "$out"
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
export SOURCE_DATE_EPOCH=315532800 TZ=UTC LC_ALL=C
boot=${DIVIDE_BOOT:-build/image/boot.img}
capture=kernel/tests/fixtures/divide33/prompt.txt
failures=0
for emu in qemu bochs; do
    work=$out/$emu
    mkdir -p "$work"
    media_prepare alone "$work" build/image "$boot"
    mcopy -o -i "$media_work" build/kernel/smoke/divide/DIVZ.COM ::DIVZ.COM
    mcopy -o -i "$media_work" build/kernel/smoke/divide/HOOK.COM ::HOOK.COM
    mcopy -o -i "$media_work" build/kernel/smoke/divide/DIVP.COM ::DIVP.COM
    mcopy -o -i "$media_work" build/kernel/smoke/divide/XPROBE.COM ::XPROBE.COM
    printf '@ECHO OFF\r\nECHO DIVIDE-START\r\nDIVZ\r\nECHO AFTER-DIVZ\r\nHOOK\r\nDIVZ\r\nXPROBE\r\nECHO DIVIDE-DONE\r\n' \
        > "$work/AUTOEXEC.BAT"
    mcopy -o -i "$media_work" "$work/AUTOEXEC.BAT" ::AUTOEXEC.BAT
    { echo DIVIDE-START; sed -n '2,4{s/\r$//;p;}' "$capture"; echo AFTER-DIVZ; echo BEFORE; echo HOOKED
      sed -n '2,4{s/\r$//;p;}' "$capture"
      sed -n '2,6{s/\r$//;p;}' kernel/tests/fixtures/divide33/exec.txt; echo DIVIDE-DONE; } > "$work/expected"
    set -- --disk "$media_boot"
    if [ "$emu" = qemu ]; then set -- "$@" --boot-rw; fi
    if ! timeout 60 "build/factory/${emu}_harness" "$@" \
        --keys-after DIVIDE-DONE --keys "x,ret" --expect "Bad command or file name" \
        --quit-after "Bad command or file name" --timeout-ms 30000 \
        --name run --out "$work" > "$work/stdout" 2> "$work/report"; then
        cat "$work/report"; echo "RED DIVIDE $emu transport/completion"; failures=$((failures+1))
    fi
    tr -d '\r' < "$work/run.serial" | sed -n '/^DIVIDE-START$/,/^DIVIDE-DONE$/p' > "$work/actual"
    if ! cmp -s "$work/expected" "$work/actual" || grep -F PANIC "$work/run.serial"; then
        diff "$work/expected" "$work/actual" || :
        echo "RED DIVIDE $emu console lines vs DOS 3.30 capture"; failures=$((failures+1))
    fi
    if ! grep -F triple_fault=0 "$work/report" >/dev/null; then
        cat "$work/report"; echo "RED DIVIDE $emu CPU fault"; failures=$((failures+1))
    fi
done
echo "DIVIDE SMOKE: 2 emulators, $failures failures"
test "$failures" -eq 0
