#!/bin/sh
# Audit L002: grade the real Finder pixels after each key, before another
# input can repaint them. The mtools fixture fixes both directory names.
set -eu
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
out=$(mktemp -d "$PWD/build/finder-key.XXXXXX")
fail() { echo "FAIL Finder keyboard: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
truncate -s 1474560 "$out/data.img"
mformat -i "$out/data.img" -f 1440 -v KEYS ::
mmd -i "$out/data.img" ::ALPHA ::BETA
cp build/image/boot.img "$out/boot.img"
emulator=qemu
markers=/dev/null
trace=$(
    inject 'kf,kl,ka,ki,kr,kret'; await_marker FLAIR-LIVE-READY
    # The second disk sits below the system disk, at (600,108).
    move_by 280 -132
    inject 'l1,l0'; await_marker 'FINDER-ICON-SELECT name=KEYS'
    inject kctrl-o; await_marker 'drive=A'
    # Root frame (20,40), content origin (26,62), first sprite (74,66).
    move_by -510 -26
    inject 'l1,l0'; await_marker 'name=ALPHA count=1'
    capture before
    inject kright; await_marker 'name=BETA count=1'
    capture arrow
    inject kshift-left; await_marker 'name=ALPHA count=2'
    capture extend
    inject ka; await_marker 'name=ALPHA count=1'
    capture prefix
    inject kctrl-o; await_marker 'FINDER-OPEN-FOLDER name=ALPHA'
    inject kctrl-w; await_marker 'FINDER-CLOSE-WINDOW win=1'
    # The reviewer clicked C: while A:'s window was open. Select All now
    # chooses the window's contents for Ctrl-O, which opens both folders.
    move_by 510 -38
    inject 'l1,l0'; await_marker 'FINDER-ICON-SELECT name=INITECH'
    capture desktop_selected
    inject 'w1100,kb'; await_marker 'name=BETA count=1'
    capture window_typed
    inject 'l1,l0'; await_marker 'FINDER-ICON-SELECT name=INITECH'
    inject kctrl-a; await_marker 'FINDER-SELECT-ALL win=0 n=2'
    capture window_selected
    inject kctrl-o
)
export DESKTOP_SERIAL="$out/keyboard.serial"
build/factory/qemu_harness --disk "$out/boot.img" --disk2 "$out/data.img" \
    --keys-after SHELL-READY --mouse "${trace%,}" --timeout-ms 40000 \
    --expect 'FINDER-OPEN-FOLDER name=BETA' --quit-after 'FINDER-OPEN-FOLDER name=BETA' \
    --name keyboard --out "$out" > "$out/keyboard.stdout" 2> "$out/keyboard.report" ||
    fail 'boot or command trace'

band_rgb() {
    # P6 has width 640, height 480 and three RGB bytes per pixel.
    file=$out/$1.ppm
    [ -f "$file" ] || fail "missing $1 screenshot"
    header=$(($(wc -c < "$file") - 640 * 480 * 3))
    y=${3:-100}
    od -An -v -tu1 -j "$((header + (y * 640 + $2) * 3))" -N 3 "$file" |
        awk '{print $1, $2, $3}'
}
# y=100 is the first scanline of both label bands, above their letters.
black='0 0 0'
[ "$(band_rgb before 90)" = "$black" ] && [ "$(band_rgb before 218)" != "$black" ] ||
    fail 'mouse baseline must highlight ALPHA'
[ "$(band_rgb arrow 90)" != "$black" ] && [ "$(band_rgb arrow 218)" = "$black" ] ||
    fail 'Right must present BETA before the next key'
[ "$(band_rgb extend 90)" = "$black" ] && [ "$(band_rgb extend 218)" = "$black" ] ||
    fail 'Shift-Left must present both selected items'
[ "$(band_rgb prefix 90)" = "$black" ] && [ "$(band_rgb prefix 218)" != "$black" ] ||
    fail 'type-ahead must present ALPHA before Open'
[ "$(band_rgb window_typed 600 65)" != "$black" ] &&
    [ "$(band_rgb window_typed 218)" = "$black" ] ||
    fail 'type-ahead must transfer the visible selection from C: to BETA'
[ "$(band_rgb desktop_selected 600 65)" = "$black" ] &&
    [ "$(band_rgb window_selected 600 65)" != "$black" ] &&
    [ "$(band_rgb window_selected 90)" = "$black" ] &&
    [ "$(band_rgb window_selected 218)" = "$black" ] ||
    fail 'Ctrl-A must transfer the visible selection from C: to the A: window'
grep -Fx 'FINDER-OPEN-COUNT n=2' "$out/keyboard.serial" >/dev/null ||
    fail 'Ctrl-O must open both selected A: folders'
grep -F 'triple_fault=0' "$out/keyboard.report" >/dev/null || fail 'CPU fault verdict'
echo "ok Finder keyboard: arrows and type-ahead paint the selection, Ctrl-O opens it after typing or Select All ($out)"
