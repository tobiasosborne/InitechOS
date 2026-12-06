#!/bin/sh
# i123-forecast.sh -- replay the Initech 123 Setting Up and Tutorial
# exercises on the shipped image (initech-ipu5, GOLDEN-MASTER item 8).
#
# Boots build/image/boot.img with data.img attached, starts FLAIR, opens
# 123.EXE from APPS and types the book's keystrokes: A First Calculation,
# then the sales forecast through FC27, FC28 and the retrieve of FC27. The
# displayed rows come from the guest's serial drawing trace; the saved
# worksheets are read back off the disk by the independent Lotus reader
# (lotus123-decomp tools/wk1_ref.py).
#
# Usage, from the top of a built checkout: sh manuals/screens/i123-forecast.sh OUT
# OUT receives the serial trace, the .WK1 files and their readbacks.
set -eu
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
fail() { echo "FAIL Initech 123 tutorial replay: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
emulator=qemu name=forecast markers=$out/$name.markers
: > "$markers"

# type TEXT: one key token per character of a worksheet entry.
type_text() {
    printf '%s\n' "$1" | fold -w1 | while IFS= read -r c; do
        case $c in
            [a-z0-9]) printf 'k%s,' "$c" ;;
            [A-Z]) printf 'kshift-%s,' "$(printf '%s\n' "$c" | tr A-Z a-z)" ;;
            ' ') printf 'kspc,' ;;
            .) printf 'kdot,' ;;  ,) printf 'kcomma,' ;;
            +) printf 'kshift-equal,' ;;  =) printf 'kequal,' ;;
            '*') printf 'kshift-8,' ;;  '(') printf 'kshift-9,' ;;
            ')') printf 'kshift-0,' ;;  '$') printf 'kshift-4,' ;;
            @) printf 'kshift-2,' ;;  '>') printf 'kshift-dot,' ;;
            '"') printf 'kshift-apostrophe,' ;;  /) printf 'kslash,' ;;
            *) echo "unsupported character $c" >&2; exit 1 ;;
        esac
    done
}
key() { inject "$1"; inject w150; }
paced() { type_text "$1" | sed 's/,/,w100,/g'; }
enter() { inject "$(paced "$1")kret,w300"; }
goto() { inject "kf5,w100"; enter "$1"; }
cmd() { inject "kslash,w100,$(paced "$1")"; }
at() { goto "$1"; enter "$2"; }
copy() { cmd c; enter "$1"; enter "$2"; }

boot=$out/boot.img data=$out/data.img
cp build/image/boot.img "$boot"
cp build/image/data.img "$data"
app_entries=$(mdir -b -i "$boot@@32256" ::APPS)
trace=$(
    start_flair
    open_volume; inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
    launch_app 123.EXE
    inject w1500
    # Setting Up, A First Calculation.
    enter 100
    at B1 '+A1*2'
    at A1 125
    inject w500
    cmd wey; inject w500
    # Tutorial, Enter the Assumptions.
    cmd wgc; enter 10
    at A1 'Sales Forecast'
    at A3 Growth;  at B3 .05
    at A6 North;   at B6 1200
    at A7 South;   at B7 950
    at A8 East;    at B8 1430
    at A9 West;    at B9 780
    cmd rfp; enter 0; enter B3
    cmd rnlr; enter A3
    # Calculate the Other Quarters.
    at C6 '+B6*(1+$GROWTH)'
    copy C6 D6
    copy D6 E6
    copy C6..E6 C7..E9
    # Total the Forecast.
    at F6 '@SUM(B6..E6)'
    copy F6 F7..F9
    at B10 '@SUM(B6..B9)'
    copy B10 C10..F10
    at A15 Target
    at B15 '@IF(F10>=20000,"Met","Not met")'
    cmd 'rf,'; enter 2; enter B6..F10
    inject w1000
    # Try Another Rate.
    cmd fs; enter FC27
    await_marker 'Saved C:\FC27.wk1'
    inject w500
    at B3 .10
    inject w1000
    cmd fs; enter FC28
    await_marker 'Saved C:\FC28.wk1'
    inject w500
    cmd fr; enter FC27
    await_marker 'Retrieved C:\FC27.wk1'
    inject w1000
    inject kctrl-q; expect_marker 'TENANT-EXIT rc=0 via=exit'
)
trace=${trace%,}
export DESKTOP_SERIAL="$out/$name.serial"
build/factory/qemu_harness --disk "$boot" --disk2 "$data" --boot-rw \
    --mouse "$trace" --keys-after SHELL-READY --timeout-ms 400000 \
    --expect 'TENANT-EXIT rc=0 via=exit' --quit-after 'TENANT-EXIT rc=0 via=exit' \
    --name "$name" --out "$out" > "$out/$name.stdout" 2> "$out/$name.report" ||
    fail "journey"
grep -F 'triple_fault=0' "$out/$name.report" >/dev/null || fail "CPU fault verdict"
while IFS= read -r marker; do
    grep -F "$marker" "$out/$name.serial" >/dev/null || fail "missing $marker"
done < "$markers"
reader=${LOTUS123_DECOMP:-${INITECH_CORPUS:-$HOME/Projects}/lotus123-decomp}/tools/wk1_ref.py
for f in FC27 FC28; do
    mcopy -o -i "$boot@@32256" "::$f.WK1" "$out/$f.WK1"
    python3 "$reader" "$out/$f.WK1" > "$out/$f.ref"
done
# The book's printed rows (Setting Up, Try Another Rate) must each be drawn.
book=${I123_FORECAST_BOOK:-manuals/books/initech123-setting-up/examples/forecast27.txt}
awk '{$1=$1} $1 == "4,360.00" || $1 == "Target"' "$book" > "$out/book.rows"
test -s "$out/book.rows" || fail "no printed rows in $book"
grep -a 'ax=0x0033 win=1 x=33 y=\(208\|288\) ' "$out/$name.serial" |
    sed 's/.* s="//; s/" fg=.*//' | awk '{$1=$1} NF' | sort -u > "$out/drawn.rows"
while IFS= read -r row; do
    grep -qxF "$row" "$out/drawn.rows" || fail "printed row never drawn: $row"
done < "$out/book.rows"
grep -q 'c5 r9 cached=18792.145 ' "$out/FC27.ref" || fail "FC27 F10"
grep -q "c1 r14 string='Not met'" "$out/FC27.ref" || fail "FC27 B15"
grep -q 'c5 r9 cached=20234.76' "$out/FC28.ref" || fail "FC28 F10"
grep -q "c1 r14 string='Met'" "$out/FC28.ref" || fail "FC28 B15"
sha256sum build/image/boot.img build/image/data.img > "$out/image.sha256"
echo "ok Initech 123 tutorial replayed ($out)"
