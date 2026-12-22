#!/bin/sh
# MD on a drive that refuses every write, against genuine DOS 3.30 on the
# same disk (dos/command/tests/dos33/reference/md-write-refused;
# initech-8h8py). QEMU only: blkdebug fails every write to C:. MD \NEWDIR
# is answered F, A, and R then F, in three boots at once. Genuine asks once,
# and again only after R. Compared from the MD line to the next prompt, with
# trailing and blank lines left out, and the disk must not have changed.
#   sh dos/tests/runtime/md-write-refused.sh ROOT OUT
set -eu
root=$(realpath "${1:?root}") out=${2:?output}
cd "$root"
mkdir -p "$out"; out=$(realpath "$out")
ref=$root/dos/command/tests/dos33/reference/md-write-refused
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C TZ=UTC
fail() { echo "FAIL MD write refused: $*" >&2; exit 1; }
answer() { sed 's/[[:space:]]*$//' | sed -n '/^[A-Z]:\\>md/,$p' |
    sed '1d;/^[A-Z]:\\>/,$d;/^$/d'; }
session() {
    d=$out/$1; mkdir -p "$d"
    cp build/image/boot.img "$d/boot.img"
    printf '[inject-error]\nevent = "write_aio"\nerrno = "5"\n' > "$d/blkdebug.conf"
    done_=$(printf '\nmd-refused-done\r\n')
    keys="km,kd,kspc,kbackslash,kn,ke,kw,kd,ki,kr,kret"
    for k in $2; do keys="$keys,Werror writing drive,w700,k$k"; done
    keys="$keys,w1500,ke,kc,kh,ko,kspc,km,kd,kminus,kr,ke,kf,ku,ks,ke,kd,kminus,kd,ko,kn,ke,kret"
    DESKTOP_SERIAL="$d/run.serial" build/factory/qemu_harness \
        --disk "blkdebug:$d/blkdebug.conf:$d/boot.img" --mouse "$keys" --boot-rw \
        --keys-after SHELL-READY --timeout-ms 25000 --expect "$done_" --quit-after "$done_" \
        --name run --out "$d" > "$d/stdout" 2> "$d/report" || :
    answer < "$ref/$1.TXT" > "$d/expected"
    grep -q 'Abort, Retry, Fail?' "$d/expected" || fail "$1 reference has no question"
    tr -d '\r' < "$d/run.serial" | answer > "$d/actual"
    diff -u "$d/expected" "$d/actual" || fail "answer $1 differs from genuine DOS 3.30 ($d)"
    tr -d '\r' < "$d/run.serial" | grep -qx md-refused-done ||
        fail "$1 session did not come back to the prompt ($d)"
    cmp build/image/boot.img "$d/boot.img" || fail "answer $1 changed the disk"
    echo "GREEN MD write refused, answer $1: as genuine DOS 3.30"
}
( session F f ) & f=$!
( session A a ) & a=$!
( session RF 'r f' ) & rf=$!
rc=0
for p in $f $a $rf; do wait "$p" || rc=1; done
exit $rc
