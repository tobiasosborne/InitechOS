set -eu
# initech-6qwaz/30fcy: TYPE over a file whose first sector fails every read.
w=build/type-critical
mkdir -p "$w"
rm -f "$w/a.img"
truncate -s 1474560 "$w/a.img"
mformat -i "$w/a.img" -f 1440 ::
awk 'BEGIN { for (i = 0; i < 80; i++) printf "AUDIT LINE %04d\r\n", i }' | head -c 1235 > "$w/AUDIT.TXT"
awk 'BEGIN { for (i = 0; i < 40; i++) printf "GOOD LINE %04d\r\n", i }' | head -c 600 > "$w/GOOD.TXT"
mcopy -i "$w/a.img" "$w/AUDIT.TXT" ::AUDIT.TXT
mcopy -i "$w/a.img" "$w/GOOD.TXT" ::GOOD.TXT
build/type_critical "$w/a.img" kernel/tests/fixtures/critical33/ignore.txt \
    kernel/tests/fixtures/critical33/fail-fail-abort.txt \
    kernel/tests/fixtures/critical33/copy-ignore.txt kernel/tests/fixtures/critical33/copy-fail.txt \
    kernel/tests/fixtures/critical33/write-fail.txt \
    kernel/tests/fixtures/critical33/concat-fail.txt \
    kernel/tests/fixtures/critical33/write-ignore.txt
