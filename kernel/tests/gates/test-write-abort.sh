set -eu
b=build/write-abort; mkdir -p "$b"
i=$b/base.img
truncate -s $((400 * 512)) "$i"
# 25 cylinders, 2 heads, 8 sectors, one-sector clusters: the FAT has two
# sectors, and FILL puts what the calls allocate across the two.
mformat -i "$i" -t 25 -h 2 -s 8 -c 1 -r 7 -N 19920302 ::
seq 100000 | head -c 163840 > "$b/fill"
seq 3000 | head -c 1235 > "$b/v"
seq 5000 6000 | head -c 900 > "$b/k"
: > "$b/e"
mmd -i "$i" ::FULL ::BARE
for n in 01 02 03 04 05 06 07 08 09 10 11 12 13 14; do mcopy -i "$i" "$b/e" "::FULL/F$n.TXT"; done
mcopy -i "$i" "$b/fill" ::FILL.DAT
mcopy -i "$i" "$b/v" ::VICTIM.TXT
mcopy -i "$i" "$b/k" ::KEEP.TXT
mcopy -i "$i" "$b/k" ::PAIR1.TXT
mcopy -i "$i" "$b/v" ::PAIR2.TXT
mcopy -i "$i" "$b/e" ::EMPTY.TXT
rc=0
build/test_write_abort "$i" "$b/disks" || rc=1
"$PYTHON_FAT_REFERENCE" kernel/tests/disk/write_abort_check.py "$i" "$b/disks" || rc=1
rm -f "$b/disks"
exit $rc
