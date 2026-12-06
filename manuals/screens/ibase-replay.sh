#!/bin/sh
# ibase-replay.sh -- run dot-prompt sessions of the InitechBase books in
# INITBASE.EXE on the shipped image and read the screen back.
#
# Usage, from the repository root after `make image` and ibase-tools.sh:
#   ibase-replay.sh <tools dir> <out dir> <file.dot> ...
# Each session boots its own private copy of build/image/boot.img with a
# fresh 1.44 MB copy of the Sample Programs and Utilities diskette
# (<tools dir>/disk) as drive A, types A:, then C:\APPS\INITBASE, then the
# lines of <file.dot>. A line the session reads as a single key (WAIT, a
# Y/N question; <tools dir>/ibase_replay -k names them) is typed without
# Enter. Once the screen has stopped changing it is read back exactly from
# the guest's console memory (the InitechBase screen_capture tool) and
# written to <out dir>/<book>/<stem>.txt, <book> being the directory that
# holds the session's examples/ directory: 25 lines, trailing blanks
# removed. QUIT then ends InitechBase; a session whose last line is QUIT is
# read just before it, since QUIT clears the page. The guest clock is
# 1 March 1992, 9:30, the edition date the books use. A session that does
# not complete leaves <out dir>/<book>/<stem>.failed.
#
# The sessions are independent boots, so REPLAY_JOBS of them (default 32)
# run at once from one queue; the next starts as soon as any one ends.
# Almost all of a session is fixed waits for the guest, not host CPU.
set -eu
if [ "${1-}" = --session ]; then
    # One session, started by the queue below with the environment it set.
    tools=$2 out=$3 dot=$4
    root=$(pwd)
    here=$root/manuals/screens
    keys() { sh "$here/keys.sh" "$1" | sed 's/^/k/; s/,/,k/g'; }
    name=$(basename "$dot" .dot)
    book=$(basename "$(dirname "$(dirname "$dot")")")
    w=$out/$book/$name.d
    rm -rf "$w" "$out/$book/$name.failed" "$out/$book/$name.txt"
    mkdir -p "$w"
    fail() {
        echo "ibase-replay.sh: $book/$name: $1" >&2
        : > "$out/$book/$name.failed"
        exit 0
    }
    cp build/image/boot.img "$w/master.img"
    cp "$out/sample.img" "$w/sample.img"
    cp -r "$tools/disk" "$w/run"
    "$tools/ibase_replay" -k "$w/run" "$root/$dot" > "$w/keylines" ||
        fail 'the host replay failed'
    # Each line is typed once the line before it has had time to finish.
    spec=$(keys 'A:\nC:\\APPS\\INITBASE\n'),w5000,
    n=0
    last=$(grep -c '' "$dot")
    [ "$(sed -n '$p' "$dot")" != QUIT ] || last=$((last - 1))
    while IFS= read -r line || [ -n "$line" ]; do
        n=$((n + 1))
        [ "$n" -le "$last" ] || break
        text=$(printf '%s' "$line" | sed 's/\\/\\\\/g')
        if grep -qx "$n" "$w/keylines"; then
            [ -n "$text" ] || text='\n'
        else
            text="$text\\n"
        fi
        spec=$spec$(keys "$text"),w1500,
    done < "$dot"
    finish=$(printf '\nreplay-done\r\n')
    done_keys=$(printf 'ECHO REPLAY-DONE\n' | build/factory/keys | sed 's/^/k/; s/,/,k/g')
    spec="${spec}w2500,D$w/screen.ppm,$(keys 'QUIT\n'),w1500,$done_keys"
    build/factory/qemu_harness --disk "$w/master.img" --boot-rw --disk2 "$w/sample.img" \
        --mouse "$spec" --keys-after SHELL-READY --expect "$finish" --quit-after "$finish" \
        --rtc-base 1992-03-01T09:30:00 --rtc-deterministic \
        --timeout-ms 150000 --name run --out "$w" > "$w/driver.log" 2> "$w/report" ||
        fail "the session did not complete ($w/report)"
    sed -n '3,27{s/ *$//;p;}' "$w/screen.ppm.screen" > "$out/$book/$name.txt"
    rm -f "$w/master.img" "$w/sample.img" "$w/run.qemu.log"
    exit 0
fi

tools=$(cd "$1" && pwd)
out=$2
shift 2
root=$(pwd)
[ -r build/image/boot.img ] || { echo 'ibase-replay.sh: run make image first' >&2; exit 1; }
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

sample=$out/sample.img
dd if=/dev/zero of="$sample" bs=512 count=2880 status=none
SOURCE_DATE_EPOCH=$(date -d "1992-03-01 08:00" +%s) \
    mformat -i "$sample" -f 1440 -N 19920301 -v SAMPLES :: < /dev/null
for f in "$tools"/disk/*; do
    touch -d "1992-03-01 08:00" "$f"
    mcopy -m -i "$sample" "$f" "::$(basename "$f")" < /dev/null
done

printf '%s\n' "$@" | xargs -r -n 1 -P "${REPLAY_JOBS:-32}" \
    sh "$root/manuals/screens/ibase-replay.sh" --session "$tools" "$out" || :
for dot do
    name=$(basename "$dot" .dot)
    book=$(basename "$(dirname "$(dirname "$dot")")")
    [ ! -f "$out/$book/$name.failed" ] || exit 1
done
