#!/bin/sh
# capture.sh -- capture manual screen reproductions from the running OS.
#
# Bead initech-ipu5.5.  Every \screen in an Initech manual is real InitechDOS
# output (CLAUDE.md Law 2; PUB-REF-0001 NT-20..23 "screen captures from the
# emulator"): this script boots the default COMMAND.COM image in QEMU through
# the factory harness, types the keystrokes named in the manual's SCREENS file,
# takes the QMP screendump once the named marker text is on the serial mirror,
# and reads the 80x25 console back out of the pixels with harness/console_text.
#
# Determinism (Rule 11): the practice diskette is minted from manuals/screens/disk
# with fixed timestamps, label and serial number; the guest RTC is pinned to
# 1992-03-02 09:30:00 and tied to instructions retired (--rtc-deterministic).
# The diskette layout is manuals/screens/disk/MANIFEST (bead initech-ipu5.7):
#   path|YYYY-MM-DD HH:MM|source
# in directory-entry order.  `path/` makes a subdirectory; a source `@NAME`
# is the shipped utility NAME from <utilities dir> (the very binaries the
# Makefile plants in DOS on the shipped data volume, build/flair_data.img);
# any other source is a text file in <disk dir>, written with CR LF endings.
#
# Two practice diskettes are minted from the one MANIFEST: practice.img (the
# diskette as shipped, whose AUTOEXEC.BAT sets PATH) and noautoexec.img (the
# same without AUTOEXEC.BAT: the only case in which InitechDOS asks for the
# date and time at startup, initech-qskz).
#
# A third diskette serves the InitechBase manuals (bead initech-ipu5.8):
# samir.img, the InitechBase System diskette and the Sample Programs and
# Utilities diskette on one disk -- every file of <samir dir> (SAMIR.EXE and
# SAMIR.OVL, the shipped program and its overlay file, and the sample files minted by manuals/tests/legacy/initechbase_sample_disk
# through the shipped writers), copied byte for byte (the .PRG programs as
# the sample diskette holds them) with one pinned date, in name order.  It
# has no AUTOEXEC.BAT, so InitechDOS asks for the date and time first.
#
# Usage: capture.sh <qemu_harness> <boot.img> <console_text> <vgabios.bin>
#                   <SCREENS file> <disk dir> <out dir> <utilities dir>
#                   [<samir dir>]
# SCREENS format, one screen per line ('#' comments allowed):
#   name|marker|disk
# The keystrokes are <SCREENS dir>/name.keys (the only keyboard source,
# ipu5.6): literal text read with printf %b (\n = Enter, \\ = backslash),
# with startup answers only for the noautoexec variant (manual p.135).
# marker may end in #N: the capture is taken once the marker has appeared N
# times on the serial mirror (typed keys echo there too), so a screen can end
# on output whose text was already seen earlier in the session.
# A screen settles on an empty command prompt.  The one other settled state
# is a program waiting for a key at its own prompt (bead initech-ipu5.14:
# the TPS cover sheet prompt, whose answer Y scrolls it away with the
# report): the marker is then written =TEXT[#N], and the last line of the
# screen must END with TEXT -- nothing printed after it.
# disk is empty (practice.img) or `noautoexec` (noautoexec.img); anything
# else is RED, so a line in the old name|marker|keystrokes form cannot pass.
# disk `flair` (bead initech-ipu5.14, the TPS Report Generator manual) is the
# JOURNEY route: the screen boots the FLAGSHIP image $PUBS_FLAIR_IMG with a
# fresh copy of the shipped data volume $PUBS_FLAIR_DATA, leaves the desktop
# through Special > Exit to InitechDOS with the locked mouse trace
# $PUBS_FLAIR_EXIT (spec/flair_exit_dos_traces.mk, ending W SHELL-READY:
# hold until COMMAND.COM has the console), and only then types the .keys
# (sent in the same QMP stream as k-tokens, so their order is the guest's).
# The console is decoded exactly as for the diskette route.  The flagship
# volume has an AUTOEXEC.BAT (the \DOS folder, WL-0144), so there are no
# date and time prompts to answer; a flair .keys starts with CLS, which
# clears the banner and anything the desktop's exit left, and
# test-pubs-screens proves the result byte for byte.
# disk is empty (practice.img), `noautoexec` (noautoexec.img) or `samir`
# (samir.img); anything else is RED, so a line in the old
# name|marker|keystrokes form cannot pass.
# Thin shell (Law 3).  Fails loud on any capture that is not a settled prompt.
set -eu
runner=$1; boot=$2; decode=$3; rom=$4; defs=$5; disk=$6; out=$7; utils=$8; samir=${9:-}
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"

for t in mformat mcopy; do
    command -v $t >/dev/null 2>&1 || { printf '!!! capture.sh FAIL: %s (mtools) not found\n' "$t"; exit 1; }
done
[ -r "$rom" ] || { printf '!!! capture.sh FAIL: VGA BIOS %s not readable\n' "$rom"; exit 1; }

# Mint the practice diskettes once: 1.44 MB FAT12, label INITECH, CRLF text.
# mint <image> <path to leave out, or empty>
mint() {
img=$1; skip=$2
stage=$out/practice.d
rm -rf "$stage"; mkdir -p "$stage"
dd if=/dev/zero of="$img" bs=512 count=2880 status=none
# The label entry carries a date too (CHKDSK prints it): pin it.
SOURCE_DATE_EPOCH=$(TZ=UTC date -d "1992-03-01 08:00" +%s) TZ=UTC \
    mformat -i "$img" -f 1440 -N 19920302 -v INITECH :: < /dev/null
[ -r "$disk/MANIFEST" ] || { printf '!!! capture.sh FAIL: %s/MANIFEST missing\n' "$disk"; exit 1; }
while IFS='|' read -r path stamp src; do
    case $path in ''|'#'*) continue ;; esac
    [ "$path" != "$skip" ] || continue
    epoch=$(TZ=UTC date -d "$stamp" +%s)
    case $path in
    */)
        SOURCE_DATE_EPOCH=$epoch TZ=UTC mmd -i "$img" "::${path%/}" < /dev/null ;;
    *)
        f=$stage/$(printf '%s' "$path" | tr '/' '_')
        case $src in
        @*) [ -r "$utils/${src#@}" ] || { printf '!!! capture.sh FAIL: utility %s not in %s\n' "${src#@}" "$utils"; exit 1; }
            cp -f "$utils/${src#@}" "$f" ;;
        *)  [ -r "$disk/$src" ] || { printf '!!! capture.sh FAIL: %s not in %s\n' "$src" "$disk"; exit 1; }
            sed 's/$/\r/' "$disk/$src" > "$f" ;;
        esac
        TZ=UTC touch -d "$stamp" "$f"
        TZ=UTC mcopy -m -i "$img" "$f" "::$path" < /dev/null ;;
    esac
done < "$disk/MANIFEST"
}
grep -q '^AUTOEXEC.BAT|' "$disk/MANIFEST" || {
    printf '!!! capture.sh FAIL: %s/MANIFEST has no AUTOEXEC.BAT (the noautoexec variant would equal the shipped one)\n' "$disk"; exit 1; }
mint "$out/practice.img" ""
mint "$out/noautoexec.img" AUTOEXEC.BAT
# The InitechBase diskette, only for a SCREENS file that asks for it.
if grep -q '|samir$' "$defs"; then
    [ -n "$samir" ] && [ -r "$samir/SAMIR.EXE" ] && [ -r "$samir/SAMIR.OVL" ] || {
        printf '!!! capture.sh FAIL: %s needs the samir diskette directory (with SAMIR.EXE and SAMIR.OVL)\n' "$defs"; exit 1; }
    img=$out/samir.img
    dd if=/dev/zero of="$img" bs=512 count=2880 status=none
    SOURCE_DATE_EPOCH=$(TZ=UTC date -d "1992-03-01 08:00" +%s) TZ=UTC \
        mformat -i "$img" -f 1440 -N 19920302 -v INITECH :: < /dev/null
    stage=$out/samir.d; rm -rf "$stage"; mkdir -p "$stage"
    for f in $(cd "$samir" && LC_ALL=C ls); do
        cp "$samir/$f" "$stage/$f"
        TZ=UTC touch -d "1992-03-01 12:00" "$stage/$f"
        TZ=UTC mcopy -m -i "$img" "$stage/$f" "::$f" < /dev/null
    done
fi

n=0
while IFS='|' read -r name marker variant; do
    case $name in ''|'#'*) continue ;; esac
    keyfile=$(dirname "$defs")/$name.keys
    [ -f "$keyfile" ] || { printf '!!! test-pubs RED SCREEN-KEYS: %s missing\n' "$keyfile"; exit 1; }
    route=disk
    case $variant in
    '') img=$out/practice.img ;;
    noautoexec) img=$out/noautoexec.img ;;
    flair)
        route=flair
        for v in PUBS_FLAIR_IMG PUBS_FLAIR_DATA PUBS_FLAIR_EXIT; do
            eval "val=\${$v:-}"
            [ -n "$val" ] || { printf '!!! capture.sh FAIL: %s: the flair route needs %s (pubs.mk sets it)\n' "$name" "$v"; exit 1; }
        done
        case $PUBS_FLAIR_EXIT in *,WSHELL-READY) ;; *)
            printf '!!! capture.sh FAIL: %s: PUBS_FLAIR_EXIT does not end by waiting for SHELL-READY\n' "$name"; exit 1 ;; esac
        [ -r "$PUBS_FLAIR_IMG" ] && [ -r "$PUBS_FLAIR_DATA" ] || {
            printf '!!! capture.sh FAIL: %s: flagship image or data volume not readable\n' "$name"; exit 1; }
        img=$PUBS_FLAIR_DATA ;;
    samir) img=$out/samir.img ;;
    *) printf '!!! test-pubs RED SCREEN-KEYS: %s: disk field "%s" is not empty, noautoexec, flair or samir (inline keys are forbidden)\n' "$name" "$variant"; exit 1 ;;
    esac
    keys=$(cat "$keyfile")
    # MS-DOS 3.3 User's Guide p.135/PDF220: AUTOEXEC replaces DATE/TIME.
    # Only the explicit noautoexec disk may receive the two startup Enters.
    case $variant:$keys in
    'noautoexec:\n\n'*) ;;
    noautoexec:*) printf '!!! test-pubs RED SCREEN-KEYS: %s needs startup answers\n' "$keyfile"; exit 1 ;;
    ':\n\n'*) printf '!!! test-pubs RED SCREEN-KEYS: %s sends startup answers despite AUTOEXEC\n' "$keyfile"; exit 1 ;;
    esac
    n=$((n + 1))
    work=$out/$name.img
    cp -f "$img" "$work"
    if [ "$route" = flair ]; then
        case $keys in 'CLS\n'*) ;; *)
            printf '!!! test-pubs RED SCREEN-KEYS: %s: a flair screen starts CLS\\n (the flagship AUTOEXEC.BAT skips the startup prompts; WL-0144)\n' "$keyfile"; exit 1 ;; esac
        # \Wtext\W in a flair .keys holds the stream until the guest prints
        # text (the harness W token): keys typed while a program is still
        # writing would overrun the type-ahead buffer.
        tokens=$PUBS_FLAIR_EXIT; rest=$keys
        while [ -n "$rest" ]; do
            case $rest in
            *'\W'*) seg=${rest%%\\W*}; rest=${rest#*\\W}
                     case $rest in *'\W'*) ;; *) printf '!!! test-pubs RED SCREEN-KEYS: %s: unterminated \\W\n' "$keyfile"; exit 1 ;; esac
                     mark=${rest%%\\W*}; rest=${rest#*\\W} ;;
            *) seg=$rest; rest=; mark= ;;
            esac
            case $mark in *,*) printf '!!! test-pubs RED SCREEN-KEYS: %s: a \\W marker may not contain a comma\n' "$keyfile"; exit 1 ;; esac
            [ -z "$seg" ] || tokens=$tokens,$(sh "$here/keys.sh" "$seg" | sed 's/\([^,]*\)/k\1/g')
            [ -z "$mark" ] || tokens=$tokens,W$mark
        done
        [ ${#tokens} -le 4095 ] || {
            printf '!!! capture.sh FAIL: %s: %d bytes of mouse/key tokens (harness max 4095)\n' "$name" "${#tokens}"; exit 1; }
        set -- --mouse "$tokens" --keys-after FLAIR-LIVE-READY --keys-after-ms 60000
    elif [ -n "$keys" ]; then
        tokens=$(sh "$here/keys.sh" "$keys")
        # qemu_harness truncates a --keys spec past 4095 bytes; never let a
        # screen silently lose its last keystrokes.
        [ ${#tokens} -le 4095 ] || {
            printf '!!! capture.sh FAIL: %s: %d bytes of key tokens (harness max 4095)\n' "$name" "${#tokens}"; exit 1; }
        set -- --keys "$tokens" --keys-after SHELL-READY --keys-after-ms 30000
    else
        set --
    fi
    count=1
    case $marker in *'#'[0-9]*) count=${marker##*#}; marker=${marker%#*} ;; esac
    waitprompt=
    case $marker in =?*) marker=${marker#=}; waitprompt=$marker ;; esac
    rm -f "$out/$name.ppm" "$out/$name.serial"
    disk1=$boot; budget=60000
    [ "$route" = flair ] && { disk1=$PUBS_FLAIR_IMG; budget=120000; }
    "$runner" --disk "$disk1" --disk2 "$work" --name "$name" --out "$out" \
        --timeout-ms "$budget" "$@" \
        --screendump --screendump-after "$marker" --screendump-after-count "$count" \
        --rtc-base 1992-03-02T09:30:00 --rtc-deterministic \
        < /dev/null 2> "$out/$name.report" || true
    if grep -q 'triple_fault=1' "$out/$name.report"; then
        printf '!!! capture.sh FAIL: %s: triple fault\n' "$name"; exit 1
    fi
    [ -s "$out/$name.ppm" ] || {
        cat "$out/$name.report"
        printf '!!! capture.sh FAIL: %s: no screendump (marker "%s" never reached serial)\n' "$name" "$marker"; exit 1; }
    "$decode" "$rom" "$out/$name.ppm" > "$out/$name.txt" || {
        printf '!!! capture.sh FAIL: %s: console_text could not decode the screendump\n' "$name"; exit 1; }
    # A settled capture ends on an empty command prompt (nothing typed after
    # it), or, for an =TEXT marker, on the program prompt TEXT.
    last=$(sed '/^$/d' "$out/$name.txt" | tail -n 1)
    if [ -n "$waitprompt" ]; then
        case $last in *"$waitprompt") ;; *)
            cat "$out/$name.txt"
            printf '!!! capture.sh FAIL: %s: screen did not settle on the program prompt "%s" (last line "%s")\n' "$name" "$waitprompt" "$last"; exit 1 ;; esac
    else
    printf '%s\n' "$last" | grep -Eq '^A:\\[A-Z0-9.\\]*>$' || {
        cat "$out/$name.txt"
        printf '!!! capture.sh FAIL: %s: screen did not settle on a prompt (last line "%s")\n' "$name" "$last"; exit 1; }
    fi
    printf '>>> capture.sh: %s (%s lines of text)\n' "$name" "$(sed '/^$/d' "$out/$name.txt" | wc -l)"
done < "$defs"
[ "$n" -gt 0 ] || { printf '!!! capture.sh FAIL: %s defines no screens\n' "$defs"; exit 1; }
printf '>>> capture.sh: %d screens captured from the running OS\n' "$n"
