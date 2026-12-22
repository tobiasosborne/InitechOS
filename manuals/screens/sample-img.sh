#!/bin/sh
# sample-img.sh -- make the Sample Programs and Utilities diskette's image.
# Usage: sample-img.sh <disk dir> <image>
# <disk dir> is ibase-tools.sh's <work dir>/disk. The image is a 1.44 MB FAT12
# volume labelled SAMPLES with the files in name order, dated 1 March 1992.
set -eu
export LC_ALL=C TZ=UTC MTOOLS_SKIP_CHECK=1
dd if=/dev/zero of="$2" bs=512 count=2880 status=none
SOURCE_DATE_EPOCH=$(date -d "1992-03-01 08:00" +%s) \
    mformat -i "$2" -f 1440 -N 19920301 -v SAMPLES :: < /dev/null
for f in "$1"/*; do
    touch -d "1992-03-01 08:00" "$f"
    mcopy -m -i "$2" "$f" "::$(basename "$f")" < /dev/null
done
