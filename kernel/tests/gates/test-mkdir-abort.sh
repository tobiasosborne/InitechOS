set -eu
truncate -s 1474560 build/before.img
mformat -i build/before.img -f 1440 -N 19920302 ::
printf 'Kept.\n' > build/keep
mcopy -i build/before.img build/keep ::KEEP.TXT
rc=0
for answer in f a; do
 cp build/before.img build/after.img
 build/test_mkdir_abort build/after.img "$answer" || rc=1
 # FAT 2 refuses its write throughout, so it is the old one; all of the disk
 # has to be, or a cluster is lost and the two FATs differ.
 bad=0
 cmp build/before.img build/after.img || bad=1
 fsck.fat -n build/after.img || bad=1
 [ $bad = 0 ] || { echo "FAIL: answer $answer left the disk changed"; rc=1; }
 echo "INITECH_CHECKS 1 failures=$bad"
done
exit $rc
