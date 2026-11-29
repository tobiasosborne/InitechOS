set -eu
# initech-loy1q: the AH=40h last-write stamp is part of the call's commit.
. "$SOURCE_ROOT/kernel/tests/assertions.sh"
w=build/write-stamp
mkdir -p "$w"
dd if=/dev/zero of="$w/base.img" bs=512 count=2880 status=none
mformat -i "$w/base.img" -f 1440 ::
printf 'original bytes\r\n' > "$w/old"
mcopy -i "$w/base.img" "$w/old" ::KEEP.TXT
cat "$w/old" > "$w/new"
printf 'appended bytes\r\n' >> "$w/new"
cp "$w/base.img" "$w/clean.img"
out=$(build/test_write_stamp "$w/clean.img" count)
echo "write-stamp clean: $(echo $out)"
assert test "$(printf '%s\n' "$out" | head -1)" = write=ok
assert sh -c "mtype -i '$w/clean.img' ::KEEP.TXT | cmp - '$w/new'"
# mtools reads the stamp independently: 1992-03-02 09:30.
assert sh -c "mdir -i '$w/clean.img' ::KEEP.TXT | grep -q '1992-03-02 *9:30'"
last=${out##*writes=}
for k in $(seq 1 "$last"); do
    cp "$w/base.img" "$w/fault-$k.img"
    status=$(build/test_write_stamp "$w/fault-$k.img" "$k")
    echo "write-stamp fault at write $k of $last: $status"
    if [ "$status" = write=error ]; then
        assert sh -c "mtype -i '$w/fault-$k.img' ::KEEP.TXT | cmp - '$w/old'"
    else
        assert sh -c "mtype -i '$w/fault-$k.img' ::KEEP.TXT | cmp - '$w/new'"
    fi
done
finish
