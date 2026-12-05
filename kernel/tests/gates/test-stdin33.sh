set -eu
. "$SOURCE_ROOT/kernel/tests/assertions.sh"
capture=$SOURCE_ROOT/kernel/tests/fixtures/stdin33
assert sh -c "cd '$capture' && sha256sum -c --quiet SHA256SUMS"
w=build/stdin33
mkdir -p "$w"
# The replay says RESULT-WRITTEN before a call genuine DOS 3.30 may never
# return from. A busy host may take long to get there; only then does the
# 0.3 s no-return deadline start (initech-uwqzh).
never_returns() {
    log=$1; shift
    "$@" > "$log" 2>&1 &
    pid=$!
    tries=0
    until grep -qx RESULT-WRITTEN "$log" || grep -q 'returned at end of file' "$log"; do
        tries=$((tries+1))
        [ "$tries" -le 150 ] || break
        sleep 0.1
    done
    sleep 0.3
    kill "$pid" 2>/dev/null || :
    wait "$pid" 2>/dev/null || :
    grep -qx RESULT-WRITTEN "$log" && ! grep -q 'returned at end of file' "$log"
}
rm -f "$w/b.img"
sh "$capture/mint.sh" "$w/b.img"
build/test_stdin33 "$w/b.img" "$w/res.bin"
assert cmp "$capture/dos33-res.bin" "$w/res.bin"
mtype -i "$w/b.img" ::ECHO.TXT > "$w/echo.txt"
assert cmp "$capture/dos33-echo.txt" "$w/echo.txt"
# Genuine DOS 3.30 never returns from these calls at end of a redirected file.
for ah in 01 07 08; do
    sh "$capture/mint.sh" "$w/eof.img"
    assert never_returns "$w/eof$ah.log" build/test_stdin33 "$w/eof.img" "$w/eof.bin" "$ah"
    assert cmp "$capture/dos33-res.bin" "$w/eof.bin"
done
# Buffered input (buffered33.asm): bytes, editing and echo, then the wait.
sh "$capture/mint.sh" "$w/b0a.img"
build/test_stdin33 "$w/b0a.img" "$w/res0a.bin" 0a
assert cmp "$capture/dos33-res0a.bin" "$w/res0a.bin"
mtype -i "$w/b0a.img" ::ECHO0A.TXT > "$w/echo0a.txt"
assert cmp "$capture/dos33-echo0a.txt" "$w/echo0a.txt"
sh "$capture/mint.sh" "$w/eof0a.img"
assert never_returns "$w/eof0a.log" build/test_stdin33 "$w/eof0a.img" "$w/eof0a.bin" 0a-eof
assert cmp "$capture/dos33-res0a.bin" "$w/eof0a.bin"
# Status and flush-then-input (status33.asm).
sh "$capture/mint.sh" "$w/b0c.img"
build/test_stdin33 "$w/b0c.img" "$w/res0c.bin" 0c
assert cmp "$capture/dos33-res0c.bin" "$w/res0c.bin"
mtype -i "$w/b0c.img" ::ECHO0C.TXT > "$w/echo0c.txt"
assert cmp "$capture/dos33-echo0c.txt" "$w/echo0c.txt"
# Keyboard Ctrl-C at end of an empty redirected file (ctrlc33.asm): DOS 3.30
# enters INT 23h from AH=01h, 08h and 0Ah, with BREAK off, and takes the key;
# AH=07h goes on waiting.
for ah in 01 08 0a 07; do
    sh "$capture/mint.sh" "$w/c$ah.img"
    if [ "$ah" = 07 ]; then
        assert never_returns "$w/c$ah.log" build/test_stdin33 "$w/c$ah.img" "$w/c$ah.bin" "c$ah"
    else
        rc=0
        timeout 20 build/test_stdin33 "$w/c$ah.img" "$w/c$ah.bin" "c$ah" > "$w/c$ah.log" || rc=$?
        assert test "$rc" -eq 0
    fi
    assert cmp "$capture/dos33-ctrlc$ah.bin" "$w/c$ah.bin"
done
finish
