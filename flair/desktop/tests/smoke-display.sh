#!/bin/sh
# VBE Core 2.0 pp. 6, 16-20 and the FLAIR 640x480 hardware contract.
# Use the boot suite's firmware fixtures and the unmodified product loader.
set -eu
export LC_ALL=C INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
out=$(mktemp -d "$PWD/build/flair-display.XXXXXX")
echo "FLAIR display evidence: $out"
export BOOT_REAL_QEMU BOOT_TEST_ROM
BOOT_REAL_QEMU=$(command -v qemu-system-i386)
BOOT_TEST_ROM=$PWD/build/boot/novbe.rom
mkdir "$out/bin"
cp boot/tests/emulator-wrapper.sh "$out/bin/qemu-system-i386"
chmod +x "$out/bin/qemu-system-i386"
mcopy -i build/image/boot.img@@32256 ::AUTOEXEC.BAT "$out/autoexec.bat"
printf 'FLAIR\r\n' >> "$out/autoexec.bat"

failed=0
for emulator in qemu bochs; do
    disk=$out/$emulator.img
    cp build/image/boot.img "$disk"
    mcopy -o -i "$disk@@32256" "$out/autoexec.bat" ::AUTOEXEC.BAT
    set --
    emulator_path=$PATH
    case $emulator in
        qemu) emulator_path=$out/bin:$PATH ;;
        bochs) set -- --vga-ext none ;;
    esac
    rc=0
    PATH=$emulator_path "build/factory/${emulator}_harness" --disk "$disk" "$@" \
        --keys-after SHELL-READY --keys f,l,a,i,r,ret,t,y,p,e,spc,h,e,l,l,o,dot,t,x,t,ret \
        --expect 'Hello from InitechDOS.' --quit-after 'Hello from InitechDOS.' \
        --timeout-ms 15000 --name "$emulator" --out "$out" > "$out/$emulator.report" 2>&1 || rc=$?
    tr -d '\r' < "$out/$emulator.serial" > "$out/$emulator.txt"
    serial=$out/$emulator.txt
    if ! grep -Fqx 'VGA13' "$serial" || ! grep -Fq 'triple_fault=0' "$out/$emulator.report"; then
        echo "ERROR $emulator: no clean VGA13 boot"
        failed=1
    elif [ "$rc" -ne 0 ] ||
         [ "$(grep -Fxc 'FLAIR requires 640x480 VESA graphics.' "$serial")" -ne 2 ] ||
         ! grep -Fxiq 'C:\>flair' "$serial" ||
         ! grep -Fxiq 'C:\>type hello.txt' "$serial" ||
         grep -Eq '^(HALTED|FLAIR-LIVE-READY)$' "$serial"; then
        echo "FAIL $emulator: FLAIR must return to DOS from both AUTOEXEC and the prompt"
        tail -n 12 "$serial"
        failed=1
    else
        echo "ok $emulator: both FLAIR starts refuse VGA13 and DOS still executes TYPE"
    fi
done
exit "$failed"
