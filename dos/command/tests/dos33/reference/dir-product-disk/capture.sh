#!/bin/sh
# Genuine DOS 3.30 DIR on the product's own C: (initech-qypj7).
#   sh capture.sh DOS330-MEDIA PRODUCT-BOOT-IMG NEW-OUT [REFERENCE-DIR]
# REFERENCE-DIR (default: this one) holds the DIRS.TXT and PAUSE.TXT to match.
set -eu
here=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../../../../.." && pwd)
media=$1 product=$2 out=$3 reference=${4:-$here}
[ ! -e "$out" ] || { echo 'capture directory already exists' >&2; exit 2; }
[ "$(sha256sum "$media" | cut -d ' ' -f1)" = 3612b044c7c1c0160768a26e18c2c7e2d68ecd67b375aae9f5ec43bb8548cc30 ]
mkdir -p "$out"; out=$(realpath "$out")
cp "$media" "$out/boot.img"; cp "$product" "$out/fixed.img"
mcopy -o -i "$out/boot.img" "$here/AUTOEXEC.BAT" ::AUTOEXEC.BAT
printf 'wait  key \nshot pause\nkey ret\nwait PAUSE-DONE\nshot after\nend\n' > "$out/steps"
sed 's/i<80/i<400/' "$root/goldens/dataloss/drive.c" > "$out/drive.c"
cc -std=c11 -O2 -Wall -Wextra -Werror "$out/drive.c" -o "$out/drive"
"$out/drive" "$out" "$out/boot.img" - "$out/fixed.img" "$out/steps"
mcopy -o -i "$out/fixed.img@@32256" ::DIRS.TXT "$out/DIRS.TXT"
cmp "$reference/DIRS.TXT" "$out/DIRS.TXT"
cmp "$reference/PAUSE.TXT" "$out/pause.txt"
