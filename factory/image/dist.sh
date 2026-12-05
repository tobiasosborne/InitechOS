#!/bin/sh
# GM item 8: the ready-made distribution. One directory, InitechOS/, with
# the two disks, the launcher and the README, and the same directory as a
# reproducible tar file. Nothing in it refers back to the source checkout.
set -eu
cd "$(dirname "$0")/../.."
images=${1:-build/image}
out=${2:-build/dist}
for disk in boot.img data.img; do
    [ -f "$images/$disk" ] || { echo "dist: $images/$disk is missing; run make image" >&2; exit 1; }
done
rm -rf "$out"
mkdir -p "$out/InitechOS"
cp "$images/boot.img" "$images/data.img" README.md LICENSE SOFTWARE-LICENSE-AGREEMENT.md "$out/InitechOS/"
cp factory/image/start.sh "$out/InitechOS/start.sh"
chmod 644 "$out/InitechOS/"*
chmod 755 "$out/InitechOS/start.sh"
# Fixed order, owner and date (the guest clock's 1 March 1992), so the same
# disks give the same bytes.
LC_ALL=C tar -C "$out" --sort=name --format=ustar --owner=0 --group=0 --numeric-owner \
    --mtime=@699440400 -cf "$out/InitechOS.tar" InitechOS
echo "dist: $out/InitechOS.tar"
