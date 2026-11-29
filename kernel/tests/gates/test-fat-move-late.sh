set -eu
# initech-9vq4r: a move whose metadata write reports an error after reaching
# the disk must neither duplicate nor lose the entry. mtools and the Python
# reader are the independent readers of every outcome.
. "$SOURCE_ROOT/kernel/tests/assertions.sh"
w=build/move-late
mkdir -p "$w"
ref() { "${PYTHON_FAT_REFERENCE:-python3}" kernel/tests/disk/fat12_ref.py "$@"; }
dd if=/dev/zero of="$w/base.img" bs=512 count=2880 status=none
mformat -i "$w/base.img" -f 1440 ::
mmd -i "$w/base.img" ::TARGET ::FOLDER
printf 'alpha bytes\r\n' > "$w/alpha"
printf 'beta bytes\r\n' > "$w/beta"
printf 'inside bytes\r\n' > "$w/inside"
mcopy -i "$w/base.img" "$w/alpha" ::ALPHA.TXT
mcopy -i "$w/base.img" "$w/beta" ::BETA.TXT
mcopy -i "$w/base.img" "$w/inside" ::FOLDER/INSIDE.TXT
target=$(ref "$w/base.img" --dirstart TARGET)

# Each case: name, mode, failing write, expected status class, where it lives.
# A file move writes the destination (1) then the source (2); a folder move
# first repoints its '..' (1). blind: the write lands and every later read
# fails, so the outcome cannot be confirmed and must say so (-22).
while read -r name mode k want home; do
    img=$w/$name-$mode-$k.img
    cp "$w/base.img" "$img"
    out=$(build/test_fat12_move_late "$img" "$name" "$mode" "$k")
    echo "move-late: $name $mode write $k: $out"
    status=${out#move=}
    status=${status%% *}
    case $want in
        ok) assert test "$status" -eq 0 ;;
        refused) assert test "$status" -lt 0 -a "$status" -ne -22 ;;
        uncertain) assert test "$status" -eq -22 ;;
    esac
    assert test "${out##*faulted=}" = 1
    list=$(mdir -b -s -i "$img" ::)
    base=${name%%.*}
    count=$(printf '%s\n' "$list" | grep -c "/$name/\?\$" || :)
    case $home in
        root) assert test "$count" -eq 1
              assert sh -c "printf '%s\n' '$list' | grep -qx '::/$name/\\?'" ;;
        target) assert test "$count" -eq 1
                assert sh -c "printf '%s\n' '$list' | grep -qx '::/TARGET/$name/\\?'" ;;
        either) assert test "$count" -ge 1 ;;
    esac
    if [ "$name" = ALPHA.TXT ]; then
        for path in $(printf '%s\n' "$list" | grep "/$name\$"); do
            assert sh -c "mtype -i '$img' '$path' | cmp - '$w/alpha'"
        done
    else
        parent=0
        [ "$home" = target ] && parent=$target
        for path in $(printf '%s\n' "$list" | grep "/$name/\$"); do
            dos=$(printf '%s' "${path#::/}" | sed 's,/$,,; s,/,\\,g')
            assert test "$(ref "$img" --dotdot "$dos")" = "$parent"
            assert sh -c "mtype -i '$img' '${path}INSIDE.TXT' | cmp - '$w/inside'"
        done
    fi
    assert sh -c "mtype -i '$img' ::BETA.TXT | cmp - '$w/beta'"
    assert test "$(printf '%s\n' "$list" | grep -c BETA.TXT)" -eq 1
done <<'CASES'
ALPHA.TXT early 1 refused root
ALPHA.TXT early 2 refused root
ALPHA.TXT late 1 ok target
ALPHA.TXT late 2 ok target
ALPHA.TXT blind 1 uncertain either
ALPHA.TXT blind 2 uncertain target
FOLDER early 1 refused root
FOLDER early 2 refused root
FOLDER early 3 refused root
FOLDER late 1 ok target
FOLDER late 2 ok target
FOLDER late 3 ok target
CASES
finish
