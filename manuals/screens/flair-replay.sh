#!/bin/sh
# flair-replay.sh -- capture a FLAIR book's screen figures from the shipped
# image (initech-ipu5, GOLDEN-MASTER item 8).
#
# Usage, from the top of a checkout after `make image`:
#   sh manuals/screens/flair-replay.sh <book screens dir> <out dir> [name ...]
# <book screens dir>/REPLAY lists the figures, one per line ('#' comments):
#   name|crop[|disks]
# crop is `full` or x,y,w,h in screen pixels (640 x 480). disks is `both`
# (the default: build/image/boot.img, the installed INITECH C: disk, with
# build/image/data.img, the DATA A: disk, as the primary slave) or `c` (the
# C: disk alone). Each figure boots a private copy of the disks in QEMU,
# types FLAIR at the C:\> prompt, waits for the desktop and then injects
# <name>.trace: harness tokens (m<dx>:<dy>, l1/l0, k<key>, w<ms>,
# W<marker>) separated by commas or newlines, '#' lines are comments, and
# four macros: from factory/desktop-trace.sh @open_volume (select INITECH,
# File > Open), @open_apps (select and open APPS in the front window) and
# @launch NAME.EXE (select NAME.EXE in the front window and open it); and
# @type TEXT (type TEXT a key at a time; commas cannot appear in it).
# The pointer starts at (320,240). After the trace the screen is dumped
# and converted through manuals/tools/flair_grey and the FLAIR colour
# tables into <out dir>/<name>.grey, the listing the book commits. The
# guest clock is pinned to 2 March 1992, 9:30.
set -eu
one_only=
if [ "$1" = --one ]; then one_only=1; shift; fi
dir=$1 out=$2
shift 2
root=$(pwd)
defs=$dir/REPLAY
[ -r "$defs" ] || { echo "flair-replay.sh: $defs missing" >&2; exit 1; }
[ -r build/image/boot.img ] || { echo 'flair-replay.sh: run make image first' >&2; exit 1; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
grey=$out/flair_grey
if [ -z "$one_only" ]; then
    make --no-print-directory -s -C factory "$root/build/factory/qemu_harness" >/dev/null
    cc -O2 -o "$grey" manuals/tools/flair_grey.c
fi
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 MTOOLS_SKIP_CHECK=1
app_entries=$(mdir -b -i "build/image/boot.img@@32256" ::APPS)
fail() { echo "FAIL flair-replay $name: $*" >&2; exit 1; }
char_key() {
    case $1 in
        [a-z0-9]) printf 'k%s' "$1" ;;
        [A-Z]) printf 'kshift-%s' "$(printf '%s\n' "$1" | tr A-Z a-z)" ;;
        ''|' ') printf 'kspc' ;;  .) printf 'kdot' ;;  ,) printf 'kcomma' ;;
        :) printf 'kshift-semicolon' ;;  -) printf 'kminus' ;;  "'") printf 'kapostrophe' ;;
        '(') printf 'kshift-9' ;;  ')') printf 'kshift-0' ;;
        +) printf 'kshift-equal' ;;  '*') printf 'kshift-8' ;;  /) printf 'kslash' ;;  =) printf 'kequal' ;;
        *) echo "flair-replay: cannot type '$1'" >&2; printf 'XFAILX' ;;
    esac
}

one() {
    name=$1 crop=$2 disks=$3
    tr=$dir/$name.trace
    [ -r "$tr" ] || fail "$tr missing"
    markers=$out/$name.markers emulator=qemu
    : > "$markers"
    . "$root/factory/desktop-trace.sh"
    trace=$(
        start_flair
        sed -e '/^#/d' "$tr" | tr ',' '\n' | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' -e '/^$/d' |
        while IFS= read -r tok; do
            case $tok in
                @open_volume) open_volume ;;
                @open_apps) inject "$open_apps"; await_marker 'FINDER-OPEN-FOLDER name=APPS' ;;
                @launch\ *) launch_app ${tok#@launch } ;;
                @type\ *) printf '%s\n' "${tok#@type }" | fold -w1 | while IFS= read -r c; do
                        inject "$(char_key "$c"),w60"; done ;;
                *) inject "$tok" ;;
            esac
        done
        inject "w1500,D$out/$name.ppm,w200"
    )
    case $trace in *XFAILX*) fail "the trace types a character the harness cannot send" ;; esac
    cp build/image/boot.img "$out/$name.boot.img"
    d2=
    if [ "$disks" != c ]; then
        cp build/image/data.img "$out/$name.data.img"; d2="--disk2 $out/$name.data.img"
    fi
    rm -f "$out/$name.ppm"
    build/factory/qemu_harness --disk "$out/$name.boot.img" --boot-rw $d2 \
        --mouse "${trace%,}" --keys-after SHELL-READY --timeout-ms 180000 \
        --quit-after FLAIR-LIVE-READY --rtc-base 1992-03-02T09:30:00 \
        --name "$name" --out "$out" > "$out/$name.stdout" 2> "$out/$name.report" ||
        fail "session (see $out/$name.report)"
    grep -F 'triple_fault=0' "$out/$name.report" >/dev/null || fail "CPU fault verdict"
    [ -s "$out/$name.ppm" ] || fail "no screendump"
    case $crop in
        full) set -- 0 0 0 0 ;;
        *) set -- $(printf '%s\n' "$crop" | tr ',' ' ') ;;
    esac
    "$grey" capture flair/include/assets/clut.json flair/include/assets/color_canon.json \
        "$out/$name.ppm" "$@" "$out/$name.grey" || fail "flair_grey refused the screendump"
    rm -f "$out/$name.boot.img" "$out/$name.data.img"
    echo "ok $name"
}

if [ -n "$one_only" ]; then one "$@"; exit 0; fi
grep -v '^#' "$defs" | while IFS='|' read -r name crop disks; do
    [ -n "$name" ] || continue
    if [ $# -gt 0 ]; then
        want=0
        for n in "$@"; do [ "$n" = "$name" ] && want=1; done
        [ $want = 1 ] || continue
    fi
    printf '%s %s %s\n' "$name" "$crop" "${disks:-both}"
done > "$out/jobs"
# Each figure is its own boot; four run at once.
xargs -P 4 -L 1 sh "$0" --one "$dir" "$out" < "$out/jobs"
