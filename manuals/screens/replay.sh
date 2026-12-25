#!/bin/sh
# replay.sh -- capture a book's console screens from the shipped image.
#
# Usage: replay.sh <screens dir> <out dir> [name ...]
# Run from the repository root after `make image`. For each screen of
# <screens dir>/SCREENS (name|marker|disk[|after]; the marker is not used;
# after is keys typed once the screen is captured, to end a program that
# is waiting at its own prompt),
# QEMU boots a private copy of build/image/boot.img, the installed C: disk,
# and waits for the shell. The screen's keys are then typed:
#   disk empty   the practice diskette (minted from manuals/screens/disk)
#                is the working disk, drive A; A: and Enter are typed first.
#   disk c       no working disk; the keys are typed at the C:\> prompt.
#   disk boot    no keys are typed before the capture: the start-up screen.
#   disk samples the Sample Programs and Utilities diskette is the working
#                disk, drive A; A: and C:\APPS\INITBASE are typed first, so
#                the keys go to InitechBase's dot prompt. {down}, {ctrl-end}
#                and so on are the keys of those names (factory/keys), and
#                both the keys and the after field end by leaving InitechBase
#                between them.
# \Wtext\W in the keys waits until the guest has printed text.
# The console is read back exactly from the guest's console memory
# (INITECH_TEXT_SCREEN_*, the InitechBase screen_capture tool) once it has
# stopped changing, and written to <out dir>/<name>.txt: 25 lines, trailing
# blanks removed. The guest clock is pinned to 2 March 1992, 9:30.
set -eu
defs=$1/SCREENS
out=$2
shift 2
root=$(pwd)
here=$root/manuals/screens
[ -r "$defs" ] || { echo "replay.sh: $defs missing" >&2; exit 1; }
[ -r build/image/boot.img ] || { echo 'replay.sh: run make image first' >&2; exit 1; }
make --no-print-directory -s -C apps/initechbase native-tools >/dev/null
make --no-print-directory -s -C factory "$root/build/factory/qemu_harness" >/dev/null
mkdir -p "$out"
out=$(cd "$out" && pwd)
export LC_ALL=C TZ=UTC INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1
export INITECH_TEXT_SCREEN_ELF=$root/build/system/system.elf
export INITECH_TEXT_SCREEN_TOOL=$root/build/apps/initechbase/host/screen_capture
export INITECH_TEXT_SCREEN_SETTLE_MS=8000
MTOOLS_SKIP_CHECK=1
export MTOOLS_SKIP_CHECK

# The practice diskette: 1.44 MB FAT12, label INITECH, CR LF text, fixed
# dates; @NAME is the shipped utility C:\NAME read off the installed disk.
practice=$out/practice.img
stage=$out/practice.d
rm -rf "$stage"; mkdir -p "$stage"
dd if=/dev/zero of="$practice" bs=512 count=2880 status=none
SOURCE_DATE_EPOCH=$(date -d "1992-03-01 08:00" +%s) \
    mformat -i "$practice" -f 1440 -N 19920302 -v INITECH :: < /dev/null
while IFS='|' read -r path stamp src; do
    case $path in ''|'#'*) continue ;; esac
    case $path in
    */) SOURCE_DATE_EPOCH=$(date -d "$stamp" +%s) mmd -i "$practice" "::${path%/}" < /dev/null ;;
    *)  f=$stage/$(printf '%s' "$path" | tr '/' '_')
        case $src in
        @*) mcopy -i "build/image/boot.img@@32256" "::${src#@}" "$f" < /dev/null ;;
        *)  sed 's/$/\r/' "$here/disk/$src" > "$f" ;;
        esac
        touch -d "$stamp" "$f"
        mcopy -m -i "$practice" "$f" "::$path" < /dev/null ;;
    esac
done < "$here/disk/MANIFEST"

# The InitechBase diskette, when a screen asks for it.
if grep -q '^[^#|]*|[^|]*|samples' "$defs"; then
    sh "$here/ibase-tools.sh" "$out/tools"
    sh "$here/sample-img.sh" "$out/tools/disk" "$out/sample.img"
fi

done_keys=$(printf 'ECHO REPLAY-DONE\n' | build/factory/keys | sed 's/^/k/; s/,/,k/g')
finish=$(printf '\nreplay-done\r\n')
# tokens KEYS: harness tokens for KEYS, each followed by a comma. \Wtext\W
# in KEYS holds the input until the guest has printed text.
tokens() {
    rest=$1 list=
    while [ -n "$rest" ]; do
        case $rest in
        *'\W'*) seg=${rest%%\\W*}; rest=${rest#*\\W}; mark=${rest%%\\W*}; rest=${rest#*\\W} ;;
        *) seg=$rest; rest=; mark= ;;
        esac
        [ -z "$seg" ] || list=$list$(sh "$here/keys.sh" "$seg" | sed 's/^/k/; s/,/,k/g'),
        [ -z "$mark" ] || list=${list}W$mark,
    done
    printf '%s' "$list"
}
# sample_tokens KEYS: the same for InitechBase, which draws the page again
# after a command and after a key such as {down}: the next key waits for it.
sample_tokens() {
    rest=$1 list=
    while [ -n "$rest" ]; do
        case $rest in
        '{'*'}'*) key=${rest#?}; rest=${key#*\}}; list=${list}k${key%%\}*},w300, ;;
        '\n'*) rest=${rest#??}; list=${list}kret,w1200, ;;
        *)  seg=${rest%%'{'*}; seg=${seg%%'\n'*}; rest=${rest#"$seg"}
            list=$list$(sh "$here/keys.sh" "$seg" | sed 's/^/k/; s/,/,k/g'), ;;
        esac
    done
    printf '%s' "$list"
}
capture() {
    name=$1 disk=$2 after=$3
    w=$out/$name.d
    rm -rf "$w"; mkdir -p "$w"
    cp build/image/boot.img "$w/master.img"
    set --
    keys=$(cat "$(dirname "$defs")/$name.keys")
    case $disk in
    '') cp "$practice" "$w/practice.img"; set -- --disk2 "$w/practice.img"; keys="A:\\n$keys" ;;
    samples)
        cp "$out/sample.img" "$w/sample.img"
        set -- --disk2 "$w/sample.img"
        spec=$(tokens 'A:\nC:\\APPS\\INITBASE\n')w5000,$(sample_tokens "$keys")
        after=$(sample_tokens "$after") ;;
    c) ;;
    boot) keys= ;;
    *) echo "replay.sh: $name: disk '$disk' is not empty, c, samples or boot" >&2; return 1 ;;
    esac
    if [ "$disk" != samples ]; then
        spec=$(tokens "$keys")
        after=$(tokens "$after")
    fi
    spec="${spec}w1500,D$w/screen.ppm,$after$done_keys"
    if ! build/factory/qemu_harness --disk "$w/master.img" --boot-rw "$@" \
        --mouse "$spec" --keys-after SHELL-READY --expect "$finish" --quit-after "$finish" \
        --rtc-base 1992-03-02T09:30:00 --rtc-deterministic \
        --timeout-ms 240000 --name run --out "$w" > "$w/driver.log" 2> "$w/report"; then
        echo "replay.sh: $name: the session did not complete ($w/report)" >&2; return 1
    fi
    sed -n '3,27{s/ *$//;p;}' "$w/screen.ppm.screen" > "$out/$name.txt"
    echo "replay.sh: $name"
}
jobs=${REPLAY_JOBS:-8}
n=0
while IFS='|' read -r name marker disk after; do
    case $name in ''|'#'*) continue ;; esac
    if [ $# -gt 0 ]; then
        case " $* " in *" $name "*) ;; *) continue ;; esac
    fi
    rm -f "$out/$name.failed"
    { capture "$name" "$disk" "$after" || : > "$out/$name.failed"; } &
    n=$((n + 1))
    [ $((n % jobs)) -ne 0 ] || wait
done < "$defs"
wait
[ "$n" -gt 0 ] || { echo "replay.sh: no screens selected" >&2; exit 1; }
! ls "$out"/*.failed > /dev/null 2>&1
