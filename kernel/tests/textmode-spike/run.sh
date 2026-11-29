#!/bin/sh
# Run from the repository root after make -j16 image.
set -eu
export LC_ALL=C INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
out=$(mktemp -d /tmp/tmspike.XXXXXX)
printf 'VGA spike evidence %s\n' "$out"

make -s -C boot "$PWD/build/boot/indexed.rom"
nasm -f elf32 kernel/tests/textmode-spike/thunk.asm -o "$out/thunk.o"
gcc -m32 -march=i386 -std=c11 -Os -ffreestanding -fno-pic -fno-stack-protector \
    -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Ikernel/include \
    -c kernel/tests/textmode-spike/prompt.c -o "$out/prompt.o"
# Match the product composition and insert only the spike's prompt hooks.
ld -m elf_i386 --build-id=none -T kernel/kernel.ld -o "$out/probe.elf" \
    $(make -s -C kernel object-list) \
    build/dos/command-resident.o build/dos/batch.o build/dos/env.o \
    "$out/thunk.o" "$out/prompt.o" --wrap=startup --wrap=kbd_getchar --wrap=console_cursor_wait \
    --start-group --whole-archive build/flair/desktop/libdesktop.a \
    build/flair/libflair.a --no-whole-archive build/flair/region/target/region.o --end-group
objcopy -O binary "$out/probe.elf" "$out/INITDOS.SYS"

cp build/image/c.img "$out/master.img"
volume=$out/master.img@@32256
mattrib -i "$volume" -r ::INITDOS.SYS
mcopy -o -i "$volume" "$out/INITDOS.SYS" ::INITDOS.SYS
mattrib -i "$volume" +h +s +r -a ::INITDOS.SYS
ata_line='ATA probe sector 36C28BAD'
printf '%s\r\n' "$ata_line" > "$out/VGAPROBE.TXT"
mcopy -i "$volume" "$out/VGAPROBE.TXT" ::VGAPROBE.TXT

# The factory wrapper limits QEMU's mode list to 0101h. Bochs' unmodified
# VGA ROM already offers that indexed mode as the preferred 640x480 LFB.
mkdir "$out/bin"
cp boot/tests/emulator-wrapper.sh "$out/bin/qemu-system-i386"
chmod +x "$out/bin/qemu-system-i386"
export BOOT_REAL_QEMU BOOT_TEST_ROM
BOOT_REAL_QEMU=$(command -v qemu-system-i386)
BOOT_TEST_ROM=$PWD/build/boot/indexed.rom
export PATH="$out/bin:$PATH"

cycles=ctrl-t,ctrl-g
n=1
while [ "$n" -lt 20 ]; do
    cycles=$cycles,ctrl-t,ctrl-g
    n=$((n + 1))
done
type_file=t,y,p,e,spc,v,g,a,p,r,o,b,e,dot,t,x,t,ret
first='VGA-PIT ticks='
second='VGA-MOUSE seq='
for emulator in ${EMULATORS:-qemu bochs}; do
    for view in ${VIEWS:-graphics text}; do
        name=$emulator-$view
        # Each Bochs termination can leave a lock on the writable ATA slave.
        cp build/image/a-data.img "$out/$name-data.img"
        set -- "--disk" "$out/master.img" "--disk2" "$out/$name-data.img" \
            --keys-after SHELL-READY --timeout-ms 45000 --name "$name" --out "$out"
        case $emulator in
            qemu)
                trace="kctrl-u,w200,kctrl-u,$(printf '%s' "$type_file" | sed 's/[^,][^,]*/k&/g'),w300,m18:5,w300,m-7:12,w300"
                marker='VGA-MOUSE seq=2'
                if [ "$view" = text ]; then
                    trace=$trace,kctrl-t,w300
                    marker='VGA-TEXT mode=03'
                    set -- "$@" --screendump-after-count 21
                fi
                set -- "$@" --keys "$cycles" --mouse "$trace" \
                    --expect "$ata_line" --screendump --screendump-after "$marker" ;;
            bochs)
                trace="ctrl-u,w200,ctrl-u,$type_file,w300,m18:5,w300,m-7:12,w300"
                if [ "$view" = text ]; then trace=$trace,ctrl-t,w300; fi
                set -- "$@" --keys "$cycles,$trace" --expect "$ata_line" \
                    --screendump-after "$ata_line" ;;
        esac
        rc=0
        "build/factory/${emulator}_harness" "$@" > "$out/$name.out" 2> "$out/$name.report" || rc=$?
        cat "$out/$name.report"
        tr -d '\r' < "$out/$name.serial" > "$out/$name.txt"
        if [ "$view" = text ]; then want_text=21; else want_text=20; fi
        awk -v nt="$want_text" -v ata="$ata_line" -v pit="$first" -v mouse="$second" '
            $0 == "VGA-TEXT mode=03" && t++ != g { bad = 1 }
            /^VGA-GRAPHICS mode=4101 reply=/ && ++g != t { bad = 1 }
            /^VGA-BAD|^PANIC/ { bad = 1 }
            index($0, pit) == 1 && g == 20 { tick[++n] = substr($0, length(pit) + 1) + 0 }
            index($0, mouse) == 1 && g == 20 && / dx=18 dy=-5 buttons=0$/ { move = 1 }
            index($0, mouse) == 1 && g == 20 && / dx=-7 dy=-12 buttons=0$/ && move { motion = 1 }
            $0 == ata && g == 20 { readback++ }
            END { exit (bad || t != nt || g != 20 || n != 2 || tick[2] <= tick[1] ||
                        !motion || readback != 1) }
        ' "$out/$name.txt"
        if [ "$emulator-$view" = bochs-text ] && [ "$rc" -eq 1 ]; then
            # RFB survives; the factory's separate BMP click assumes 640 pixels.
            grep -q 'screendump_ok=1 rfb=720x530 .* rfb_error=(none)' "$out/$name.report"
            grep -q 'snapshot_ok=0 snapshot_tries=1' "$out/$name.report"
            grep -q 'triple_fault=0' "$out/$name.report"
            test -s "$out/$name.rfb.ppm"
            printf '%s\n' 'Bochs mode-3 RFB captured; factory BMP snapshot failed.'
        else
            [ "$rc" -eq 0 ]
        fi
        if [ "$emulator" = qemu ]; then
            # The two cold-start resets precede stage2. The entire runtime
            # session must have no further reset, exception cascade or error.
            grep -q 'triple_fault=0 cpu_reset=2 guest_errors=0' "$out/$name.report"
        fi
    done
done
