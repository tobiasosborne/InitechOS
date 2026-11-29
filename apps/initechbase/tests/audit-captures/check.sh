#!/bin/sh
# Ground truth from genuine III+ 1.1 on DOS 3.30, phase 4 audit.
set -eu
bins=$1
work=$bins/work/audit-captures
mkdir -p "$work"
count=0
fail=0
for directory in tests/audit-captures/initech-*/; do
    fixture=${directory%/}
    id=${fixture##*/}
    case_dir=$work/$id
    (cd "$fixture" && sha256sum --quiet -c SHA256SUMS)
    mkdir -p "$case_dir"
    rm -f "$case_dir"/*
    cp "$fixture"/* "$case_dir/"
    set -- "$case_dir"
    if [ -f "$fixture/PRINTER.REF" ]; then set -- "$@" printer; fi
    if [ "$id" = initech-60hn-unavailable ]; then set -- "$@" no-printer; fi
    keys=/dev/null
    if [ -f "$fixture/KEYS.BIN" ]; then keys=$fixture/KEYS.BIN; fi
    "$bins/conformance_host" "$@" < "$keys" > "$case_dir/console.txt" 2>&1
    count=$((count + 1))
    if cmp "$fixture/TRACE.REF" "$case_dir/TRACE.TXT" &&
        { [ ! -f "$fixture/PRINTER.REF" ] || cmp "$fixture/PRINTER.REF" "$case_dir/PRINTER.OUT"; }; then
        printf 'GREEN %s reference transcript\n' "$id"
    else
        printf 'FAIL %s reference transcript\n' "$id"
        fail=$((fail + 1))
    fi
done
printf 'INITECH_CHECKS %s failures=%s\n' "$count" "$fail"
test "$count" -gt 0 && test "$fail" -eq 0
