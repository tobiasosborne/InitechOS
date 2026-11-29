#!/bin/sh
# Informational comparison with the retained legacy desktop.
set -eu
cd "$(dirname "$0")/.."
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C
legacy=${LEGACY_TREE:-$HOME/Projects/InitechOS-legacy}
mkdir -p build/desktop-parity
out=$(mktemp -d "$PWD/build/desktop-parity/run.XXXXXX")
echo "Desktop parity evidence: $out"
sh factory/tests/desktop-capture.sh "$out/product"
cp "$legacy/build/flair_data.img" "$out/legacy-data.img"
build/factory/qemu_harness --disk "$legacy/build/flair_tenants_interactive.img" \
 --disk2 "$out/legacy-data.img" --expect FLAIR-LIVE-READY --quit-after 'FLAIR-CLOCK 9:00 am' \
 --screendump --screendump-after 'FLAIR-CLOCK 9:00 am' \
 --timeout-ms "${LEGACY_SMOKE_TIMEOUT_MS:-${DESKTOP_SMOKE_TIMEOUT_MS:-15000}}" \
 --name legacy --out "$out" > "$out/legacy.stdout" 2> "$out/legacy.report"
build/factory/pixels-desktop --informational "$out/legacy.ppm" "$out/product/desktop.ppm"
