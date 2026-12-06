set -eu
# initech-qy1b2: the batch of kernel/tests/fixtures/critical33/capture.sh
# over a file whose first data sector fails every read, answered A.
w=build/batch-critical
mkdir -p "$w"
rm -f "$w/a.img"
truncate -s 1474560 "$w/a.img"
mformat -i "$w/a.img" -f 1440 ::
awk 'BEGIN { for (i = 0; i < 80; i++) printf "AUDIT LINE %04d\r\n", i }' | head -c 1235 > "$w/AUDIT.TXT"
printf 'TYPE C:\\AUDIT.TXT\r\nECHO AFTER-TYPE\r\n' > "$w/T.BAT"
mcopy -i "$w/a.img" "$w/AUDIT.TXT" "$w/T.BAT" ::
build/batch_critical "$w/a.img" kernel/tests/fixtures/critical33/batch-abort.txt
