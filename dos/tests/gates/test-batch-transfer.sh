set -eu
ref=dos/command/tests/dos33/reference/batch-transfer
fail() { echo "FAIL batch transfer: $*"; echo 'INITECH_CHECKS 1 failures=1'; exit 1; }
for mode in PLAIN TCALL TIF TFOR LONG; do
 gzip -dc "$ref/before-data.img.gz" > build/actual.img
 build/batch_fat build/actual.img "$mode.BAT" '' > build/actual || fail "$mode dispatched an invalid body"
 diff -u "$ref/$mode.OUT" build/actual || fail "$mode transcript differs"
 mtype -i build/actual.img ::KEEP.TXT > build/kept || fail "$mode deleted source"
 cmp "$ref/KEEP.TXT" build/kept || fail "$mode source bytes"
done
echo 'GREEN batch transfer: captured plain/CALL/IF/FOR flow and twelve bare transfers, mtools source preservation'
echo 'INITECH_CHECKS 5 failures=0'
