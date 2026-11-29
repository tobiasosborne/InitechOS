#!/bin/sh
# Mint the installed INITECH C: master and the optional DATA A: slave.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build/image
work=$(mktemp -d build/image/mint.XXXXXX)
trap 'rm -rf "$work"' EXIT HUP INT TERM
export SOURCE_DATE_EPOCH=315532800 TZ=UTC LC_ALL=C MTOOLS_SKIP_CHECK=1

# The closed working-volume manifest names the installed component artifacts.
mkdir "$work/tree"
while read -r source destination rest; do
 case "$source" in ""|\#*) continue;; esac
 test -z "$rest"
 test -f "$source" || { echo "image: $source (for $destination) is missing" >&2; exit 1; }
 mkdir -p "$work/tree/$(dirname "$destination")"
 cp "$source" "$work/tree/$destination"
done < system/working-volume.list
find "$work/tree" -exec touch -d '@315532800' {} +
sh factory/image/mk_system_c.sh "$work/boot.img" build/boot/mbr.bin build/boot/stage2.bin \
 build/boot/IO.SYS "${SYSTEM_IMAGE:-build/system/INITDOS.SYS}" build/factory/boot_system "$work/tree"

truncate -s 1474560 "$work/data.img"
mformat -i "$work/data.img" -f 1440 -N 0x44415441 -v DATA ::
sh system/install-data.sh "$work/data.img"
sh factory/image/c-disk-check.sh "$work"
mv -f "$work/boot.img" "$work/data.img" build/image/
# Retire the staged outputs in existing build trees on the first rebuild.
rm -f build/image/c.img build/image/a-data.img
