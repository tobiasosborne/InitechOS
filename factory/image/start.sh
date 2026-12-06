#!/bin/sh
# InitechOS workstation launcher.
#
#   sh start.sh          start the workstation under QEMU
#   sh start.sh bochs    start the workstation under Bochs
#
# The distribution disks boot.img and data.img are never written. The
# first start copies them to user-disks/, and every later start, under
# either emulator, uses that working pair. To begin again from the
# distribution, stop the workstation and rename user-disks/.
set -eu

emulator=${1:-qemu}
[ $# -eq 0 ] || shift
# The masters directory defaults to the one holding this file, and the
# working pair is kept beside it.
masters=${INITECH_MASTERS:-$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)}
home=${INITECH_HOME:-$masters}
disks=$home/user-disks
# The workstation's COM1 is not connected. To see what the system writes
# there, name a QEMU character device in INITECH_SERIAL, such as stdio.
serial=${INITECH_SERIAL:-null}
# The guest clock starts on 1 March 1992, 09:00 UTC.
rtc_start=1992-03-01T09:00:00
rtc_time0=699440400

case $emulator in
    qemu|bochs) ;;
    *) echo "usage: sh start.sh [qemu|bochs]" >&2; exit 2;;
esac

# One session at a time per working pair. Lock the directory that holds
# it, so the pair itself can be renamed away while the system is stopped.
exec 9<"$home"
flock -n 9 || { echo 'InitechOS: a session is already running in this directory.' >&2; exit 1; }

if [ ! -e "$disks" ] && [ ! -L "$disks" ]; then
    for disk in boot.img data.img; do
        [ -f "$masters/$disk" ] || { echo "InitechOS: the distribution disk $masters/$disk is missing." >&2; exit 1; }
    done
    stage=$(mktemp -d "$home/.user-disks.XXXXXX")
    trap 'rm -rf "$stage"' EXIT
    trap 'exit 1' HUP INT TERM
    cp "$masters/boot.img" "$masters/data.img" "$stage/"
    # Publish the pair in one rename on the same filesystem.
    mv -nT "$stage" "$disks"
    if [ -d "$stage" ]; then
        echo "InitechOS: $disks appeared during preparation. Start again to use it." >&2
        exit 1
    fi
    trap - EXIT HUP INT TERM
fi

boot=$disks/boot.img
data=$disks/data.img
if [ -L "$disks" ] || [ -L "$boot" ] || [ -L "$data" ] ||
   [ ! -f "$boot" ] || [ ! -f "$data" ]; then
    echo "InitechOS: $disks must contain a working pair of boot.img and data.img." >&2
    exit 1
fi

case $emulator in
    qemu)
        qemu-system-i386 -m 8 -machine acpi=off -cpu 486 \
            -drive "file=$boot,format=raw,index=0" -drive "file=$data,format=raw,index=1" \
            -rtc "base=$rtc_start,clock=vm" -serial "$serial" -no-reboot "$@"
        ;;
    bochs)
        # Bochs addresses both disks with 2 heads and 32 sectors per track.
        cylinders() {
            size=$(wc -c < "$1")
            [ $((size % 32768)) -eq 0 ] || { echo "InitechOS: $1 is not a whole number of cylinders." >&2; exit 1; }
            echo $((size / 32768))
        }
        boot_cylinders=$(cylinders "$boot")
        data_cylinders=$(cylinders "$data")
        config=$(mktemp -d "${TMPDIR:-/tmp}/initechos.XXXXXX")
        trap 'rm -rf "$config"' EXIT
        trap 'exit 1' HUP INT TERM
        cat > "$config/bochsrc" <<EOF
romimage: file=/usr/share/bochs/BIOS-bochs-legacy
vgaromimage: file=/usr/share/bochs/VGABIOS-lgpl-latest
megs: 8
vga: extension=vbe
cpu: model=pentium, ips=50000000
ata0-master: type=disk, path="$boot", mode=flat, cylinders=$boot_cylinders, heads=2, spt=32
ata0-slave: type=disk, path="$data", mode=flat, cylinders=$data_cylinders, heads=2, spt=32
boot: disk
clock: sync=realtime, time0=$rtc_time0, rtc_sync=1
mouse: type=ps2, enabled=0
sound: driver=dummy
EOF
        # Builds with the internal debugger stop at its prompt; continue.
        echo c > "$config/continue"
        # Bochs reads time0 as local time and converts a time the guest
        # sets with mktime(); a zone that is UTC both summer and winter keeps
        # both at the 09:00 UTC that QEMU is given.
        TZ=UTC0UTD0,M3.5.0,M10.5.0 bochs -q -f "$config/bochsrc" -rc "$config/continue" "$@"
        ;;
esac
