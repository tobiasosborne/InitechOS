#!/bin/sh
# DIR of a folder whose directory sector cannot be read, against genuine
# DOS 3.30 on the same disk (dos/command/tests/dos33/reference/
# dir-bad-sector; initech-mek8c). QEMU only: blkdebug fails every read of
# the first sector of C:\SAMPLES's cluster. DIR \SAMPLES is answered A,
# then F, in two boots. Genuine prints the header, then the critical-error
# question without Ignore; A returns to the prompt, F says File not found.
# Compared line for line from the header to the next prompt, with trailing
# blanks and blank lines left out (genuine's screen has one more blank line
# before the message; listed as a nit) and the command and prompt lines,
# which differ by drive, dropped.
#   sh dos/tests/runtime/dir-bad-sector.sh ROOT OUT
set -eu
root=$(realpath "${1:?root}") out=${2:?output}
cd "$root"
mkdir -p "$out"; out=$(realpath "$out")
ref=$root/dos/command/tests/dos33/reference/dir-bad-sector
export INITECH_TEST_RAM_MB=8 INITECH_QMP_STDIO=1 LC_ALL=C TZ=UTC
fail() { echo "FAIL DIR bad sector: $*" >&2; exit 1; }
# Lines after the DIR command up to the next prompt; no blanks, no padding.
answer() { sed 's/[[:space:]]*$//' | sed -n '/^[A-Z]:*\\*>dir/I,$p' |
    sed '1d;/^[A-Z]:*\\*>/,$d;/^$/d'; }
for ans in a f; do
    d=$out/$ans; mkdir -p "$d"
    cp build/image/boot.img "$d/boot.img"
    c=$(mshowfat -i "$d/boot.img@@32256" ::SAMPLES | sed -n 's/.*<\([0-9]*\).*/\1/p')
    [ -n "$c" ] || fail 'no C:\SAMPLES cluster'
    # FAT12 C: after the 63-sector partition offset: data starts at LBA 108,
    # eight sectors a cluster (the image's own BPB; the reference recipe).
    lba=$((108 + (c - 2) * 8))
    printf '[inject-error]\nevent = "read_aio"\nerrno = "5"\nsector = "%s"\n' "$lba" > "$d/blkdebug.conf"
    keys="kd,ki,kr,kspc,kbackslash,ks,ka,km,kp,kl,ke,ks,kret,Werror reading drive,w500,k$ans,w1500,ke,kc,kh,ko,kspc,km,ke,kk,k8,kc,kminus,kd,ko,kn,ke,kret"
    DESKTOP_SERIAL="$d/run.serial" build/factory/qemu_harness \
        --disk "blkdebug:$d/blkdebug.conf:$d/boot.img" --mouse "$keys" --boot-rw \
        --keys-after SHELL-READY --timeout-ms 30000 --expect MEK8C-DONE --quit-after MEK8C-DONE \
        --name run --out "$d" > "$d/stdout" 2> "$d/report" || :
    # The echo is typed in lower case, so the session runs to its deadline
    # (the typed line would satisfy an upper-case marker before the echo).
    tr -d '\r' < "$d/run.serial" | grep -qx 'mek8c-done' || fail "$ans session did not come back to the prompt ($d)"
    A=$(printf '%s' "$ans" | tr a-z A-Z)
    answer < "$ref/$A.TXT" > "$d/expected"
    tr -d '\r' < "$d/run.serial" | answer > "$d/actual"
    diff -u "$d/expected" "$d/actual" || fail "answer $ans differs from genuine DOS 3.30 ($d)"
    echo "GREEN DIR bad sector, answer $ans: as genuine DOS 3.30"
done
