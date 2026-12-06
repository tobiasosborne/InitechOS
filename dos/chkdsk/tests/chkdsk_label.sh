#!/bin/sh
# ug8l: compare classification with genuine DOS 3.30, not artifact output.
# Golden provenance/re-mint command: chkdsk-label-golden/README.md.
# DOS omits the empty category; require that captured absence too.
# Only hidden allocation/count are compared here; the existing CHKDSK oracle
# separately checks exact report columns, all categories, memory and repairs.
set -eu
fail() { echo "FAIL CHKDSK: $*"; echo 'INITECH_CHECKS 1 failures=1'; exit 1; }
work=$1; candidate=$2
golden=dos/chkdsk/tests/chkdsk-label-golden
export SOURCE_DATE_EPOCH=699408000 TZ=UTC
mkdir -p "$work"
printf 'fixture\r\n' > "$work/HIDDEN.TXT"
for name in none label hidden both; do
    image=$work/$name.img
    dd if=/dev/zero of="$image" bs=512 count=2880 status=none
    mformat -i "$image" -f 1440 -N 19920302 ::
    case $name in label|both) mlabel -i "$image" ::CHKTEST ;; esac
    case $name in hidden|both)
        mcopy -i "$image" "$work/HIDDEN.TXT" ::HIDDEN.TXT
        mattrib -i "$image" +h ::HIDDEN.TXT ;;
    esac
    cp -f "$image" "$image.before"
    "$candidate" "$image" 'A:' < /dev/null > "$work/$name.raw"
    tr -d '\r' < "$work/$name.raw" > "$work/$name.txt"
    cmp -s "$image.before" "$image" || fail 'CHKDSK-LABEL-READONLY'
    # Read only the independent mint, never the candidate, for expected values.
    expected=$(awk '/bytes in .* hidden files/{print $1, $4; found=1} END{if(!found)print "0 0"}' "$golden/$name.txt")
    set -- $expected
    row=$(printf '%9u bytes in %u hidden files' "$1" "$2")
    if [ "$2" -eq 0 ];then
        if grep ' hidden files' "$work/$name.txt" >/dev/null;then
            fail "CHKDSK-LABEL-EMPTY: $name emitted a row absent from genuine DOS"
        fi
    else
        grep -qxF "$row" "$work/$name.txt" || {
            cat "$work/$name.txt"; fail "CHKDSK-LABEL-COUNT: $name expected $row"; }
    fi
    free=$(mdir -i "$image" :: | sed -n '/bytes free/s/[^0-9]//gp')
    grep -qxF "$(printf '%9u bytes available on disk' "$free")" "$work/$name.txt" || {
        fail "CHKDSK-LABEL-FREE: $name"; }
    # The volume line is compared byte for byte with the mint (initech-t3e5j).
    want=$(grep '^Volume ' "$golden/$name.txt" || true)
    got=$(grep '^Volume ' "$work/$name.txt" || true)
    [ "$want" = "$got" ] || fail "CHKDSK-LABEL-VOLUME: $name expected '$want', got '$got'"
    echo "GREEN CHKDSK label classification $name: $expected (DOS 3.30 mint)"
done
echo 'INITECH_CHECKS 1 failures=0'
