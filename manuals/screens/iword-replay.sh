#!/bin/sh
# iword-replay.sh -- replay one printed InitechWord session on the shipped
# image (initech-ipu5, GOLDEN-MASTER item 8).
#
# The books record the keystrokes they print (main.wpreplay, written by
# class/initech-wpc.sty): BEGIN <block> .. END is one start of InitechWord,
# "type"/"key" are what the reader presses, "close" is a click in the close
# box, "keys" is a line of harness key tokens (a figure's .trace), and
# "screen <name>" is a point at which the book prints the screen.
# This boots build/image/boot.img, starts FLAIR, opens WORD.EXE from APPS
# and types the block. At each screen point it takes a screendump and moves
# the pointer one pixel, which FLAIR logs as FLAIR-CURSOR and which marks
# the point in the serial trace. The screen text is rebuilt from the
# guest's drawing trace (TBX_DRAWCELLS, 16-pixel rows, 8-pixel cells);
# a row whose characters the dump shows without ink was cleared since
# (blank strings are not traced).
#
# Usage, from the top of a built checkout:
#   sh manuals/screens/iword-replay.sh WPREPLAY BLOCK OUT [BOOT.IMG]
# OUT/<screen>.txt receives each printed screen's 24 text rows. With
# BOOT.IMG the session runs on that image in place (a workbook continues
# from the files its earlier lessons saved); otherwise on a fresh copy.
# "caps" sets the keyboard latch and "menu File,Save" drags through the
# native File menu. "sample" copies a named practice file to the disk.
set -eu
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 TZ=UTC LC_ALL=C
replay=$1 block=$2 out=$3 boot=${4:-}
mkdir -p "$out"
out=$(cd "$out" && pwd)
fail() { echo "FAIL InitechWord replay $block: $* ($out)" >&2; exit 1; }
. factory/desktop-trace.sh
emulator=qemu name=$block markers=$out/$block.markers
: > "$markers"
steps=$out/$block.steps
awk -v b="$block" '$1 == "BEGIN" && $2 == b {on=1; next} on && $1 == "END" {exit} on' "$replay" > "$steps"
test -s "$steps" || fail "no block $block in $replay"
if [ -z "$boot" ]; then boot=$out/boot.img; cp build/image/boot.img "$boot"; fi
while IFS= read -r line; do
    case $line in
        'sample NOTES.TXT')
            mcopy -o -i "$boot@@32256" manuals/screens/disk/NOTES.TXT ::NOTES.TXT ;;
        'sample '*) fail "unknown practice file: ${line#sample }" ;;
    esac
done < "$steps"
ppm_rows=${IWORD_PPM_ROWS:-$out/ppm_rows}
if [ ! -x "$ppm_rows" ]; then cc -O2 -o "$ppm_rows" manuals/tools/ppm_rows.c; fi

char_key() {
    case $1 in
        [a-z0-9]) printf 'k%s' "$1" ;;
        [A-Z]) printf 'kshift-%s' "$(printf '%s\n' "$1" | tr A-Z a-z)" ;;
        ' ') printf 'kspc' ;;  .) printf 'kdot' ;;  ,) printf 'kcomma' ;;
        :) printf 'kshift-semicolon' ;;  -) printf 'kminus' ;;  +) printf 'kshift-equal' ;;
        *) fail "cannot type '$1'" ;;
    esac
}
named_key() {
    printf '%s\n' "$1" | tr 'A-Z' 'a-z' | sed 's/enter$/ret/; s/^/k/'
}
# The pointer rests at (90,82) once WORD.EXE has opened (FLAIR-CURSOR
# coordinates). It is parked on the menu bar at (300,2), clear of the window,
# and each separator has its own x coordinate. The menu and close box
# return to (300,2) without imitating a screen separator.
px=90 py=82 seps=$out/$block.seps
: > "$seps"
pointer_to() {
    inject "m$(($1-px)):$(($2-py))"
    px=$1 py=$2
}
trace=$(
    start_flair
    open_volume; inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS'
    app_entries=$(mdir -b -i "$boot@@32256" ::APPS)
    launch_app WORD.EXE
    inject w2000
    pointer_to 300 2; inject w300
    n=0 caps=off
    while IFS= read -r line; do
        verb=${line%% *} arg=${line#* }
        case $verb in
            type)
                if [ "$caps" = on ]; then arg=$(printf '%s' "$arg" | tr 'a-zA-Z' 'A-Za-z'); fi
                printf '%s\n' "$arg" | fold -w1 | while IFS= read -r c; do
                    [ -n "$c" ] || c=' '
                    inject "$(char_key "$c"),w150"
                done ;;
            key)
                for k in $(printf '%s\n' "$arg" | tr ',' ' '); do
                    inject "$(named_key "$k"),w200"
                done ;;
            keys)
                for k in $(printf '%s\n' "$arg" | tr ',' ' '); do
                    inject "$k,w150"
                done ;;
            caps)
                case $arg in on|off) ;; *) fail "invalid Caps Lock setting: $arg" ;; esac
                if [ "$caps" != "$arg" ]; then inject 'kcaps_lock,w200'; caps=$arg; fi ;;
            menu)
                [ "$arg" = File,Save ] || fail "unknown menu choice: $arg"
                pointer_to 50 10; inject l1
                await_marker 'FLAIR-MENU-DROP menu=129'
                pointer_to 50 44; inject 'w150,l0'
                await_marker 'FLAIR-MENU menu=129 item=2'
                pointer_to 300 2 ;;
            sample) ;;
            close)
                pointer_to 10 30; inject 'w300,l1,w150,l0,w800'
                pointer_to 300 2 ;;
            screen)
                inject "w1500,D$out/$arg.ppm"
                pointer_to "$((310+n))" 2
                n=$((n+1))
                printf '%s|FLAIR-CURSOR x=%s y=%s\n' "$arg" "$px" "$py" >> "$seps"
                await_marker "FLAIR-CURSOR x=$px y=$py" ;;
            *) fail "unknown step: $line" ;;
        esac
    done < "$steps"
    pointer_to 303 2; inject w1500
    await_marker 'FLAIR-CURSOR x=303 y=2'
)
trace=${trace%,}
export DESKTOP_SERIAL="$out/$block.serial"
build/factory/qemu_harness --disk "$boot" --boot-rw --mouse "$trace" \
    --keys-after SHELL-READY --timeout-ms 600000 \
    --quit-after 'FLAIR-CURSOR x=303 y=2' \
    --name "$block" --out "$out" > "$out/$block.stdout" 2> "$out/$block.report" ||
    fail "session (see $block.report)"
grep -F 'triple_fault=0' "$out/$block.report" >/dev/null || fail "CPU fault verdict"
# Rebuild the 24 rows at each separator, in order.
awk -v seps="$seps" -v dir="$out" '
    BEGIN { while ((getline l < seps) > 0) { k++; i = index(l, "|"); nm[k] = substr(l, 1, i-1); mk[k] = substr(l, i+1) }
            for (r = 0; r < 24; r++) g[r] = sprintf("%76s", ""); cur = 1 }
    /TENANT-GATE ax=0x0001 / { on = 1; next }
    !on { next }
    index($0, "TENANT-GATE ax=0x0033 win=1 ") == 1 {
        x = $4; sub(/x=/, "", x); y = $5; sub(/y=/, "", y)
        s = $0; sub(/^[^"]*s="/, "", s); sub(/" fg=[^"]*$/, "", s)
        # The books print the ruler triangle (CP437 0x1E) as ^ and the
        # arrow (0x1A) as a backquote (class/initech-wpc.sty).
        gsub(/\036/, "^", s); gsub(/\032/, "`", s)
        r = int(y / 16); c = int((x - 1) / 8)
        if (r < 0 || r > 23) next
        g[r] = substr(substr(g[r], 1, c) s substr(g[r], c + length(s) + 1) sprintf("%76s", ""), 1, 76)
        next
    }
    cur <= k && $0 == mk[cur] {
        f = dir "/" nm[cur] ".trace.txt"
        for (r = 0; r < 24; r++) print g[r] > f
        close(f); cur++
    }
    END { if (cur <= k) { print "missing separator " mk[cur] > "/dev/stderr"; exit 1 } }
' "$out/$block.serial" || fail "screen points not found in the trace"
# The text cells start at (6,42) on the screen: measured on a dump of the
# window whose frame is at (0,20) (apps/initechword/app/face_a.c).
x0=6 y0=42
while IFS='|' read -r scr marker; do
    "$ppm_rows" "$out/$scr.ppm" "$x0" "$y0" > "$out/$scr.ink"
    # A traced row whose characters mostly have no ink was cleared since.
    awk 'NR == FNR { ink[FNR] = $0; next }
         { line = $0; n = 0; lit = 0
           for (c = 1; c <= 76; c++) if (substr(line, c, 1) != " ") { n++; lit += substr(ink[FNR], c, 1) }
           if (n && lit * 2 < n) line = sprintf("%76s", "")
           print line }' \
        "$out/$scr.ink" "$out/$scr.trace.txt" > "$out/$scr.txt"
done < "$seps"
echo "ok InitechWord replay $block ($out)"
