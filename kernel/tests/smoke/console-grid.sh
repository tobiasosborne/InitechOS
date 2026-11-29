#!/bin/sh
set -eu
root=$1
parent=$2
cd "$root"
mkdir -p "$parent"
out=$(mktemp -d "$parent/run.XXXXXX")
printf 'Console grid evidence: %s\n' "$out"
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
export LC_ALL=C TZ=UTC SOURCE_DATE_EPOCH=315532800
. factory/image/test-media.sh
media_prepare "${FACTORY_MEDIA_PAIR:-canonical}" with-data "$out"
printf '@ECHO OFF\r\nGRID\r\n' > "$out/AUTOEXEC.BAT"
mcopy -o -i "$media_work" "$out/AUTOEXEC.BAT" "$parent/GRID.COM" ::/
# The marker is printed on the last row, away from the checked columns.
marker=CONSOLE-GRID-READY
if ! media_run qemu build/factory/qemu_harness \
    --out "$out" --name grid --timeout-ms 30000 --expect "$marker" \
    --quit-after "$marker" --screendump --screendump-after "$marker" \
    > "$out/driver.log" 2>&1; then
    cat "$out/driver.log"
    exit 1
fi
"$parent/check" "$out/grid.ppm"
