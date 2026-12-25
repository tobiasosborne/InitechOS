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
# A program's MKDIR with only FAT 2 refusing its write, answered A
# (initech-q5vli): the program ends as aborted, 23h, and does not run on, and
# the FATs and the directory are as they were.
program() {
    d=$out/program; mkdir -p "$d"
    cp build/image/boot.img "$d/boot.img"
    nasm -f bin dos/tests/runtime/mdprog.asm -o "$d/MDPROG.COM"
    mcopy -o -i "$d/boot.img@@32256" "$d/MDPROG.COM" ::MDPROG.COM
    cp "$d/boot.img" "$d/before.img"
    # The first sector of FAT 2, from the volume's own boot sector.
    fat2=$((63 + $(od -An -tu2 -j $((32256 + 14)) -N2 "$d/boot.img") + $(od -An -tu2 -j $((32256 + 22)) -N2 "$d/boot.img")))
    printf '[inject-error]\nevent = "write_aio"\nerrno = "5"\nsector = "%s"\n' "$fat2" > "$d/blkdebug.conf"
    done_=$(printf '\naborted-23\r\n')
    ask=$(printf 'mdprog\n' | build/factory/keys | sed 's/,$//; s/^/k/; s/,/,k/g')
    level=$(printf 'if errorlevel 35 echo aborted-23\n' | build/factory/keys | sed 's/,$//; s/^/k/; s/,/,k/g')
    DESKTOP_SERIAL="$d/run.serial" build/factory/qemu_harness \
        --disk "blkdebug:$d/blkdebug.conf:$d/boot.img" --mouse "$ask,Werror writing drive,w700,ka,w1500,$level" --boot-rw \
        --keys-after SHELL-READY --timeout-ms 25000 --expect "$done_" --quit-after "$done_" \
        --name run --out "$d" > "$d/stdout" 2> "$d/report" || :
    tr -d '\r' < "$d/run.serial" > "$d/text"
    [ "$(grep -c 'Abort, Retry, Fail?' "$d/text")" -eq 1 ] || fail "the program's MKDIR asks once ($d)"
    if grep -q MKDIR-RETURNED "$d/text"; then fail "the aborted program ran on ($d)"; fi
    grep -qx aborted-23 "$d/text" || fail "the program did not end with ERRORLEVEL 35 ($d)"
    cmp "$d/before.img" "$d/boot.img" || fail "the aborted MKDIR changed the disk ($d)"
    echo 'GREEN MD write refused, a program answered A: ended as aborted, disk unchanged'
}
# A program's DEL of README.TXT with one write to FAT 2 refused, answered A,
# and then a COPY. The disk still has README.TXT whole, both FATs are the same
# and no cluster has two owners: the resident FAT had README.TXT's clusters
# free, and the copy was written over it.
deletion() {
    d=$out/deletion; mkdir -p "$d"
    cp build/image/boot.img "$d/boot.img"
    nasm -f bin -DDELETE dos/tests/runtime/mdprog.asm -o "$d/DELPROG.COM"
    mcopy -o -i "$d/boot.img@@32256" "$d/DELPROG.COM" ::DELPROG.COM
    fat2=$((63 + $(od -An -tu2 -j $((32256 + 14)) -N2 "$d/boot.img") + $(od -An -tu2 -j $((32256 + 22)) -N2 "$d/boot.img")))
    printf '[inject-error]\nevent = "write_aio"\nerrno = "5"\nsector = "%s"\nonce = "on"\n' "$fat2" > "$d/blkdebug.conf"
    done_=$(printf '\ncopied-23\r\n')
    line() { printf '%s\n' "$1" | build/factory/keys | sed 's/,$//; s/^/k/; s/,/,k/g'; }
    ask=$(line delprog); copy=$(line 'copy edlin.com after.com'); level=$(line 'echo copied-23')
    DESKTOP_SERIAL="$d/run.serial" build/factory/qemu_harness \
        --disk "blkdebug:$d/blkdebug.conf:$d/boot.img" --mouse "$ask,Werror writing drive,w700,ka,w1500,$copy,W1 File(s) copied,w500,$level" --boot-rw \
        --keys-after SHELL-READY --timeout-ms 25000 --expect "$done_" --quit-after "$done_" \
        --name run --out "$d" > "$d/stdout" 2> "$d/report" || fail "no copy after the aborted DEL ($d)"
    [ "$(grep -c 'Abort, Retry, Fail?' "$d/run.serial")" -eq 1 ] || fail "the program's DEL asks once ($d)"
    if grep -q MKDIR-RETURNED "$d/run.serial"; then fail "the aborted DEL ran on ($d)"; fi
    dd if="$d/boot.img" of="$d/volume.img" bs=32256 skip=1 2>/dev/null
    python3 kernel/tests/disk/check_conservation.py "$d/volume.img" || fail "the aborted DEL damaged the disk ($d)"
    mcopy -o -i "$d/volume.img" ::README.TXT "$d/readme.after"
    mcopy -o -i build/image/boot.img@@32256 ::README.TXT "$d/readme.before"
    cmp "$d/readme.before" "$d/readme.after" || fail "README.TXT is damaged ($d)"
    echo 'GREEN DEL write refused, a program answered A: the file whole, the next file elsewhere'
}
( program ) & prog=$!
( deletion ) & del=$!
( session F f ) & f=$!
( session A a ) & a=$!
( session RF 'r f' ) & rf=$!
rc=0
for p in $prog $del $f $a $rf; do wait "$p" || rc=1; done
exit $rc
