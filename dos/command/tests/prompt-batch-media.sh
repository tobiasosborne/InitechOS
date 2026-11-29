#!/bin/sh
set -eu
ref=$1 out=$2 volume=$3
for batch in TCHAIN TEND VISIT FINAL; do
    sed 's/$/\r/' "$ref/$batch.BAT" > "$out/$batch.BAT"
    mcopy -o -i "$volume" "$out/$batch.BAT" ::
done
printf 'previous report\r\n' > "$out/report-seed"
for name in PIPE MORE; do
    mcopy -o -i "$volume" "$out/report-seed" "::$name.OUT"
done
