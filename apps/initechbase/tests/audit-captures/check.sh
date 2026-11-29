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
    "$bins/conformance_host" "$case_dir" > "$case_dir/console.txt" 2>&1
    count=$((count + 1))
    if cmp "$fixture/TRACE.REF" "$case_dir/TRACE.TXT"; then
        printf 'GREEN %s genuine III+ transcript\n' "$id"
    else
        printf 'FAIL %s genuine III+ transcript\n' "$id"
        fail=$((fail + 1))
    fi
done
printf 'INITECH_CHECKS %s failures=%s\n' "$count" "$fail"
test "$count" -gt 0 && test "$fail" -eq 0
