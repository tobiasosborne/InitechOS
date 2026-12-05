#!/bin/sh
# Manual oracle, independent literals: MS-DOS 3.3 Reference pp.41-42,
# 101,132,142,144-149,152,159. mtools acts on an identical FAT fixture.
set -eu
export INITECH_QMP_STDIO=1 LC_ALL=C TZ=UTC
mode=$1
tag=${3:-green}
out=build/batch2_${mode}_run_${tag}
mkdir -p "$out"
fail() { printf 'FAIL batch2-%s: %s\nINITECH_CHECKS 1 failures=1\n' "$mode" "$*" >&2; exit 1; }
img=$out/data.img
rm -f "$out/run.ppm"
dd if=/dev/zero of="$img" bs=512 count=2880 status=none
mformat -i "$img" -f 1440 -N 102 ::
mmd -i "$img" ::DIR ::DIR/SUB
printf 'one\r\n' > "$out/one"
for leaf in A.TXT B.TXT SKIP.BIN; do mcopy -i "$img" "$out/one" "::DIR/SUB/$leaf"; done
cp -f "$img" "$out/reference.img"
if [ "$mode" = host ]; then
    rc=0
    "${BATCH2_HOST:-build/batch2_host}" "$img" > "$out/host.log" 2>&1 || rc=$?
    if [ "$rc" -gt 1 ]; then cat "$out/host.log"; echo "ERROR batch2 host producer exit $rc" >&2; exit 2; fi
    if [ "$rc" -eq 1 ]; then cat "$out/host.log"; fail 'host assertions'; fi
    printf 'root\r\n' > "$out/root"
    mcopy -i "$out/reference.img" "$out/root" ::ROOT.TXT
    for leaf in ROOT.TXT DIR/SUB/A.TXT DIR/SUB/B.TXT; do
        mcopy -o -i "$img" "::$leaf" "$out/actual"
        mcopy -o -i "$out/reference.img" "::$leaf" "$out/expected"
        cmp "$out/actual" "$out/expected" || fail 'CWD bytes differ from mcopy'
    done
    mdir -b -i "$out/reference.img" '::DIR/SUB/*.TXT' | sed 's,^.*/,MATCH ,' | sort > "$out/expected.names"
    sed -n '/^MATCH /p' "$out/host.log" | sort > "$out/actual.names"
    diff -u "$out/expected.names" "$out/actual.names" || fail 'find selection differs from mdir'
    cat "$out/host.log"
    fsck.fat -n "$img" > "$out/fsck" 2>&1 || fail 'fsck damage'
    printf 'PASS batch2-host: identical-image mcopy/mdir differential; fsck.fat clean\n'
    echo 'INITECH_CHECKS 1 failures=0'
    exit 0
fi
# The emulator legs (body, cwd, prompt, for, console) drove the retired
# legacy harness and are owed as sessions (dos/tests/SMOKES.md); their text
# is at legacy-final:harness/diff/fat_diff/batch2.sh.
fail "unknown mode $mode"
